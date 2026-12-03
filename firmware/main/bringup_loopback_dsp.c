/*
 * LOOPBACK-DSP self-test (ADR 0024 amendment, V1-31, bring-up only).
 *
 * A validated configuration (the synthetic fixture configs/examples/loopback_dsp.json) runs through
 * the real path: tone producer (audiosrc, core 0) -> dsptask (core 1) -> dspfeed_process_block ->
 * engine + protection -> tdm_pack -> tdmout -> internal loopback (din equals dout) -> two reader
 * tasks on core 0. Levels are compared with the static model (dspprot_static_bound_db), the S7 ramps
 * are measured from 1 ms window peaks, and the task counters are checked over a soak.
 *
 * Safety: the DAC mute pin is driven low by app_main before this runs and is never touched here
 * (AGENTS S2). The tone is -30 dBFS (S3). Everything measured is UNVERIFIED until the log is
 * captured on the board and labelled per ADR 0024.
 */
#include "bringup_loopback_dsp.h"

#include <math.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "audiosrc.h"
#include "audiosrc_tone.h"
#include "dspchain.h"
#include "dspprot_static.h"
#include "dsptask.h"
#include "loopback_dsp_meter.h"
#include "tdmout.h"
#include "xocfg_build.h"

#if !defined(CONFIG_XOVER_BRINGUP_MODE_LOOPBACK_DSP)
#error "bringup_loopback_dsp.c is built only in CONFIG_XOVER_BRINGUP_MODE_LOOPBACK_DSP"
#endif

static const char *TAG = "lbdsp";

#define LBDSP_N_FREQ 3U
#define LBDSP_TONE_DBFS (-30.0)
#define LBDSP_TONE_DBFS_F (-30.0F)
#define LBDSP_RAMP_FREQ_HZ 1000U
#define LBDSP_MEASURE_FRAMES 48000U
#define LBDSP_WIN_FRAMES 48U
#define LBDSP_WIN_MAX 400U
#define LBDSP_CHUNK_FRAMES 64U
#define LBDSP_RX_WORDS (LBDSP_CHUNK_FRAMES * LBDSP_LANE0_SLOTS)
#define LBDSP_READ_TIMEOUT_MS 50U
#define LBDSP_READER_PRIORITY 6U
#define LBDSP_READER_STACK 4096U
#define LBDSP_READER_CORE 0
#define LBDSP_MAIN_PRIORITY 5U
#define LBDSP_MAIN_STACK 32768U
#define LBDSP_MAIN_CORE 0
#define LBDSP_START_WAIT_MS 200U
#define LBDSP_TONE_WAIT_MS 100U
#define LBDSP_QUIET_WAIT_MS 10U
#define LBDSP_ENVELOPE_WAIT_MS 300U
#define LBDSP_SETTLE_MS 500U
#define LBDSP_POLL_MS 10U
#define LBDSP_MEASURE_TIMEOUT_MS 5000U
#define LBDSP_OFF_WAIT_MS 50U
#define LBDSP_REPEAT_MS 10000U
#define LBDSP_MS_PER_S 1000U
#define LBDSP_BLOCKS_PER_S 750U
#define LBDSP_BLOCKS_PCT 99U
#define LBDSP_PCT_DIV 100U
#define LBDSP_WANT_FLOOR_DB (-90.0)
#define LBDSP_GOT_CEIL_DB (-80.0)
#define LBDSP_TOL_DB 0.5
#define LBDSP_UP_MIN_MS 19
#define LBDSP_DOWN_MIN_MS 4
#define LBDSP_DB_PER_DECADE 20.0
#define LBDSP_FS_REF 2147483648.0
#define LBDSP_FAIL_LEN 64U
#define LBDSP_SUMMARY_LEN 192U
#define LBDSP_ENV_LOG_WINS 48U
#define LBDSP_ENV_LOG_CHARS 5U
#define LBDSP_ENV_LOG_LEAD 2U

typedef enum { LBDSP_PH_OFF = 0, LBDSP_PH_ENVELOPE, LBDSP_PH_MEASURE } lbdsp_phase_t;

extern const char fixture_start[] asm("_binary_loopback_dsp_json_start");
extern const char fixture_end[] asm("_binary_loopback_dsp_json_end");

static const uint32_t k_freq_hz[LBDSP_N_FREQ] = {100U, 1000U, 5000U};

static xocfg_arenas_t s_arenas;
static xocfg_candidate_t s_cand;
static dspengine_t s_engine;
static lbdsp_meter_t s_meter[2];
static atomic_int s_phase;
static atomic_bool s_lane_done[2];
static atomic_uint s_win_n;
/* Envelope capture timing on lane 0: frames read, first-read time and the longest gap between reads. */
static atomic_uint s_env_frames;
static _Atomic int64_t s_env_t0_us;
static _Atomic int64_t s_env_last_us;
static _Atomic int64_t s_env_maxgap_us;
static int32_t s_win[LBDSP_WIN_MAX];
static int32_t s_rx[2][LBDSP_RX_WORDS];
static double s_want[DSPCHAIN_NUM_SLOTS][LBDSP_N_FREQ];
static double s_got[DSPCHAIN_NUM_SLOTS][LBDSP_N_FREQ];
static int32_t s_up_ms;
static int32_t s_down_ms;
static char s_summary[LBDSP_SUMMARY_LEN];

static void lbdsp_window(const int32_t *buf, size_t frames, uint32_t *win_frames, int32_t *win_peak,
                         uint32_t *win_idx)
{
    for (size_t f = 0U; f < frames; f++) {
        const int32_t w = buf[f * LBDSP_LANE0_SLOTS];
        const int64_t a = (w < 0) ? -(int64_t)w : (int64_t)w;
        const int32_t pk = (a > (int64_t)INT32_MAX) ? INT32_MAX : (int32_t)a;
        if (pk > *win_peak) {
            *win_peak = pk;
        }
        (*win_frames)++;
        if (*win_frames == LBDSP_WIN_FRAMES) {
            if (*win_idx < LBDSP_WIN_MAX) {
                s_win[*win_idx] = *win_peak;
                (*win_idx)++;
                atomic_store(&s_win_n, *win_idx);
            }
            *win_frames = 0U;
            *win_peak = 0;
        }
    }
}

static void lbdsp_reader_task(void *arg)
{
    const uint32_t lane = (uint32_t)(uintptr_t)arg;
    const size_t stride = (lane == 0U) ? LBDSP_LANE0_SLOTS : LBDSP_LANE1_SLOTS;
    const size_t cap_words = LBDSP_CHUNK_FRAMES * stride;
    int32_t *const buf = s_rx[lane];
    size_t carry = 0U;
    int prev = (int)LBDSP_PH_OFF;
    uint32_t win_frames = 0U;
    int32_t win_peak = 0;
    uint32_t win_idx = 0U;

    for (;;) {
        size_t got = 0U;
        const size_t room_bytes = (cap_words - carry) * sizeof(int32_t);
        const esp_err_t rc = (lane == 0U) ? tdmout_lane0_rx_read(&buf[carry], room_bytes, &got, LBDSP_READ_TIMEOUT_MS)
                                          : tdmout_lane1_rx_read(&buf[carry], room_bytes, &got, LBDSP_READ_TIMEOUT_MS);
        (void)rc; /* data is valid even on ESP_ERR_TIMEOUT; other errors give got == 0 */
        if (got == 0U) {
            vTaskDelay(1);
            continue;
        }
        const size_t total = carry + (got / sizeof(int32_t));
        const size_t frames = total / stride;
        carry = total - (frames * stride);

        const int ph = atomic_load(&s_phase);
        if (ph == (int)LBDSP_PH_ENVELOPE && lane == 0U) {
            const int64_t now = esp_timer_get_time();
            if (prev != ph) {
                win_frames = 0U;
                win_peak = 0;
                win_idx = 0U;
                atomic_store(&s_win_n, 0U);
                atomic_store(&s_env_frames, 0U);
                atomic_store(&s_env_t0_us, now);
                atomic_store(&s_env_maxgap_us, 0);
            } else {
                const int64_t gap = now - atomic_load(&s_env_last_us);
                if (gap > atomic_load(&s_env_maxgap_us)) {
                    atomic_store(&s_env_maxgap_us, gap);
                }
            }
            atomic_store(&s_env_last_us, now);
            atomic_fetch_add(&s_env_frames, (unsigned)frames);
            lbdsp_window(buf, frames, &win_frames, &win_peak, &win_idx);
        } else if (ph == (int)LBDSP_PH_MEASURE) {
            lbdsp_meter_t *const m = &s_meter[lane];
            const size_t remaining = (m->frames < LBDSP_MEASURE_FRAMES) ? (LBDSP_MEASURE_FRAMES - m->frames) : 0U;
            const size_t n = (frames < remaining) ? frames : remaining;
            if (n > 0U) {
                lbdsp_meter_add(m, lane, buf, n);
            }
            if (m->frames >= LBDSP_MEASURE_FRAMES) {
                atomic_store(&s_lane_done[lane], true);
            }
        }
        prev = ph;
        if (carry > 0U) {
            (void)memmove(buf, &buf[frames * stride], carry * sizeof(int32_t));
        }
    }
}

static void lbdsp_wait_ms(uint32_t ms)
{
    vTaskDelay(pdMS_TO_TICKS(ms));
}

static void lbdsp_print_block(void)
{
    for (uint32_t s = 0U; s < DSPCHAIN_NUM_SLOTS; s++) {
        if ((s_cand.slot_mask & (1U << s)) == 0U) {
            continue;
        }
        for (uint32_t k = 0U; k < LBDSP_N_FREQ; k++) {
            ESP_LOGI(TAG, "LOOPBACK-DSP level slot=%u id=%s f=%u got=%.2f want=%.2f diff=%.2f", (unsigned)s,
                     s_cand.id[s], (unsigned)k_freq_hz[k], s_got[s][k], s_want[s][k], s_got[s][k] - s_want[s][k]);
        }
    }
    ESP_LOGI(TAG, "LOOPBACK-DSP ramp up_ms=%ld down_ms=%ld", (long)s_up_ms, (long)s_down_ms);
    ESP_LOGI(TAG, "%s", s_summary);
    ESP_LOGI(TAG, "LOOPBACK-DSP main_stack_free_min=%lu of %lu bytes",
             (unsigned long)uxTaskGetStackHighWaterMark(NULL), (unsigned long)LBDSP_MAIN_STACK);
}

static void lbdsp_repeat(const char *fail, bool with_block)
{
    for (;;) {
        if (with_block) {
            lbdsp_print_block();
        }
        if (fail == NULL) {
            ESP_LOGI(TAG, "LOOPBACK-DSP RESULT PASS");
        } else {
            ESP_LOGI(TAG, "LOOPBACK-DSP RESULT FAIL %s", fail);
        }
        lbdsp_wait_ms(LBDSP_REPEAT_MS);
    }
}

static void lbdsp_setup_fail(const char *step, const char *err)
{
    char msg[LBDSP_FAIL_LEN];
    (void)snprintf(msg, sizeof(msg), "setup=%.20s err=%.20s", step, err);
    lbdsp_repeat(msg, false);
}

/* Logs the first LBDSP_ENV_LOG_WINS envelope windows as a percentage of the steady peak. */
static void lbdsp_log_envelope(const char *which, int32_t steady)
{
    char line[LBDSP_ENV_LOG_WINS * LBDSP_ENV_LOG_CHARS + 1U];
    size_t used = 0U;
    const uint32_t n = atomic_load(&s_win_n);
    line[0] = '\0';
    uint32_t first = 0U;
    while (first < n && s_win[first] == 0) {
        first++;
    }
    first = (first > LBDSP_ENV_LOG_LEAD) ? (first - LBDSP_ENV_LOG_LEAD) : 0U;
    for (uint32_t w = first; w < n && (w - first) < LBDSP_ENV_LOG_WINS; w++) {
        const int64_t pct = ((int64_t)s_win[w] * LBDSP_PCT_DIV) / (int64_t)steady;
        const int k = snprintf(&line[used], sizeof(line) - used, " %ld", (long)pct);
        if (k <= 0 || (size_t)k >= sizeof(line) - used) {
            break;
        }
        used += (size_t)k;
    }
    ESP_LOGI(TAG, "LOOPBACK-DSP envelope %s from_win=%lu pct:%s", which, (unsigned long)first, line);
    ESP_LOGI(TAG, "LOOPBACK-DSP envelope %s frames=%u elapsed_us=%lld max_read_gap_us=%lld", which,
             atomic_load(&s_env_frames), (long long)(atomic_load(&s_env_last_us) - atomic_load(&s_env_t0_us)),
             (long long)atomic_load(&s_env_maxgap_us));
}

static void lbdsp_set_phase(lbdsp_phase_t p)
{
    atomic_store(&s_phase, (int)p);
}

/* Measures the six levels at one frequency. Returns false on timeout. */
static bool lbdsp_measure(uint32_t k)
{
    (void)audiosrc_tone_set(k_freq_hz[k], LBDSP_TONE_DBFS_F);
    lbdsp_wait_ms(LBDSP_SETTLE_MS);
    lbdsp_meter_reset(&s_meter[0]);
    lbdsp_meter_reset(&s_meter[1]);
    atomic_store(&s_lane_done[0], false);
    atomic_store(&s_lane_done[1], false);
    lbdsp_set_phase(LBDSP_PH_MEASURE);
    uint32_t waited = 0U;
    while (!(atomic_load(&s_lane_done[0]) && atomic_load(&s_lane_done[1])) && waited < LBDSP_MEASURE_TIMEOUT_MS) {
        lbdsp_wait_ms(LBDSP_POLL_MS);
        waited += LBDSP_POLL_MS;
    }
    lbdsp_set_phase(LBDSP_PH_OFF);
    lbdsp_wait_ms(LBDSP_OFF_WAIT_MS);
    if (!(atomic_load(&s_lane_done[0]) && atomic_load(&s_lane_done[1]))) {
        return false;
    }
    for (uint32_t s = 0U; s < DSPCHAIN_NUM_SLOTS; s++) {
        s_got[s][k] = lbdsp_meter_level_db(&s_meter[(s < LBDSP_LANE0_SLOTS) ? 0U : 1U], s);
    }
    return true;
}

static const char *lbdsp_check_levels(char *fail, size_t fail_len)
{
    for (uint32_t s = 0U; s < DSPCHAIN_NUM_SLOTS; s++) {
        if ((s_cand.slot_mask & (1U << s)) == 0U) {
            continue;
        }
        for (uint32_t k = 0U; k < LBDSP_N_FREQ; k++) {
            const bool ok = (s_want[s][k] >= LBDSP_WANT_FLOOR_DB) ? (fabs(s_got[s][k] - s_want[s][k]) <= LBDSP_TOL_DB)
                                                                  : (s_got[s][k] <= LBDSP_GOT_CEIL_DB);
            if (!ok) {
                (void)snprintf(fail, fail_len, "level slot=%u f=%u", (unsigned)s, (unsigned)k_freq_hz[k]);
                return fail;
            }
        }
    }
    return NULL;
}

static void lbdsp_main_task(void *arg)
{
    (void)arg;
    const uint32_t run_s = (uint32_t)CONFIG_XOVER_LOOPBACK_RUN_S;

    ESP_LOGI(TAG, "outputs muted (S2), DACs not driven, tone <= -30 dBFS (S3)");
    esp_err_t rc = tdmout_init();
    if (rc != ESP_OK) {
        lbdsp_setup_fail("tdmout_init", esp_err_to_name(rc));
    }
    rc = audiosrc_init();
    if (rc != ESP_OK) {
        lbdsp_setup_fail("audiosrc_init", esp_err_to_name(rc));
    }

    const size_t json_len = (size_t)(fixture_end - fixture_start) - 1U; /* EMBED_TXTFILES appends a NUL */
    xo_err_t xe = xocfg_validate(fixture_start, json_len, NULL, XOCFG_MODE_ADMIN, &s_cand);
    if (xe != XO_OK) {
        lbdsp_setup_fail("validate", xo_err_str(xe));
    }
    xocfg_arenas_init(&s_arenas);
    dspengine_init(&s_engine);
    uint8_t arena_idx = 0U;
    xe = xocfg_build(&s_arenas, &s_cand, &arena_idx);
    if (xe != XO_OK) {
        lbdsp_setup_fail("build", xo_err_str(xe));
    }
    xe = xocfg_build_protect(&s_arenas, &s_cand);
    if (xe != XO_OK) {
        lbdsp_setup_fail("build_protect", xo_err_str(xe));
    }
    xe = xocfg_install_protect(&s_arenas, &s_engine);
    if (xe != XO_OK) {
        lbdsp_setup_fail("protect", xo_err_str(xe));
    }

    for (uint32_t o = 0U; o < s_cand.chain.n_outputs; o++) {
        const uint8_t slot = s_cand.chain.out[o].slot;
        for (uint32_t k = 0U; k < LBDSP_N_FREQ; k++) {
            const double f = (double)k_freq_hz[k];
            double bound = 0.0;
            if (dspprot_static_bound_db(&s_cand.chain, o, &f, 1U, &bound) != DSPPROT_STATIC_OK) {
                lbdsp_setup_fail("model", "E_RANGE");
            }
            s_want[slot][k] = LBDSP_TONE_DBFS + bound;
        }
    }

    lbdsp_set_phase(LBDSP_PH_OFF);
    if (xTaskCreatePinnedToCore(lbdsp_reader_task, "lbdsp_rx0", LBDSP_READER_STACK, (void *)(uintptr_t)0U,
                                LBDSP_READER_PRIORITY, NULL, LBDSP_READER_CORE) != pdPASS ||
        xTaskCreatePinnedToCore(lbdsp_reader_task, "lbdsp_rx1", LBDSP_READER_STACK, (void *)(uintptr_t)1U,
                                LBDSP_READER_PRIORITY, NULL, LBDSP_READER_CORE) != pdPASS) {
        lbdsp_setup_fail("reader_tasks", "NO_MEM");
    }
    rc = dsptask_start(&s_engine);
    if (rc != ESP_OK) {
        lbdsp_setup_fail("dsptask_start", esp_err_to_name(rc));
    }
    lbdsp_wait_ms(LBDSP_START_WAIT_MS);

    /* Ramp up: tone on while the engine is still muted, then activate. */
    (void)audiosrc_tone_set(LBDSP_RAMP_FREQ_HZ, LBDSP_TONE_DBFS_F);
    lbdsp_wait_ms(LBDSP_TONE_WAIT_MS);
    lbdsp_set_phase(LBDSP_PH_ENVELOPE);
    lbdsp_wait_ms(LBDSP_QUIET_WAIT_MS);
    dsptask_stats_t su0;
    dsptask_get_stats(&su0);
    if (dspengine_request_activate(&s_engine, s_arenas.chain[arena_idx]) != DSPCHAIN_OK) {
        lbdsp_setup_fail("activate", "E_REQUEST");
    }
    lbdsp_wait_ms(LBDSP_ENVELOPE_WAIT_MS);
    lbdsp_set_phase(LBDSP_PH_OFF);
    lbdsp_wait_ms(LBDSP_OFF_WAIT_MS);
    const int32_t steady = (int32_t)(pow(10.0, LBDSP_TONE_DBFS / LBDSP_DB_PER_DECADE) * LBDSP_FS_REF);
    const int32_t up_ms = lbdsp_ramp_ms(s_win, (size_t)atomic_load(&s_win_n), steady, true);
    lbdsp_log_envelope("up", steady);
    {
        dsptask_stats_t su1;
        dsptask_get_stats(&su1);
        ESP_LOGI(TAG, "LOOPBACK-DSP up-ramp deltas blocks=%lu underrun=%lu resync=%lu tx_timeouts=%lu",
                 (unsigned long)(su1.blocks - su0.blocks), (unsigned long)(su1.underrun_blocks - su0.underrun_blocks),
                 (unsigned long)(su1.resync_count - su0.resync_count), (unsigned long)(su1.tx_timeouts - su0.tx_timeouts));
    }

    bool timed_out = false;
    for (uint32_t k = 0U; k < LBDSP_N_FREQ; k++) {
        if (!lbdsp_measure(k)) {
            timed_out = true;
            break;
        }
    }

    /* Soak at 1 kHz. */
    (void)audiosrc_tone_set(LBDSP_RAMP_FREQ_HZ, LBDSP_TONE_DBFS_F);
    dsptask_stats_t st0;
    dsptask_stats_t st1;
    dsptask_get_stats(&st0);
    const uint32_t faults0 = dspengine_fault_count(&s_engine);
    const uint32_t dropped0 = audiosrc_dropped_frames();
    lbdsp_wait_ms(run_s * LBDSP_MS_PER_S);
    dsptask_get_stats(&st1);
    const uint32_t faults1 = dspengine_fault_count(&s_engine);
    const uint32_t dropped1 = audiosrc_dropped_frames();

    /* Ramp down. */
    lbdsp_set_phase(LBDSP_PH_ENVELOPE);
    lbdsp_wait_ms(LBDSP_QUIET_WAIT_MS);
    (void)dspengine_request_stop(&s_engine);
    lbdsp_wait_ms(LBDSP_ENVELOPE_WAIT_MS);
    lbdsp_set_phase(LBDSP_PH_OFF);
    lbdsp_wait_ms(LBDSP_OFF_WAIT_MS);
    const int32_t down_ms = lbdsp_ramp_ms(s_win, (size_t)atomic_load(&s_win_n), steady, false);
    lbdsp_log_envelope("down", steady);

    const uint32_t d_blocks = st1.blocks - st0.blocks;
    const uint32_t d_under = st1.underrun_blocks - st0.underrun_blocks;
    const uint32_t d_resync = st1.resync_count - st0.resync_count;
    const uint32_t d_tx = st1.tx_timeouts - st0.tx_timeouts;
    const uint32_t d_faults = faults1 - faults0;
    const uint32_t d_dropped = dropped1 - dropped0;

    s_up_ms = up_ms;
    s_down_ms = down_ms;
    (void)snprintf(s_summary, sizeof(s_summary),
                   "LOOPBACK-DSP stats blocks=%lu underrun=%lu resync=%lu tx_timeouts=%lu faults=%lu dropped=%lu",
                   (unsigned long)d_blocks, (unsigned long)d_under, (unsigned long)d_resync, (unsigned long)d_tx,
                   (unsigned long)d_faults, (unsigned long)d_dropped);

    char fail_buf[LBDSP_FAIL_LEN];
    const char *fail = NULL;
    if (timed_out) {
        fail = "measure timeout";
    } else {
        fail = lbdsp_check_levels(fail_buf, sizeof(fail_buf));
    }
    if (fail == NULL && up_ms < LBDSP_UP_MIN_MS) {
        fail = "ramp up_ms";
    }
    if (fail == NULL && down_ms < LBDSP_DOWN_MIN_MS) {
        fail = "ramp down_ms";
    }
    if (fail == NULL && (d_under != 0U || d_resync != 0U || d_tx != 0U || d_faults != 0U)) {
        fail = "soak counters";
    }
    const uint32_t min_blocks = ((LBDSP_BLOCKS_PER_S * run_s) / LBDSP_PCT_DIV) * LBDSP_BLOCKS_PCT;
    if (fail == NULL && d_blocks < min_blocks) {
        fail = "soak blocks";
    }
    lbdsp_repeat(fail, true);
}

void bringup_loopback_dsp_run(void)
{
    if (xTaskCreatePinnedToCore(lbdsp_main_task, "lbdsp_main", LBDSP_MAIN_STACK, NULL, LBDSP_MAIN_PRIORITY, NULL,
                                LBDSP_MAIN_CORE) != pdPASS) {
        ESP_LOGE(TAG, "LOOPBACK-DSP RESULT FAIL setup=task err=NO_MEM");
    }
    for (;;) {
        lbdsp_wait_ms(LBDSP_REPEAT_MS);
    }
}
