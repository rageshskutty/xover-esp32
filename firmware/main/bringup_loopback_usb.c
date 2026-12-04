/*
 * LOOPBACK-USB self-test (V2-10c, ADR 0024 amendment, bring-up only).
 *
 * The board is the USB speaker of V2-10a. What the computer plays goes through the real path:
 * xousb FIFO -> audiosrc producer (core 0, paced by the ring the DSP task drains at the TDM
 * clock) -> dsptask (core 1) -> engine + protection -> tdm_pack -> tdmout -> internal loopback
 * (din equals dout) -> lane 0 reader on core 0. The passthrough fixture
 * configs/examples/loopback_usb.json puts L on slot 0 and R on slot 1 with unity gain.
 *
 * Three meters (lbusb_meter.h) hash each playback from its first to its last non-zero frame:
 *   usb    the 24-bit samples as they leave the USB FIFO (host volume applied, 0 dB = unchanged);
 *   scaled the same samples shifted right by 5 (-30.1 dB, AGENTS S3) as they enter the ring;
 *   rx     slots 0 and 1 read back from the loopback, >> 8 (the q31 word to 24 bit).
 * scaled == rx proves the DSP and I2S TDM path bit-exact; tools/hil_loopback.py --mode usb compares
 * usb (and scaled) with the CRC of the file it played. A playback ends after one second of
 * silence on both taps; the result is logged and the meters restart for the next one.
 *
 * Safety: the DAC mute pin is driven low by app_main and never touched here (AGENTS S2). The
 * stream is at least 30 dB below what the computer sends (S3).
 */
#include "bringup_loopback_usb.h"

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "audiosrc.h"
#include "dspchain.h"
#include "dsptask.h"
#include "lbusb_meter.h"
#include "tdmout.h"
#include "xocfg_build.h"
#include "xousb.h"

#if !defined(CONFIG_XOVER_BRINGUP_MODE_LOOPBACK_USB) || !CONFIG_XOVER_USB_AUDIO
#error "bringup_loopback_usb.c is built only in CONFIG_XOVER_BRINGUP_MODE_LOOPBACK_USB with USB audio"
#endif

static const char *TAG = "lbusb";

#define LBUSB_S3_SHIFT        5     /* -30.10 dB: never above -30 dBFS for a full-scale stream (S3) */
#define LBUSB_Q31_TO_S24      8     /* tdm word (q31) to signed 24-bit */
#define LBUSB_PULL_MAX        64U   /* meter batch size; any n is handled in batches */
#define LBUSB_LANE0_SLOTS     4U
#define LBUSB_LANE1_SLOTS     2U
#define LBUSB_SLOT_L          0U
#define LBUSB_SLOT_R          1U
#define LBUSB_CHUNK_FRAMES    64U
#define LBUSB_READ_TIMEOUT_MS 50U
#define LBUSB_READER_PRIORITY 6U
#define LBUSB_READER_STACK    4096U
#define LBUSB_READER_CORE     0
#define LBUSB_MAIN_PRIORITY   5U
#define LBUSB_MAIN_STACK      32768U
#define LBUSB_MAIN_CORE       0
#define LBUSB_SILENCE_FRAMES  48000U   /* one second of zeros ends a playback */
#define LBUSB_POLL_MS         250U
#define LBUSB_PROGRESS_POLLS  20U      /* progress line every 5 s while playing */
#define LBUSB_START_WAIT_MS   200U
#define LBUSB_RESET_WAIT_MS   10U
#define LBUSB_FAIL_REPEAT_MS  10000U
#define LBUSB_VOL_UNITY_DB256 0

extern const char fixture_start[] asm("_binary_loopback_usb_json_start");
extern const char fixture_end[] asm("_binary_loopback_usb_json_end");

static xocfg_arenas_t s_arenas;
static xocfg_candidate_t s_cand;
static dspengine_t s_engine;

/* Each meter has one writer: usb and scaled the audiosrc producer (inside lbusb_pull), rx the lane 0
 * reader. The main task only reads them, and asks for a restart through the reset flags. */
static lbusb_meter_t s_m_usb;
static lbusb_meter_t s_m_scaled;
static lbusb_meter_t s_m_rx;
static atomic_bool s_reset_pull;
static atomic_bool s_reset_rx;
static int32_t s_pull_lr[LBUSB_PULL_MAX * 2U];
static int32_t s_rx_words[2][LBUSB_CHUNK_FRAMES * LBUSB_LANE0_SLOTS];
static int32_t s_rx_lr[LBUSB_CHUNK_FRAMES * 2U];

static size_t lbusb_pull(audiosrc_frame_t *dst, size_t n)
{
    if (atomic_exchange(&s_reset_pull, false)) {
        lbusb_meter_reset(&s_m_usb);
        lbusb_meter_reset(&s_m_scaled);
    }
    (void)xousb_pull(dst, n);   /* fills all n frames, silence where the FIFO has none */
    for (size_t base = 0U; base < n; base += LBUSB_PULL_MAX) {
        const size_t m = ((n - base) < LBUSB_PULL_MAX) ? (n - base) : LBUSB_PULL_MAX;
        audiosrc_frame_t *const f = &dst[base];
        for (size_t i = 0U; i < m; i++) {
            s_pull_lr[2U * i] = f[i].left;
            s_pull_lr[(2U * i) + 1U] = f[i].right;
        }
        lbusb_meter_add(&s_m_usb, s_pull_lr, m);
        for (size_t i = 0U; i < m; i++) {
            /* Arithmetic shift (GCC): the same floor division numpy's >> does on the PC. */
            f[i].left >>= LBUSB_S3_SHIFT;
            f[i].right >>= LBUSB_S3_SHIFT;
            s_pull_lr[2U * i] = f[i].left;
            s_pull_lr[(2U * i) + 1U] = f[i].right;
        }
        lbusb_meter_add(&s_m_scaled, s_pull_lr, m);
    }
    return n;
}

static void lbusb_reader_task(void *arg)
{
    const uint32_t lane = (uint32_t)(uintptr_t)arg;
    const size_t stride = (lane == 0U) ? LBUSB_LANE0_SLOTS : LBUSB_LANE1_SLOTS;
    const size_t cap_words = LBUSB_CHUNK_FRAMES * stride;
    int32_t *const buf = s_rx_words[lane];
    size_t carry = 0U;

    for (;;) {
        size_t got = 0U;
        const size_t room_bytes = (cap_words - carry) * sizeof(int32_t);
        const esp_err_t rc = (lane == 0U) ? tdmout_lane0_rx_read(&buf[carry], room_bytes, &got, LBUSB_READ_TIMEOUT_MS)
                                          : tdmout_lane1_rx_read(&buf[carry], room_bytes, &got, LBUSB_READ_TIMEOUT_MS);
        (void)rc; /* data is valid even on ESP_ERR_TIMEOUT; other errors give got == 0 */
        if (got == 0U) {
            vTaskDelay(1);
            continue;
        }
        const size_t total = carry + (got / sizeof(int32_t));
        const size_t frames = total / stride;
        carry = total - (frames * stride);
        if (lane == 0U) {
            if (atomic_exchange(&s_reset_rx, false)) {
                lbusb_meter_reset(&s_m_rx);
            }
            for (size_t f = 0U; f < frames; f++) {
                s_rx_lr[2U * f] = buf[(f * stride) + LBUSB_SLOT_L] >> LBUSB_Q31_TO_S24;
                s_rx_lr[(2U * f) + 1U] = buf[(f * stride) + LBUSB_SLOT_R] >> LBUSB_Q31_TO_S24;
            }
            lbusb_meter_add(&s_m_rx, s_rx_lr, frames);
        }
        if (carry > 0U) {
            (void)memmove(buf, &buf[frames * stride], carry * sizeof(int32_t));
        }
    }
}

static void lbusb_setup_fail(const char *step, const char *err)
{
    for (;;) {
        ESP_LOGE(TAG, "LOOPBACK-USB RESULT FAIL setup=%s err=%s", step, err);
        vTaskDelay(pdMS_TO_TICKS(LBUSB_FAIL_REPEAT_MS));
    }
}

static void lbusb_restart_meters(void)
{
    atomic_store(&s_reset_pull, true);
    atomic_store(&s_reset_rx, true);
    while (atomic_load(&s_reset_pull) || atomic_load(&s_reset_rx)) {
        vTaskDelay(pdMS_TO_TICKS(LBUSB_RESET_WAIT_MS));
    }
}

typedef struct {
    dsptask_stats_t dsp;
    xousb_stats_t usb;
    uint32_t faults;
    uint32_t dropped;
} lbusb_snap_t;

static void lbusb_snap(lbusb_snap_t *s)
{
    dsptask_get_stats(&s->dsp);
    xousb_get_stats(&s->usb);
    s->faults = dspengine_fault_count(&s_engine);
    s->dropped = audiosrc_dropped_frames();
}

static void lbusb_report(const lbusb_snap_t *s0)
{
    lbusb_snap_t s1;
    lbusb_snap(&s1);
    uint32_t n_cmp = 0U;
    const int32_t maxdiff = lbusb_meter_maxdiff(&s_m_scaled, &s_m_rx, &n_cmp);
    const uint32_t c_usb = lbusb_meter_crc(&s_m_usb);
    const uint32_t c_scaled = lbusb_meter_crc(&s_m_scaled);
    const uint32_t c_rx = lbusb_meter_crc(&s_m_rx);
    const bool exact = (c_scaled == c_rx) && (s_m_scaled.frames_last == s_m_rx.frames_last) &&
                       (s_m_rx.clipped == 0U);
    ESP_LOGI(TAG, "LOOPBACK-USB taps usb_frames=%lu usb_crc=%08lx usb_peak=%ld scaled_frames=%lu scaled_crc=%08lx "
                  "rx_frames=%lu rx_crc=%08lx rx_peak=%ld rx_clipped=%lu maxdiff=%ld over=%lu",
             (unsigned long)s_m_usb.frames_last, (unsigned long)c_usb, (long)s_m_usb.peak,
             (unsigned long)s_m_scaled.frames_last, (unsigned long)c_scaled, (unsigned long)s_m_rx.frames_last,
             (unsigned long)c_rx, (long)s_m_rx.peak, (unsigned long)s_m_rx.clipped, (long)maxdiff,
             (unsigned long)n_cmp);
    ESP_LOGI(TAG, "LOOPBACK-USB stats blocks=%lu underrun=%lu resync=%lu tx_timeouts=%lu faults=%lu dropped=%lu "
                  "usb_silent=%lu usb_dropped=%lu host_vol_db256=%d host_mute=%d",
             (unsigned long)(s1.dsp.blocks - s0->dsp.blocks),
             (unsigned long)(s1.dsp.underrun_blocks - s0->dsp.underrun_blocks),
             (unsigned long)(s1.dsp.resync_count - s0->dsp.resync_count),
             (unsigned long)(s1.dsp.tx_timeouts - s0->dsp.tx_timeouts), (unsigned long)(s1.faults - s0->faults),
             (unsigned long)(s1.dropped - s0->dropped),
             (unsigned long)(s1.usb.silent_frames - s0->usb.silent_frames),
             (unsigned long)(s1.usb.dropped_frames - s0->usb.dropped_frames), (int)s1.usb.host_vol_db256,
             (int)s1.usb.host_mute);
    const bool unity = (s1.usb.host_vol_db256 == LBUSB_VOL_UNITY_DB256) && !s1.usb.host_mute;
    ESP_LOGI(TAG, "LOOPBACK-USB RESULT %s usb_crc=%08lx scaled_crc=%08lx rx_crc=%08lx frames=%lu%s",
             exact ? "PASS" : "FAIL", (unsigned long)c_usb, (unsigned long)c_scaled, (unsigned long)c_rx,
             (unsigned long)s_m_rx.frames_last, unity ? "" : " (host volume not 0 dB: usb_crc is not the file)");
}

static void lbusb_main_task(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "outputs muted (S2), DACs not driven, USB stream scaled by -30.1 dB (S3)");
    esp_err_t rc = tdmout_init();
    if (rc != ESP_OK) {
        lbusb_setup_fail("tdmout_init", esp_err_to_name(rc));
    }
    rc = audiosrc_init();
    if (rc != ESP_OK) {
        lbusb_setup_fail("audiosrc_init", esp_err_to_name(rc));
    }
    const size_t json_len = (size_t)(fixture_end - fixture_start) - 1U; /* EMBED_TXTFILES appends a NUL */
    xo_err_t xe = xocfg_validate(fixture_start, json_len, NULL, XOCFG_MODE_ADMIN, &s_cand);
    if (xe != XO_OK) {
        lbusb_setup_fail("validate", xo_err_str(xe));
    }
    xocfg_arenas_init(&s_arenas);
    dspengine_init(&s_engine);
    uint8_t arena_idx = 0U;
    xe = xocfg_build(&s_arenas, &s_cand, &arena_idx);
    if (xe != XO_OK) {
        lbusb_setup_fail("build", xo_err_str(xe));
    }
    xe = xocfg_build_protect(&s_arenas, &s_cand);
    if (xe != XO_OK) {
        lbusb_setup_fail("build_protect", xo_err_str(xe));
    }
    xe = xocfg_install_protect(&s_arenas, &s_engine);
    if (xe != XO_OK) {
        lbusb_setup_fail("protect", xo_err_str(xe));
    }

    lbusb_meter_reset(&s_m_usb);
    lbusb_meter_reset(&s_m_scaled);
    lbusb_meter_reset(&s_m_rx);
    if (xTaskCreatePinnedToCore(lbusb_reader_task, "lbusb_rx0", LBUSB_READER_STACK, (void *)(uintptr_t)0U,
                                LBUSB_READER_PRIORITY, NULL, LBUSB_READER_CORE) != pdPASS ||
        xTaskCreatePinnedToCore(lbusb_reader_task, "lbusb_rx1", LBUSB_READER_STACK, (void *)(uintptr_t)1U,
                                LBUSB_READER_PRIORITY, NULL, LBUSB_READER_CORE) != pdPASS) {
        lbusb_setup_fail("reader_tasks", "NO_MEM");
    }
    rc = xousb_start();
    if (rc != ESP_OK) {
        lbusb_setup_fail("xousb_start", esp_err_to_name(rc));
    }
    audiosrc_set_pull(lbusb_pull);
    rc = dsptask_start(&s_engine);
    if (rc != ESP_OK) {
        lbusb_setup_fail("dsptask_start", esp_err_to_name(rc));
    }
    vTaskDelay(pdMS_TO_TICKS(LBUSB_START_WAIT_MS));
    if (dspengine_request_activate(&s_engine, s_arenas.chain[arena_idx]) != DSPCHAIN_OK) {
        lbusb_setup_fail("activate", "E_REQUEST");
    }
    vTaskDelay(pdMS_TO_TICKS(LBUSB_START_WAIT_MS));
    lbusb_restart_meters();
    lbusb_snap_t s0;
    lbusb_snap(&s0);
    ESP_LOGI(TAG, "LOOPBACK-USB ready: play to \"XOVER speaker\" (48 kHz 24-bit, host volume 100 %%)");

    uint32_t polls = 0U;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(LBUSB_POLL_MS));
        if (lbusb_meter_done(&s_m_usb, LBUSB_SILENCE_FRAMES) && lbusb_meter_done(&s_m_rx, LBUSB_SILENCE_FRAMES)) {
            lbusb_report(&s0);
            lbusb_restart_meters();
            lbusb_snap(&s0);
            polls = 0U;
            ESP_LOGI(TAG, "LOOPBACK-USB ready: play to \"XOVER speaker\" (48 kHz 24-bit, host volume 100 %%)");
            continue;
        }
        if (s_m_usb.started && ++polls >= LBUSB_PROGRESS_POLLS) {
            polls = 0U;
            xousb_stats_t u;
            xousb_get_stats(&u);
            ESP_LOGI(TAG, "LOOPBACK-USB progress usb_frames=%lu rx_frames=%lu streaming=%d usb_silent=%lu",
                     (unsigned long)s_m_usb.frames, (unsigned long)s_m_rx.frames, (int)u.streaming,
                     (unsigned long)(u.silent_frames - s0.usb.silent_frames));
        }
    }
}

void bringup_loopback_usb_run(void)
{
    if (xTaskCreatePinnedToCore(lbusb_main_task, "lbusb_main", LBUSB_MAIN_STACK, NULL, LBUSB_MAIN_PRIORITY,
                                NULL, LBUSB_MAIN_CORE) != pdPASS) {
        ESP_LOGE(TAG, "LOOPBACK-USB RESULT FAIL setup=main_task err=NO_MEM");
    }
    for (;;) {
        vTaskDelay(portMAX_DELAY);
    }
}
