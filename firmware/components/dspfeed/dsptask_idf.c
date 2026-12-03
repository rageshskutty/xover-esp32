/* V1-17: the core-1 audio task (ADR 0023 D1-D3). The loop body obeys R1: no heap,
 * no logging, no locks. Runtime behaviour is UNVERIFIED until H-BRINGUP. */
#include <stdbool.h>
#include <stddef.h>
#include <stdatomic.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "audiosrc.h"
#include "dspfeed.h"
#include "dsptask.h"
#include "tdmout.h"

#define DSPTASK_DISCARD_CHUNK 64U
#define DSPTASK_US_PER_MS     1000
#define DSPTASK_LANE0         0U
#define DSPTASK_LANE1         1U

_Static_assert(sizeof(audiosrc_frame_t) == sizeof(dspfeed_frame_t), "frame size");
_Static_assert(offsetof(audiosrc_frame_t, left) == offsetof(dspfeed_frame_t, left), "left offset");
_Static_assert(offsetof(audiosrc_frame_t, right) == offsetof(dspfeed_frame_t, right), "right offset");
_Static_assert(DSPTASK_DISCARD_CHUNK <= DSPFEED_FRAMES, "discard chunk fits the block buffer");

static const char *TAG = "dsptask";

static dspfeed_t s_feed;
static audiosrc_frame_t s_buf[DSPFEED_FRAMES];
static atomic_bool s_running;
static atomic_bool s_start_failed;
static atomic_uint_fast32_t s_resync;
static atomic_uint_fast32_t s_tx_timeouts;
static atomic_uint_fast32_t s_blocks;

static void dsptask_body(void *arg)
{
    dspengine_t *e = (dspengine_t *)arg;

    if (tdmout_start() != ESP_OK || audiosrc_start() != ESP_OK) {
        ESP_LOGE(TAG, "start failed");
        atomic_store(&s_start_failed, true);
        atomic_store(&s_running, false);
        vTaskDelete(NULL);
        return;
    }

    const int64_t t0 = esp_timer_get_time();
    while (audiosrc_available() < DSPTASK_PREFILL &&
           (esp_timer_get_time() - t0) < (int64_t)DSPTASK_PREFILL_MS * DSPTASK_US_PER_MS) {
        vTaskDelay(1);
    }

    for (;;) {
        if (audiosrc_available() > DSPTASK_BACKLOG_MAX) {
            while (audiosrc_available() > DSPTASK_PREFILL) {
                (void)audiosrc_read(s_buf, DSPTASK_DISCARD_CHUNK);
            }
            atomic_fetch_add_explicit(&s_resync, 1U, memory_order_relaxed);
        }
        const size_t n = audiosrc_read(s_buf, DSPFEED_FRAMES);
        (void)dspfeed_process_block(&s_feed, e, (const dspfeed_frame_t *)s_buf, n);
        const esp_err_t r0 = tdmout_write(DSPTASK_LANE0, s_feed.lane0, sizeof s_feed.lane0, NULL,
                                          DSPTASK_WRITE_TIMEOUT_MS);
        const esp_err_t r1 = tdmout_write(DSPTASK_LANE1, s_feed.lane1, sizeof s_feed.lane1, NULL,
                                          DSPTASK_WRITE_TIMEOUT_MS);
        if (r0 == ESP_ERR_TIMEOUT || r1 == ESP_ERR_TIMEOUT) {
            atomic_fetch_add_explicit(&s_tx_timeouts, 1U, memory_order_relaxed);
            (void)dspengine_request_stop(e);
        }
        atomic_fetch_add_explicit(&s_blocks, 1U, memory_order_relaxed);
    }
}

esp_err_t dsptask_start(dspengine_t *e)
{
    if (e == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    bool expected = false;
    if (!atomic_compare_exchange_strong(&s_running, &expected, true)) {
        return ESP_ERR_INVALID_STATE;
    }
    dspfeed_init(&s_feed);
    atomic_store(&s_start_failed, false);
    if (xTaskCreatePinnedToCore(dsptask_body, "dsp", DSPTASK_STACK, e, DSPTASK_PRIO, NULL,
                                DSPTASK_CORE) != pdPASS) {
        atomic_store(&s_running, false);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void dsptask_get_stats(dsptask_stats_t *out)
{
    if (out == NULL) {
        return;
    }
    out->underrun_blocks = dspfeed_underruns(&s_feed);
    out->resync_count = (uint32_t)atomic_load_explicit(&s_resync, memory_order_relaxed);
    out->tx_timeouts = (uint32_t)atomic_load_explicit(&s_tx_timeouts, memory_order_relaxed);
    out->blocks = (uint32_t)atomic_load_explicit(&s_blocks, memory_order_relaxed);
}
