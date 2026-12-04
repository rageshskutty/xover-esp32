#include "audiosrc.h"
#include "audiosrc_tone.h"

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_err.h"
#include "esp_log.h"

/* LOOPBACK-DSP (V1-31) and LOOPBACK-USB (V2-10c): lane 1 RX reads lane 1 TX, so the producer is
 * paced by the ring level (the DSP task drains it at the TDM clock) instead of the PCM1808 reads. */
#if defined(CONFIG_XOVER_BRINGUP_MODE_LOOPBACK_DSP) || defined(CONFIG_XOVER_BRINGUP_MODE_LOOPBACK_USB)
#define AUDIOSRC_RING_PACED 1
#else
#define AUDIOSRC_RING_PACED 0
#endif

#if !AUDIOSRC_RING_PACED
#include "pcm1808_convert.h"
#include "tdmout.h"
#endif

static const char *TAG = "audiosrc";

/* ---- Ring storage (internal SRAM, fixed lifetime) ------------------ */

static audiosrc_frame_t s_storage[AUDIOSRC_RING_CAPACITY];
static audiosrc_ring_t s_ring;

/* Dropped-frame counter (producer increments; anyone may read). */
static atomic_uint_fast32_t s_dropped;

/* V2-10a: other input pulled in place of the PCM1808 samples (NULL: PCM1808). */
static _Atomic(audiosrc_pull_fn) s_pull;

_Static_assert(AUDIOSRC_RING_CAPACITY >= AUDIOSRC_RING_MIN_CAPACITY, "audiosrc ring capacity too small");

/* ---- Producer task state ------------------------------------------ */

/* 64 stereo frames = 128 I2S slots = 512 bytes per DMA read, about 1.33 ms at 48 kHz. */
#define AUDIOSRC_RX_CHUNK_FRAMES 64U
#define AUDIOSRC_RX_CHUNK_SLOTS (AUDIOSRC_RX_CHUNK_FRAMES * 2U)
#define AUDIOSRC_RX_READ_TIMEOUT_MS 20U
#define AUDIOSRC_STOP_WAIT_MS 500U
#define AUDIOSRC_PRODUCER_STACK 4096U
#define AUDIOSRC_PRODUCER_PRIO 5U
#define AUDIOSRC_PRODUCER_CORE 0 /* non-DSP core */

/* Fixed buffers, no allocation in the data path. */
#if !AUDIOSRC_RING_PACED
static int32_t s_rx_slots[AUDIOSRC_RX_CHUNK_SLOTS];
#endif
static audiosrc_frame_t s_frame_scratch[AUDIOSRC_RX_CHUNK_FRAMES];

/* running: the task should keep going. alive: the task exists and has not
 * yet signalled s_producer_exit. */
static atomic_bool s_producer_running;
static atomic_bool s_producer_alive;
static SemaphoreHandle_t s_producer_exit;

static void audiosrc_drain_exit_sem(void)
{
    if (s_producer_exit != NULL) {
        while (xSemaphoreTake(s_producer_exit, 0) == pdTRUE) {
        }
    }
}

/* ---- Producer ----------------------------------------------------- */

#if AUDIOSRC_RING_PACED

#if defined(CONFIG_XOVER_BRINGUP_MODE_LOOPBACK_DSP)
/* V1-31: the producer plays a tone instead of reading the PCM1808 (lane 1 RX reads lane 1 TX in
 * this mode, so the RX producer would feed the output back into the input). */
static atomic_uint_fast32_t s_tone_freq_hz;
static _Atomic float s_tone_level_dbfs = AUDIOSRC_TONE_MAX_DBFS;

int audiosrc_tone_set(uint32_t freq_hz, float level_dbfs)
{
    if (audiosrc_tone_fill(NULL, 0U, freq_hz, level_dbfs, 0U) != 0) {
        return -1;
    }
    atomic_store_explicit(&s_tone_level_dbfs, level_dbfs, memory_order_relaxed);
    atomic_store_explicit(&s_tone_freq_hz, freq_hz, memory_order_relaxed);
    return 0;
}
#endif

/* One block of the paced producer: the tone (LOOPBACK-DSP) or the pull function (LOOPBACK-USB,
 * zeros while none is set). Returns false if nothing could be produced. */
static bool audiosrc_paced_fill(size_t n, uint32_t pos)
{
#if defined(CONFIG_XOVER_BRINGUP_MODE_LOOPBACK_DSP)
    const uint32_t freq = (uint32_t)atomic_load_explicit(&s_tone_freq_hz, memory_order_relaxed);
    const float level = atomic_load_explicit(&s_tone_level_dbfs, memory_order_relaxed);
    return audiosrc_tone_fill(s_frame_scratch, n, freq, level, pos) == 0;
#else
    (void)pos;
    const audiosrc_pull_fn pull = atomic_load_explicit(&s_pull, memory_order_acquire);
    if (pull != NULL) {
        (void)pull(s_frame_scratch, n);
    } else {
        (void)memset(s_frame_scratch, 0, n * sizeof(s_frame_scratch[0]));
    }
    return true;
#endif
}

static void audiosrc_producer_task(void *arg)
{
    (void)arg;
    uint32_t pos = 0U;

    while (atomic_load_explicit(&s_producer_running, memory_order_acquire)) {
        size_t queued = audiosrc_ring_count(&s_ring);
        while (queued < AUDIOSRC_TONE_FILL) {
            size_t n = AUDIOSRC_TONE_FILL - queued;
            if (n > AUDIOSRC_RX_CHUNK_FRAMES) {
                n = AUDIOSRC_RX_CHUNK_FRAMES;
            }
            if (!audiosrc_paced_fill(n, pos)) {
                break;
            }
            const size_t written = audiosrc_ring_write(&s_ring, s_frame_scratch, n);
            pos += (uint32_t)written;
            if (written < n) {
                (void)atomic_fetch_add_explicit(&s_dropped, (uint_fast32_t)(n - written),
                                                memory_order_relaxed);
                break;
            }
            queued += written;
        }
        vTaskDelay(1);
    }

    atomic_store_explicit(&s_producer_running, false, memory_order_release);
    atomic_store_explicit(&s_producer_alive, false, memory_order_release);
    (void)xSemaphoreGive(s_producer_exit);
    vTaskDelete(NULL);
}

#else

static void audiosrc_producer_task(void *arg)
{
    (void)arg;

    /* 0 or 1 slot left over from a read that ended mid-frame. Keeps L/R
     * pairing intact across partial reads. */
    size_t carry = 0U;

    while (atomic_load_explicit(&s_producer_running, memory_order_acquire)) {
        size_t bytes_read = 0U;
        const size_t room_slots = AUDIOSRC_RX_CHUNK_SLOTS - carry;
        esp_err_t err = tdmout_lane1_rx_read(&s_rx_slots[carry], room_slots * sizeof(int32_t), &bytes_read,
                                             AUDIOSRC_RX_READ_TIMEOUT_MS);

        /* A timeout can still deliver a partial block: use bytes_read. */
        if (err != ESP_OK && err != ESP_ERR_TIMEOUT) {
            /* One log line per failure, not per block. */
            ESP_LOGE(TAG, "lane1 rx read failed: %s", esp_err_to_name(err));
            break;
        }

        size_t got_slots = bytes_read / sizeof(int32_t);
        if (got_slots > room_slots) {
            got_slots = room_slots; /* defensive */
        }
        const size_t total_slots = carry + got_slots;
        const size_t frames = total_slots / 2U;
        carry = total_slots % 2U;
        if (frames == 0U) {
            continue;
        }

        for (size_t i = 0U; i < frames; i++) {
            s_frame_scratch[i].left = pcm1808_slot_to_s32(s_rx_slots[2U * i]);
            s_frame_scratch[i].right = pcm1808_slot_to_s32(s_rx_slots[(2U * i) + 1U]);
        }
        if (carry != 0U) {
            s_rx_slots[0] = s_rx_slots[2U * frames];
        }
        const audiosrc_pull_fn pull = atomic_load_explicit(&s_pull, memory_order_acquire);
        if (pull != NULL) {
            (void)pull(s_frame_scratch, frames);
        }

        const size_t written = audiosrc_ring_write(&s_ring, s_frame_scratch, frames);
        if (written < frames) {
            (void)atomic_fetch_add_explicit(&s_dropped, (uint_fast32_t)(frames - written),
                                            memory_order_relaxed);
        }
    }

    /* Allow a later audiosrc_start() after an error exit, then hand back to
     * audiosrc_stop() so it can join. */
    atomic_store_explicit(&s_producer_running, false, memory_order_release);
    atomic_store_explicit(&s_producer_alive, false, memory_order_release);
    (void)xSemaphoreGive(s_producer_exit);
    vTaskDelete(NULL);
}

#endif

/* ---- Public API --------------------------------------------------- */

esp_err_t audiosrc_init(void)
{
    if (atomic_load_explicit(&s_producer_alive, memory_order_acquire)) {
        return ESP_ERR_INVALID_STATE;
    }

    if (s_producer_exit == NULL) {
        s_producer_exit = xSemaphoreCreateBinary();
        if (s_producer_exit == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }

    int rc = audiosrc_ring_init(&s_ring, s_storage, AUDIOSRC_RING_CAPACITY);
    if (rc != AUDIOSRC_RING_OK) {
        return ESP_ERR_INVALID_STATE;
    }

    atomic_store_explicit(&s_dropped, 0U, memory_order_relaxed);
    atomic_store_explicit(&s_producer_running, false, memory_order_release);
    return ESP_OK;
}

esp_err_t audiosrc_start(void)
{
    if (s_producer_exit == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (atomic_load_explicit(&s_producer_alive, memory_order_acquire)) {
        /* Already running, or a stop is still in progress. */
        return atomic_load_explicit(&s_producer_running, memory_order_acquire) ? ESP_OK
                                                                                 : ESP_ERR_INVALID_STATE;
    }

    audiosrc_drain_exit_sem(); /* discard a stale give from an error exit */

    atomic_store_explicit(&s_producer_alive, true, memory_order_release);
    atomic_store_explicit(&s_producer_running, true, memory_order_release);

    BaseType_t ok = xTaskCreatePinnedToCore(audiosrc_producer_task, "audiosrc_rx", AUDIOSRC_PRODUCER_STACK, NULL,
                                            (UBaseType_t)AUDIOSRC_PRODUCER_PRIO, NULL,
                                            AUDIOSRC_PRODUCER_CORE);
    if (ok != pdPASS) {
        atomic_store_explicit(&s_producer_running, false, memory_order_release);
        atomic_store_explicit(&s_producer_alive, false, memory_order_release);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t audiosrc_stop(void)
{
    if (s_producer_exit == NULL) {
        return ESP_OK; /* never initialised: nothing to stop */
    }

    if (!atomic_load_explicit(&s_producer_alive, memory_order_acquire)) {
        /* Task already gone (never started, stopped, or exited on error). */
        audiosrc_drain_exit_sem();
        atomic_store_explicit(&s_producer_running, false, memory_order_release);
        return ESP_OK;
    }

    atomic_store_explicit(&s_producer_running, false, memory_order_release);

    /* The producer notices the flag within one read timeout (20 ms) and
     * signals s_producer_exit. */
    if (xSemaphoreTake(s_producer_exit, pdMS_TO_TICKS(AUDIOSRC_STOP_WAIT_MS)) != pdTRUE) {
        ESP_LOGW(TAG, "producer did not exit in time");
        return ESP_ERR_TIMEOUT;
    }
    return ESP_OK;
}

esp_err_t audiosrc_deinit(void)
{
    esp_err_t err = audiosrc_stop();
    if (err != ESP_OK) {
        return err;
    }
    if (s_producer_exit != NULL) {
        vSemaphoreDelete(s_producer_exit);
        s_producer_exit = NULL;
    }
    return ESP_OK;
}

void audiosrc_set_pull(audiosrc_pull_fn fn)
{
    atomic_store_explicit(&s_pull, fn, memory_order_release);
}

size_t audiosrc_read(audiosrc_frame_t *frames, size_t max_frames)
{
    if (frames == NULL || max_frames == 0U) {
        return 0U;
    }
    return audiosrc_ring_read(&s_ring, frames, max_frames);
}

size_t audiosrc_available(void)
{
    return audiosrc_ring_count(&s_ring);
}

uint32_t audiosrc_dropped_frames(void)
{
    return (uint32_t)atomic_load_explicit(&s_dropped, memory_order_relaxed);
}
