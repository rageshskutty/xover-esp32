/*
 * I2S internal loopback self-test (ADR 0024, bring-up only).
 *
 * A writer task on core 1 plays a known pattern on both tdmout lanes. In this
 * build tdmout sets din equal to dout, so two reader tasks on core 0 read the
 * same data back, and the pure checker (loopback_check.c) verifies slot
 * mapping, bit-exact data, frame rate and dropped frames.
 *
 * Safety: the DAC mute pin is driven low by app_main before this runs and is
 * never touched here (AGENTS S2). The pattern peaks at 33554431 of 2^31, which
 * is -36.1 dBFS, below the S3 cap. Everything measured is UNVERIFIED until the
 * log is captured on the board and labelled per ADR 0024.
 */
#include "bringup_loopback.h"

#include <inttypes.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "loopback_check.h"
#include "tdmout.h"

#if !defined(CONFIG_XOVER_BRINGUP_MODE_LOOPBACK)
#error "bringup_loopback.c is built only in CONFIG_XOVER_BRINGUP_MODE_LOOPBACK"
#endif

static const char *TAG = "loopback";

#define LB_BLOCK_FRAMES 64U
#define LB_L0_SLOTS 4U
#define LB_L1_SLOTS 2U
#define LB_RX_WORDS 256U
#define LB_WRITE_TIMEOUT_MS 20U
#define LB_READ_TIMEOUT_MS 50U
#define LB_WRITER_PRIORITY 20U
#define LB_WRITER_STACK 6144U
#define LB_WRITER_CORE 1
#define LB_READER_PRIORITY 10U
#define LB_READER_STACK 4096U
#define LB_READER_CORE 0
#define LB_MAIN_PRIORITY 5U
#define LB_MAIN_STACK 4096U
#define LB_MAIN_CORE 0
#define LB_SETTLE_MS 200U
#define LB_WAIT_POLL_MS 10U
#define LB_DONE_POLLS 50U
#define LB_REPEAT_MS 10000U
#define LB_START_TIMEOUT_MS 5000U
#define LB_US_PER_S 1000000.0F
#define LB_NOMINAL_RATE_HZ 48000U
#define LB_RATE_MIN_HZ 47976.0F
#define LB_RATE_MAX_HZ 48024.0F
#define LB_FRAMES_PCT 99U
#define LB_PCT_DIV 100U
#define LB_LANES 2U
#define LB_MS_PER_S 1000U

typedef struct {
    lb_check_t chk;
    int64_t t_sync_us;
    int64_t t_last_us;
    uint32_t frames_at_sync;
    bool sync_seen;
    atomic_bool done;
} lb_lane_t;

static lb_lane_t s_lane[LB_LANES];
static atomic_bool s_run;
static atomic_bool s_started;
static atomic_bool s_start_failed;
static atomic_bool s_writer_done;
static atomic_uint s_write_err;

static int32_t s_l0[LB_BLOCK_FRAMES * LB_L0_SLOTS];
static int32_t s_l1[LB_BLOCK_FRAMES * LB_L1_SLOTS];
static int32_t s_rx[LB_LANES][LB_RX_WORDS];

static void lb_writer_task(void *arg)
{
    (void)arg;
    esp_err_t rc = tdmout_init();
    if (rc == ESP_OK) {
        rc = tdmout_start();
    }
    if (rc != ESP_OK) {
        ESP_LOGE(TAG, "tdmout init/start failed: %s", esp_err_to_name(rc));
        atomic_store(&s_start_failed, true);
        atomic_store(&s_writer_done, true);
        vTaskDelete(NULL);
        return;
    }
    atomic_store(&s_started, true);

    uint32_t n = 0U;
    while (atomic_load(&s_run)) {
        for (uint32_t f = 0U; f < LB_BLOCK_FRAMES; f++) {
            const uint32_t frame = (n + f) & LB_FRAME_MASK;
            for (uint32_t s = 0U; s < LB_L0_SLOTS; s++) {
                s_l0[(f * LB_L0_SLOTS) + s] = lb_pattern(s, frame);
            }
            for (uint32_t s = 0U; s < LB_L1_SLOTS; s++) {
                s_l1[(f * LB_L1_SLOTS) + s] = lb_pattern(LB_L0_SLOTS + s, frame);
            }
        }
        n = (n + LB_BLOCK_FRAMES) & LB_FRAME_MASK;
        size_t written = 0U;
        if (tdmout_write(0U, s_l0, sizeof(s_l0), &written, LB_WRITE_TIMEOUT_MS) != ESP_OK) {
            atomic_fetch_add(&s_write_err, 1U);
        }
        if (tdmout_write(1U, s_l1, sizeof(s_l1), &written, LB_WRITE_TIMEOUT_MS) != ESP_OK) {
            atomic_fetch_add(&s_write_err, 1U);
        }
    }
    atomic_store(&s_writer_done, true);
    vTaskDelete(NULL);
}

static void lb_reader_task(void *arg)
{
    const uint32_t lane = (uint32_t)(uintptr_t)arg;
    lb_lane_t *const l = &s_lane[lane];
    int32_t *const buf = s_rx[lane];

    while (!atomic_load(&s_started) && !atomic_load(&s_start_failed) && atomic_load(&s_run)) {
        vTaskDelay(pdMS_TO_TICKS(LB_WAIT_POLL_MS));
    }
    while (atomic_load(&s_run) && atomic_load(&s_started)) {
        size_t got = 0U;
        const esp_err_t rc = (lane == 0U) ? tdmout_lane0_rx_read(buf, sizeof(s_rx[0]), &got, LB_READ_TIMEOUT_MS)
                                          : tdmout_lane1_rx_read(buf, sizeof(s_rx[0]), &got, LB_READ_TIMEOUT_MS);
        (void)rc; /* data is valid even on ESP_ERR_TIMEOUT; other errors give got == 0 */
        if (got == 0U) {
            continue;
        }
        lb_check_words(&l->chk, buf, got / sizeof(int32_t));
        const int64_t now = esp_timer_get_time();
        if (l->chk.synced && !l->sync_seen) {
            l->sync_seen = true;
            l->t_sync_us = now;
            l->frames_at_sync = l->chk.frames;
        }
        l->t_last_us = now;
    }
    atomic_store(&l->done, true);
    vTaskDelete(NULL);
}

/* Logs one lane and returns the first failed rule or NULL. */
static const char *lb_report_lane(uint32_t lane, uint32_t run_s, uint32_t write_err)
{
    const lb_lane_t *const l = &s_lane[lane];
    float rate_hz = 0.0F;
    if (l->sync_seen && l->t_last_us > l->t_sync_us) {
        rate_hz = (float)(l->chk.frames - l->frames_at_sync) * LB_US_PER_S / (float)(l->t_last_us - l->t_sync_us);
    }
    ESP_LOGI(TAG, "LOOPBACK lane%" PRIu32 " frames=%lu bad=%lu gaps=%lu skipped=%lu rate_hz=%.2f", lane,
             (unsigned long)l->chk.frames, (unsigned long)l->chk.bad, (unsigned long)l->chk.gaps,
             (unsigned long)l->chk.skipped, (double)rate_hz);
    if (l->chk.bad > 0U) {
        ESP_LOGI(TAG, "LOOPBACK lane%" PRIu32 " first_bad_index=0x%08lx first_bad_got=0x%08lx first_bad_want=0x%08lx",
                 lane, (unsigned long)l->chk.first_bad_index, (unsigned long)(uint32_t)l->chk.first_bad_got,
                 (unsigned long)(uint32_t)l->chk.first_bad_want);
    }

    const uint32_t min_frames = (LB_NOMINAL_RATE_HZ * (run_s - 1U) / LB_PCT_DIV) * LB_FRAMES_PCT;
    if (l->chk.bad != 0U) {
        return (lane == 0U) ? "lane0 bad" : "lane1 bad";
    }
    if (l->chk.gaps != 0U) {
        return (lane == 0U) ? "lane0 gaps" : "lane1 gaps";
    }
    if (l->chk.frames < min_frames) {
        return (lane == 0U) ? "lane0 frames" : "lane1 frames";
    }
    if (rate_hz < LB_RATE_MIN_HZ || rate_hz > LB_RATE_MAX_HZ) {
        return (lane == 0U) ? "lane0 rate" : "lane1 rate";
    }
    if (write_err != 0U) {
        return "write_err";
    }
    return NULL;
}

static void lb_main_task(void *arg)
{
    (void)arg;
    const uint32_t run_s = (uint32_t)CONFIG_XOVER_LOOPBACK_RUN_S;
    const char *fail = NULL;

    ESP_LOGI(TAG, "outputs muted (S2), DACs not driven");
    lb_check_init(&s_lane[0].chk, 0U, LB_L0_SLOTS);
    lb_check_init(&s_lane[1].chk, LB_L0_SLOTS, LB_L1_SLOTS);
    atomic_store(&s_run, true);

    if (xTaskCreatePinnedToCore(lb_reader_task, "lb_rx0", LB_READER_STACK, (void *)(uintptr_t)0U, LB_READER_PRIORITY,
                                NULL, LB_READER_CORE) != pdPASS ||
        xTaskCreatePinnedToCore(lb_reader_task, "lb_rx1", LB_READER_STACK, (void *)(uintptr_t)1U, LB_READER_PRIORITY,
                                NULL, LB_READER_CORE) != pdPASS ||
        xTaskCreatePinnedToCore(lb_writer_task, "lb_tx", LB_WRITER_STACK, NULL, LB_WRITER_PRIORITY, NULL,
                                LB_WRITER_CORE) != pdPASS) {
        ESP_LOGE(TAG, "task creation failed");
        fail = "task creation";
        atomic_store(&s_run, false);
    }

    if (fail == NULL) {
        uint32_t waited_ms = 0U;
        while (!atomic_load(&s_started) && !atomic_load(&s_start_failed) && waited_ms < LB_START_TIMEOUT_MS) {
            vTaskDelay(pdMS_TO_TICKS(LB_WAIT_POLL_MS));
            waited_ms += LB_WAIT_POLL_MS;
        }
        if (!atomic_load(&s_started)) {
            fail = "tdmout start";
            atomic_store(&s_run, false);
        } else {
            vTaskDelay(pdMS_TO_TICKS(run_s * LB_MS_PER_S));
            atomic_store(&s_run, false);
        }
        vTaskDelay(pdMS_TO_TICKS(LB_SETTLE_MS));
        for (uint32_t i = 0U; i < LB_DONE_POLLS; i++) {
            if (atomic_load(&s_lane[0].done) && atomic_load(&s_lane[1].done) && atomic_load(&s_writer_done)) {
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(LB_WAIT_POLL_MS));
        }
        if (atomic_load(&s_started)) {
            if (tdmout_stop() != ESP_OK || tdmout_deinit() != ESP_OK) {
                ESP_LOGE(TAG, "tdmout stop/deinit failed");
            }
        }
    }

    const uint32_t write_err = (uint32_t)atomic_load(&s_write_err);
    if (fail == NULL) {
        const char *r0 = lb_report_lane(0U, run_s, write_err);
        const char *r1 = lb_report_lane(1U, run_s, write_err);
        ESP_LOGI(TAG, "LOOPBACK write_err=%lu", (unsigned long)write_err);
        fail = (r0 != NULL) ? r0 : r1;
    }

    for (;;) {
        if (fail == NULL) {
            ESP_LOGI(TAG, "LOOPBACK RESULT PASS");
        } else {
            ESP_LOGI(TAG, "LOOPBACK RESULT FAIL %s", fail);
        }
        vTaskDelay(pdMS_TO_TICKS(LB_REPEAT_MS));
    }
}

void bringup_loopback_run(void)
{
    if (xTaskCreatePinnedToCore(lb_main_task, "lb_main", LB_MAIN_STACK, NULL, LB_MAIN_PRIORITY, NULL,
                                LB_MAIN_CORE) != pdPASS) {
        ESP_LOGE(TAG, "LOOPBACK RESULT FAIL task creation");
    }
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(LB_REPEAT_MS));
    }
}
