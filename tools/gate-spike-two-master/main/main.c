/*
 * GATE-SPIKE two-master bench firmware (ADR 0018). No DAC and no amplifier needed.
 * Status: UNVERIFIED. Not compiled with ESP-IDF by the author; see
 * docs/gate-spike-two-master.md.
 *
 * Both I2S controllers are TDM masters with their own MCLK, BCLK, WS and data pins.
 * Both: 4 slots x 32 bit, 48 kHz, mclk_multiple 384, 160 MHz PLL clock source.
 * A fixed pattern is preloaded into both DMA rings and repeats.
 *
 * Checks that need no scope (ADR 0018, "Checks without a scope"):
 *   1. Start skew bound: time each i2s_channel_enable() call with esp_timer. This is
 *      a software bound only; it is not the WS0 to WS1 offset.
 *   2. Lane rate equality: count WS0 and WS1 rising edges with the pulse counter.
 *   3. Inter-lane phase: capture WS0 and WS1 rising edges with one MCPWM capture
 *      timer (80 MHz on the ESP32-S3, 12.5 ns per tick) and log WS1 minus WS0 for
 *      every start cycle. The capture shares the pads with the I2S outputs through
 *      io_loop_back, so the outputs stay driven.
 *
 * Start variants, each measured with the same capture:
 *   A  driver path: i2s_channel_enable() on each lane.
 *   B  raw path: with both lanes already enabled by the driver, stop both TX state
 *      machines, pulse tx_reset on both, then write tx_start on both back to back with
 *      interrupts off, from IRAM, with an optional busy-wait between the two writes.
 *   B' variant B with the busy-wait trimmed in a closed loop until the measured
 *      offset is below one BCLK, then repeated at the final delay to check it holds.
 *
 * Not measured here: BCLK0 against BCLK1 (a per-edge capture at 6.144 MHz is not
 * feasible; each lane's WS is aligned to its own BCLK, so the BCLK offset is the WS
 * offset modulo one BCLK), signal integrity, DOUT behaviour and the real BCLK
 * frequency. Those still need a scope.
 */
#include <inttypes.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "driver/gpio.h"
#include "driver/i2s_tdm.h"
#include "driver/mcpwm_cap.h"
#include "driver/pulse_cnt.h"
#include "esp_attr.h"
#include "esp_cpu.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "soc/i2s_struct.h"

#include "spike_config.h"

#define DMA_DESC_NUM 6U
#define DMA_FRAME_NUM 240U
#define PRELOAD_FRAMES (DMA_DESC_NUM * DMA_FRAME_NUM)
#define LANE_COUNT 2U
#define RUN_BEFORE_STOP_MS 20U
#define CYCLE_GAP_MS 50U
#define SETTLE_MS 200U
#define HEARTBEAT_MS 5000U
#define TASK_STACK_BYTES 8192U
#define PCNT_LOW_LIMIT (-32768)
#define PCNT_HIGH_LIMIT 32767
#define RATE_MATCH_TOL_COUNTS 1
#define US_PER_S ((int64_t)1000000)
#define MILLI ((int64_t)1000)
#define PPM ((int64_t)1000000)

/* Phase capture. */
#define CAP_GROUP 0
#define CAP_PRESCALE 1
#define CAP_EDGES_MAX 16U
/* ticks x 1000 to ns x 10: ns_x10 = ticks_x1000 * 1e10 / (1000 * res_hz). */
#define CAP_NS_X10_FACTOR ((int64_t)10000000)
#define NS_X10_PER_S ((int64_t)10000000000)
#define BCLK_X100_DIV ((int64_t)100000)
/* Offsets repeatable to +-100 ns count as repeatable (the review's threshold). */
#define REPEAT_TOL_NS_X10 ((int64_t)1000)

/* Closed-loop trim of the busy-wait between the two raw tx_start writes. */
#define CPU_MHZ ((int64_t)CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ)
#define CPU_HZ (CPU_MHZ * US_PER_S)
#define TRIM_MAX_ITER 8U
/* Target: below one BCLK, in ns x 10. */
#define TRIM_TARGET_NS_X10 (NS_X10_PER_S / (int64_t)SPIKE_BCLK_HZ)
/* Never delay by a whole frame or more: that would slip a sample. */
#define TRIM_MAX_DELAY_CYCLES (CPU_HZ / (int64_t)SPIKE_SAMPLE_RATE_HZ - 1)
#define NS_X10_TO_CYCLES_DIV ((int64_t)10000)

static const char *TAG = "gate_spike2";

typedef struct {
    const char *name;
    i2s_port_t port;
    gpio_num_t mclk;
    gpio_num_t bclk;
    gpio_num_t ws;
    gpio_num_t dout;
    i2s_chan_handle_t handle;
} lane_t;

static lane_t s_lane[LANE_COUNT] = {
    {"lane0 (I2S0)", I2S_NUM_0, (gpio_num_t)SPIKE_PIN_L0_MCLK, (gpio_num_t)SPIKE_PIN_L0_BCLK,
     (gpio_num_t)SPIKE_PIN_L0_WS, (gpio_num_t)SPIKE_PIN_L0_DOUT, NULL},
    {"lane1 (I2S1)", I2S_NUM_1, (gpio_num_t)SPIKE_PIN_L1_MCLK, (gpio_num_t)SPIKE_PIN_L1_BCLK,
     (gpio_num_t)SPIKE_PIN_L1_WS, (gpio_num_t)SPIKE_PIN_L1_DOUT, NULL},
};

/* One value per slot. Slot 0 has MSB and LSB set so bit order is visible. */
static const uint32_t k_slot_pattern[SPIKE_SLOTS] = {
    0x80000001U, 0x00000000U, 0xAAAAAAAAU, 0x0000FFFFU,
};

static uint32_t s_pattern[PRELOAD_FRAMES * SPIKE_SLOTS];

typedef struct {
    int64_t first_us;  /* duration of the first i2s_channel_enable() call */
    int64_t second_us; /* duration of the second call */
} start_result_t;

static start_result_t s_results[SPIKE_START_CYCLES];

/* ---- MCPWM phase capture ------------------------------------------------------- */

typedef struct {
    volatile bool armed;
    volatile uint32_t count[LANE_COUNT];
    volatile uint32_t ts[LANE_COUNT][CAP_EDGES_MAX];
} cap_state_t;

static cap_state_t s_cap;
static const size_t k_lane_index[LANE_COUNT] = {0U, 1U};
static mcpwm_cap_timer_handle_t s_cap_timer;
static mcpwm_cap_channel_handle_t s_cap_chan[LANE_COUNT];
static uint32_t s_cap_res_hz;
static portMUX_TYPE s_raw_mux = portMUX_INITIALIZER_UNLOCKED;

typedef struct {
    bool valid;
    int64_t offset_ns_x10; /* WS1 rising minus WS0 rising, centred on one frame */
    int64_t spread_ns_x10; /* max minus min over the captured edge pairs */
    uint32_t n0;
    uint32_t n1;
} phase_t;

typedef struct {
    bool valid[SPIKE_START_CYCLES];
    int64_t offset_ns_x10[SPIKE_START_CYCLES];
} phase_set_t;

static char sgn(int64_t v)
{
    return (v < 0) ? '-' : '+';
}

static int64_t abs64(int64_t v)
{
    return (v < 0) ? -v : v;
}

static bool IRAM_ATTR cap_isr(mcpwm_cap_channel_handle_t chan,
                              const mcpwm_capture_event_data_t *edata, void *user)
{
    (void)chan;
    if (s_cap.armed) {
        const size_t lane = *(const size_t *)user;
        const uint32_t n = s_cap.count[lane];
        if (n < CAP_EDGES_MAX) {
            s_cap.ts[lane][n] = edata->cap_value;
            s_cap.count[lane] = n + 1U;
        }
    }
    return false;
}

/* UNVERIFIED API points: mcpwm_new_capture_timer, mcpwm_capture_timer_get_resolution,
 * mcpwm_new_capture_channel with flags.io_loop_back, on_cap callback and cap_value. */
static void capture_init(void)
{
    const mcpwm_capture_timer_config_t tcfg = {
        .group_id = CAP_GROUP,
        .clk_src = MCPWM_CAPTURE_CLK_SRC_DEFAULT,
    };
    ESP_ERROR_CHECK(mcpwm_new_capture_timer(&tcfg, &s_cap_timer));
    ESP_ERROR_CHECK(mcpwm_capture_timer_get_resolution(s_cap_timer, &s_cap_res_hz));
    ESP_LOGI(TAG, "CAPTURE: MCPWM capture timer resolution %" PRIu32 " Hz (one tick = %" PRIu32
             ".%02" PRIu32 " ns)", s_cap_res_hz, (uint32_t)(1000000000U / s_cap_res_hz),
             (uint32_t)((100000000000ULL / s_cap_res_hz) % 100U));

    for (size_t i = 0; i < LANE_COUNT; i++) {
        const mcpwm_capture_channel_config_t ccfg = {
            .gpio_num = (int)s_lane[i].ws,
            .prescale = CAP_PRESCALE,
            .flags = {.pos_edge = 1, .neg_edge = 0, .io_loop_back = 1},
        };
        ESP_ERROR_CHECK(mcpwm_new_capture_channel(s_cap_timer, &ccfg, &s_cap_chan[i]));
        const mcpwm_capture_event_callbacks_t cbs = {.on_cap = cap_isr};
        ESP_ERROR_CHECK(mcpwm_capture_channel_register_event_callbacks(
            s_cap_chan[i], &cbs, (void *)&k_lane_index[i]));
        ESP_ERROR_CHECK(mcpwm_capture_channel_enable(s_cap_chan[i]));
    }
    ESP_ERROR_CHECK(mcpwm_capture_timer_enable(s_cap_timer));
    ESP_ERROR_CHECK(mcpwm_capture_timer_start(s_cap_timer));
}

static void capture_stop(void)
{
    ESP_ERROR_CHECK(mcpwm_capture_timer_stop(s_cap_timer));
    for (size_t i = 0; i < LANE_COUNT; i++) {
        ESP_ERROR_CHECK(mcpwm_capture_channel_disable(s_cap_chan[i]));
    }
    ESP_ERROR_CHECK(mcpwm_capture_timer_disable(s_cap_timer));
}

static void capture_arm(void)
{
    s_cap.armed = false;
    for (size_t i = 0; i < LANE_COUNT; i++) {
        s_cap.count[i] = 0U;
    }
    s_cap.armed = true;
}

static void capture_disarm(void)
{
    s_cap.armed = false;
}

/* WS1 minus WS0 for the captured edges. The first WS0 edge is the reference; each
 * WS1 edge is reduced modulo the measured WS0 period and centred on zero, so the
 * answer is the offset within one frame (the whole-frame part is the start skew
 * and is not recoverable from rising edges alone). */
static phase_t capture_phase(void)
{
    phase_t p = {.valid = false,
                 .offset_ns_x10 = 0,
                 .spread_ns_x10 = 0,
                 .n0 = s_cap.count[0],
                 .n1 = s_cap.count[1]};
    if (p.n0 < 2U || p.n1 < 1U || s_cap_res_hz == 0U) {
        return p;
    }
    const uint32_t span = s_cap.ts[0][p.n0 - 1U] - s_cap.ts[0][0];
    const int64_t period_x1000 = ((int64_t)span * MILLI) / (int64_t)(p.n0 - 1U);
    if (period_x1000 <= 0) {
        return p;
    }
    int64_t lo = INT64_MAX;
    int64_t hi = INT64_MIN;
    int64_t first = 0;
    for (uint32_t i = 0; i < p.n1; i++) {
        const int32_t d = (int32_t)(s_cap.ts[1][i] - s_cap.ts[0][0]);
        int64_t ph = ((int64_t)d * MILLI) % period_x1000;
        if (ph < 0) {
            ph += period_x1000;
        }
        if (ph > period_x1000 / 2) {
            ph -= period_x1000;
        }
        if (i == 0U) {
            first = ph;
        }
        if (ph < lo) {
            lo = ph;
        }
        if (ph > hi) {
            hi = ph;
        }
    }
    p.valid = true;
    p.offset_ns_x10 = (first * CAP_NS_X10_FACTOR) / (int64_t)s_cap_res_hz;
    p.spread_ns_x10 = ((hi - lo) * CAP_NS_X10_FACTOR) / (int64_t)s_cap_res_hz;
    return p;
}

static void log_phase(const char *name, size_t cycle, const phase_t *p)
{
    if (!p->valid) {
        ESP_LOGW(TAG, "PHASE %s cycle %2u: no capture (WS0 edges %u, WS1 edges %u)", name,
                 (unsigned)cycle, (unsigned)p->n0, (unsigned)p->n1);
        return;
    }
    const int64_t bclk_x100 = (p->offset_ns_x10 * ((int64_t)SPIKE_BCLK_HZ / MILLI)) / BCLK_X100_DIV;
    ESP_LOGI(TAG, "PHASE %s cycle %2u: WS1-WS0 %c%" PRId64 ".%" PRId64 " ns (%c%" PRId64 ".%02"
             PRId64 " BCLK), edge spread %" PRId64 ".%" PRId64 " ns, edges %u/%u", name,
             (unsigned)cycle, sgn(p->offset_ns_x10), abs64(p->offset_ns_x10) / 10,
             abs64(p->offset_ns_x10) % 10, sgn(bclk_x100), abs64(bclk_x100) / 100,
             abs64(bclk_x100) % 100, p->spread_ns_x10 / 10, p->spread_ns_x10 % 10,
             (unsigned)p->n0, (unsigned)p->n1);
}

static void report_phase_set(const char *name, const phase_set_t *s)
{
    int64_t lo = INT64_MAX;
    int64_t hi = INT64_MIN;
    int64_t sum = 0;
    int64_t n = 0;
    for (size_t c = 0; c < SPIKE_START_CYCLES; c++) {
        if (!s->valid[c]) {
            continue;
        }
        if (s->offset_ns_x10[c] < lo) {
            lo = s->offset_ns_x10[c];
        }
        if (s->offset_ns_x10[c] > hi) {
            hi = s->offset_ns_x10[c];
        }
        sum += s->offset_ns_x10[c];
        n++;
    }
    if (n == 0) {
        ESP_LOGE(TAG, "PHASE SUMMARY %s: no valid capture in any cycle", name);
        return;
    }
    const int64_t mean = sum / n;
    const int64_t spread = hi - lo;
    ESP_LOGI(TAG, "PHASE SUMMARY %s: %" PRId64 " of %d cycles valid, WS1-WS0 min %c%" PRId64
             ".%" PRId64 " ns, mean %c%" PRId64 ".%" PRId64 " ns, max %c%" PRId64 ".%" PRId64
             " ns, spread %" PRId64 ".%" PRId64 " ns", name, n, SPIKE_START_CYCLES, sgn(lo),
             abs64(lo) / 10, abs64(lo) % 10, sgn(mean), abs64(mean) / 10, abs64(mean) % 10,
             sgn(hi), abs64(hi) / 10, abs64(hi) % 10, spread / 10, spread % 10);
    if (spread <= REPEAT_TOL_NS_X10) {
        ESP_LOGI(TAG, "PHASE %s: REPEATABLE to within %" PRId64 " ns across starts (UNVERIFIED "
                 "until a human records it)", name, REPEAT_TOL_NS_X10 / 10);
    } else {
        ESP_LOGW(TAG, "PHASE %s: NOT repeatable (spread above %" PRId64 " ns). If this holds for "
                 "the driver path, plan the perfboard jumper to slave I2S1 to I2S0 BCLK and WS.",
                 name, REPEAT_TOL_NS_X10 / 10);
    }
}

/* ---- pads and counters --------------------------------------------------------- */

static bool pins_distinct(void)
{
    gpio_num_t pins[LANE_COUNT * 4U];
    size_t n = 0;
    for (size_t i = 0; i < LANE_COUNT; i++) {
        pins[n++] = s_lane[i].mclk;
        pins[n++] = s_lane[i].bclk;
        pins[n++] = s_lane[i].ws;
        pins[n++] = s_lane[i].dout;
    }
    for (size_t i = 0; i < n; i++) {
        for (size_t j = i + 1U; j < n; j++) {
            if (pins[i] == pins[j]) {
                return false;
            }
        }
    }
    return true;
}

static void dump_pads(const char *when)
{
    uint64_t mask = 0;
    for (size_t i = 0; i < LANE_COUNT; i++) {
        mask |= 1ULL << (unsigned)s_lane[i].mclk;
        mask |= 1ULL << (unsigned)s_lane[i].bclk;
        mask |= 1ULL << (unsigned)s_lane[i].ws;
        mask |= 1ULL << (unsigned)s_lane[i].dout;
    }
    ESP_LOGI(TAG, "PAD STATE %s (driver dump; record IE and OE of each BCLK and WS)", when);
    /* UNVERIFIED: gpio_dump_io_configuration() exists in v5.5.x. */
    ESP_ERROR_CHECK(gpio_dump_io_configuration(stdout, mask));
}

/* Edge counter on one WS pad. Created before the I2S channels so that the pad is
 * set up as input and output (io_loop_back) and I2S then owns the output.
 * UNVERIFIED: accum_count extends the 16 bit counter in the driver, and
 * io_loop_back keeps OE set on a pad that I2S drives. */
static pcnt_unit_handle_t ws_counter_new(gpio_num_t pin)
{
    pcnt_unit_config_t unit_cfg = {
        .low_limit = PCNT_LOW_LIMIT,
        .high_limit = PCNT_HIGH_LIMIT,
        .flags = {.accum_count = 1},
    };
    pcnt_unit_handle_t unit = NULL;
    ESP_ERROR_CHECK(pcnt_new_unit(&unit_cfg, &unit));

    /* accum_count is driven by the PCNT high/low-limit watch events. Merely
     * setting flags.accum_count does not enable those events; register both
     * limits before enabling the unit so counts continue past the 16-bit range. */
    ESP_ERROR_CHECK(pcnt_unit_add_watch_point(unit, PCNT_LOW_LIMIT));
    ESP_ERROR_CHECK(pcnt_unit_add_watch_point(unit, PCNT_HIGH_LIMIT));

    pcnt_chan_config_t chan_cfg = {
        .edge_gpio_num = (int)pin,
        .level_gpio_num = -1,
        .flags = {.io_loop_back = 1},
    };
    pcnt_channel_handle_t chan = NULL;
    ESP_ERROR_CHECK(pcnt_new_channel(unit, &chan_cfg, &chan));
    ESP_ERROR_CHECK(pcnt_channel_set_edge_action(chan, PCNT_CHANNEL_EDGE_ACTION_INCREASE,
                                                 PCNT_CHANNEL_EDGE_ACTION_HOLD));
    ESP_ERROR_CHECK(pcnt_unit_enable(unit));
    return unit;
}

/* Both lanes are masters with identical clock settings (ADR 0018). The master
 * bclk_div is left to the driver: 384 / 128 = 3. */
static void lane_init(lane_t *l)
{
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(l->port, I2S_ROLE_MASTER);
    chan_cfg.dma_desc_num = DMA_DESC_NUM;
    chan_cfg.dma_frame_num = DMA_FRAME_NUM;
    chan_cfg.auto_clear_after_cb = false; /* keep repeating the preloaded pattern */
    ESP_ERROR_CHECK(i2s_new_channel(&chan_cfg, &l->handle, NULL));

    i2s_tdm_config_t cfg = {
        .clk_cfg = I2S_TDM_CLK_DEFAULT_CONFIG(SPIKE_SAMPLE_RATE_HZ),
        .slot_cfg = I2S_TDM_PCM_SHORT_SLOT_DEFAULT_CONFIG(
            I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO,
            (i2s_tdm_slot_mask_t)SPIKE_SLOT_MASK),
        .gpio_cfg = {
            .mclk = l->mclk,
            .bclk = l->bclk,
            .ws = l->ws,
            .dout = l->dout,
            .din = I2S_GPIO_UNUSED,
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv = false,
            },
        },
    };
    /* UNVERIFIED: I2S_CLK_SRC_PLL_160M is accepted on both controllers. */
    cfg.clk_cfg.clk_src = I2S_CLK_SRC_PLL_160M;
    cfg.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_384;
    cfg.slot_cfg.total_slot = (uint32_t)SPIKE_SLOTS;
    ESP_ERROR_CHECK(i2s_channel_init_tdm_mode(l->handle, &cfg));

    i2s_chan_info_t info;
    ESP_ERROR_CHECK(i2s_channel_get_info(l->handle, &info));
    ESP_LOGI(TAG, "DRIVER INFO (not a clock measurement): %s port=%d role=%d mode=%d", l->name,
             (int)info.id, (int)info.role, (int)info.mode);
}

static void preload(lane_t *l)
{
    size_t loaded = 0;
    /* UNVERIFIED: preload before enable, then the DMA ring repeats it. */
    ESP_ERROR_CHECK(i2s_channel_preload_data(l->handle, s_pattern, sizeof(s_pattern), &loaded));
    if (loaded != sizeof(s_pattern)) {
        ESP_LOGW(TAG, "%s preload loaded %u of %u bytes", l->name, (unsigned)loaded,
                 (unsigned)sizeof(s_pattern));
    }
}

/* ---- start variants ------------------------------------------------------------ */

/* Variant A. Preload both rings, then enable both lanes back to back, nothing in
 * between. Only esp_timer reads are taken; no logging until both are running. */
static start_result_t start_both(void)
{
    const size_t first = SPIKE_START_LANE1_FIRST ? 1U : 0U;
    const size_t second = 1U - first;

    preload(&s_lane[0]);
    preload(&s_lane[1]);

    const int64_t t0 = esp_timer_get_time();
    const esp_err_t e_first = i2s_channel_enable(s_lane[first].handle);
    const int64_t t1 = esp_timer_get_time();
    const esp_err_t e_second = i2s_channel_enable(s_lane[second].handle);
    const int64_t t2 = esp_timer_get_time();

    ESP_ERROR_CHECK(e_first);
    ESP_ERROR_CHECK(e_second);
    return (start_result_t){.first_us = t1 - t0, .second_us = t2 - t1};
}

static void stop_both(void)
{
    ESP_ERROR_CHECK(i2s_channel_disable(s_lane[1].handle));
    ESP_ERROR_CHECK(i2s_channel_disable(s_lane[0].handle));
}

/* Variant B. Requires both lanes already enabled by the driver (so clocks, DMA and
 * pads are set up). Stops both TX state machines, pulses tx_reset on both so each
 * restarts at the start of a frame, then writes tx_start on both back to back with
 * interrupts off. delay_cycles is a busy-wait between the two tx_start writes.
 * UNVERIFIED: that tx_reset realigns the frame counter, that the DMA/FIFO state
 * survives (the FIFO is deliberately not reset, so slot order of DOUT after a raw
 * restart is not guaranteed; check DOUT on a scope), and that tx_start writes reach
 * the block without a clock-gate or tx_update step. The capture is what tells. */
static void IRAM_ATTR raw_restart(uint32_t delay_cycles)
{
    i2s_dev_t *const first = SPIKE_START_LANE1_FIRST ? &I2S1 : &I2S0;
    i2s_dev_t *const second = SPIKE_START_LANE1_FIRST ? &I2S0 : &I2S1;

    portENTER_CRITICAL(&s_raw_mux);
    first->tx_conf.tx_start = 0;
    second->tx_conf.tx_start = 0;
    first->tx_conf.tx_reset = 1;
    first->tx_conf.tx_reset = 0;
    second->tx_conf.tx_reset = 1;
    second->tx_conf.tx_reset = 0;
    const uint32_t t0 = esp_cpu_get_cycle_count();
    first->tx_conf.tx_start = 1;
    while ((uint32_t)(esp_cpu_get_cycle_count() - t0) < delay_cycles) {
    }
    second->tx_conf.tx_start = 1;
    portEXIT_CRITICAL(&s_raw_mux);
}

/* Run SPIKE_START_CYCLES start cycles with the capture armed for each. */
static void run_cycles(const char *name, bool raw, uint32_t delay_cycles, phase_set_t *set)
{
    ESP_LOGI(TAG, "PHASE RUN %s: %s start, busy-wait %" PRIu32 " cycles (%" PRId64 " ns)", name,
             raw ? "raw register" : "driver", delay_cycles,
             ((int64_t)delay_cycles * MILLI) / CPU_MHZ);
    for (size_t c = 0; c < SPIKE_START_CYCLES; c++) {
        capture_arm();
        if (raw) {
            raw_restart(delay_cycles);
        } else {
            s_results[c] = start_both();
        }
        vTaskDelay(pdMS_TO_TICKS(RUN_BEFORE_STOP_MS));
        capture_disarm();
        const phase_t p = capture_phase();
        set->valid[c] = p.valid;
        set->offset_ns_x10[c] = p.offset_ns_x10;
        log_phase(name, c, &p);
        if (!raw) {
            stop_both();
        }
        vTaskDelay(pdMS_TO_TICKS(CYCLE_GAP_MS));
    }
    report_phase_set(name, set);
}

/* Closed loop on the busy-wait between the two raw starts. Moving the second
 * lane later by one CPU cycle moves WS(second) later by 1 / CPU_HZ, so the
 * correction is the measured offset converted to CPU cycles. Returns the delay
 * in CPU cycles after the last iteration. */
static uint32_t trim_delay(void)
{
    uint32_t delay = 0U;
    for (uint32_t it = 0; it < TRIM_MAX_ITER; it++) {
        capture_arm();
        raw_restart(delay);
        vTaskDelay(pdMS_TO_TICKS(RUN_BEFORE_STOP_MS));
        capture_disarm();
        const phase_t p = capture_phase();
        log_phase("trim", it, &p);
        if (!p.valid) {
            ESP_LOGW(TAG, "TRIM: no capture, stopping at %" PRIu32 " cycles", delay);
            return delay;
        }
        if (abs64(p.offset_ns_x10) <= TRIM_TARGET_NS_X10) {
            ESP_LOGI(TAG, "TRIM: converged after %" PRIu32 " step(s), delay %" PRIu32
                     " cycles, offset below one BCLK", it, delay);
            return delay;
        }
        const int64_t delta = (p.offset_ns_x10 * CPU_MHZ) / NS_X10_TO_CYCLES_DIV;
        /* Lane 0 first: a longer wait moves WS1 later, so subtract the offset.
         * Lane 1 first: a longer wait moves WS0 later, so add it. */
        int64_t next = SPIKE_START_LANE1_FIRST ? ((int64_t)delay + delta) : ((int64_t)delay - delta);
        if (next < 0) {
            next = 0;
        }
        if (next > TRIM_MAX_DELAY_CYCLES) {
            next = TRIM_MAX_DELAY_CYCLES;
        }
        if (next == (int64_t)delay) {
            ESP_LOGW(TAG, "TRIM: cannot move further (wanted a negative or over-frame delay); "
                     "rebuild with SPIKE_START_LANE1_FIRST flipped");
            return delay;
        }
        delay = (uint32_t)next;
        vTaskDelay(pdMS_TO_TICKS(CYCLE_GAP_MS));
    }
    ESP_LOGW(TAG, "TRIM: did not converge in %u steps, last delay %" PRIu32 " cycles. If the "
             "raw path offset is random per start, a trim cannot work.", (unsigned)TRIM_MAX_ITER,
             delay);
    return delay;
}

static void report_start_skew(void)
{
    int64_t worst_bound = 0;
    int64_t best_bound = INT64_MAX;
    int64_t sum_bound = 0;
    ESP_LOGI(TAG, "START ORDER: %s first, then %s", s_lane[SPIKE_START_LANE1_FIRST ? 1 : 0].name,
             s_lane[SPIKE_START_LANE1_FIRST ? 0 : 1].name);
    for (size_t c = 0; c < SPIKE_START_CYCLES; c++) {
        /* tx_start of the first lane happens inside the first call, and tx_start of the
         * second lane inside the second call, so the skew cannot exceed the sum. This is
         * a software bound on the driver path (variant A), not the WS0 to WS1 offset. */
        const int64_t bound = s_results[c].first_us + s_results[c].second_us;
        ESP_LOGI(TAG, "START cycle %2u%s: first call %" PRId64 " us, second call %" PRId64
                 " us, skew upper bound %" PRId64 " us",
                 (unsigned)c, (c == 0U) ? " (cold)" : "", s_results[c].first_us,
                 s_results[c].second_us, bound);
        if (bound > worst_bound) {
            worst_bound = bound;
        }
        if (bound < best_bound) {
            best_bound = bound;
        }
        sum_bound += bound;
    }
    ESP_LOGI(TAG, "START SUMMARY: skew upper bound min %" PRId64 " us, mean %" PRId64
             " us, max %" PRId64 " us (one sample = 20.833 us)",
             best_bound, sum_bound / (int64_t)SPIKE_START_CYCLES, worst_bound);
    if (worst_bound * MILLI >= (int64_t)SPIKE_SAMPLE_PERIOD_US_X1000) {
        ESP_LOGW(TAG, "START: bound reaches one sample. This is an upper bound, not a "
                 "measurement; the PHASE lines give the offset within a frame.");
    } else {
        ESP_LOGI(TAG, "START: bound is below one sample, so no whole-sample slip (UNVERIFIED "
                 "until a human records it)");
    }
}

static void rate_test(pcnt_unit_handle_t u0, pcnt_unit_handle_t u1)
{
    ESP_ERROR_CHECK(pcnt_unit_clear_count(u0));
    ESP_ERROR_CHECK(pcnt_unit_clear_count(u1));
    ESP_ERROR_CHECK(pcnt_unit_start(u0));
    ESP_ERROR_CHECK(pcnt_unit_start(u1));
    const int64_t t_start = esp_timer_get_time();

    int c0 = 0;
    int c1 = 0;
    for (int s = 1; s <= SPIKE_RATE_WINDOW_S; s++) {
        vTaskDelay(pdMS_TO_TICKS(1000U));
        ESP_ERROR_CHECK(pcnt_unit_get_count(u0, &c0));
        ESP_ERROR_CHECK(pcnt_unit_get_count(u1, &c1));
        ESP_LOGI(TAG, "RATE %2d s: WS0 edges %d, WS1 edges %d, difference %d", s, c0, c1, c0 - c1);
    }
    const int64_t t_end = esp_timer_get_time();
    ESP_ERROR_CHECK(pcnt_unit_stop(u0));
    ESP_ERROR_CHECK(pcnt_unit_stop(u1));

    const int diff = c0 - c1;
    const int64_t window_us = t_end - t_start;
    const int64_t expect = (int64_t)SPIKE_SAMPLE_RATE_HZ * (int64_t)SPIKE_RATE_WINDOW_S;
    /* Rate in mHz from the WS0 count over the esp_timer window. Informational: the
     * window comes from the same crystal, so this only catches gross errors. */
    const int64_t rate0_mhz = ((int64_t)c0 * US_PER_S * MILLI) / window_us;
    const int64_t err_ppm =
        ((rate0_mhz - (int64_t)SPIKE_SAMPLE_RATE_HZ * MILLI) * PPM) /
        ((int64_t)SPIKE_SAMPLE_RATE_HZ * MILLI);
    ESP_LOGI(TAG, "RATE SUMMARY: WS0 %d, WS1 %d, expected about %" PRId64 " in %d s", c0, c1,
             expect, SPIKE_RATE_WINDOW_S);
    ESP_LOGI(TAG, "RATE: WS0 rate %" PRId64 ".%03" PRId64 " Hz by esp_timer window, %" PRId64
             " ppm from 48000 (informational)",
             rate0_mhz / MILLI, rate0_mhz % MILLI, err_ppm);
    if (diff >= -RATE_MATCH_TOL_COUNTS && diff <= RATE_MATCH_TOL_COUNTS) {
        ESP_LOGI(TAG, "RATE PASS (UNVERIFIED until a human records it): counts equal within %d "
                 "(about 2 ppm over %d s)", RATE_MATCH_TOL_COUNTS, SPIKE_RATE_WINDOW_S);
    } else {
        ESP_LOGE(TAG, "RATE FAIL: counts differ by %d. The lanes do not run at the same rate; "
                 "check clock source and divider settings on both.", diff);
    }
}

static void spike_task(void *arg)
{
    (void)arg;

    if (!pins_distinct()) {
        ESP_LOGE(TAG, "SPIKE_PIN_* values must be eight distinct GPIOs");
        abort();
    }
    for (size_t f = 0; f < PRELOAD_FRAMES; f++) {
        for (size_t s = 0; s < (size_t)SPIKE_SLOTS; s++) {
            s_pattern[f * (size_t)SPIKE_SLOTS + s] = k_slot_pattern[s];
        }
    }

    ESP_LOGI(TAG, "CONFIGURED (not measured): both masters, fs=%d Hz, %d slots x %d bit = %d "
             "BCK/frame, mclk_multiple %d", SPIKE_SAMPLE_RATE_HZ, SPIKE_SLOTS, SPIKE_SLOT_BITS,
             SPIKE_FRAME_BCK, SPIKE_MCLK_MULTIPLE);
    ESP_LOGI(TAG, "EXPECTED at the pins of each lane: BCLK %d Hz, MCLK %d Hz, WS %d Hz",
             SPIKE_BCLK_HZ, SPIKE_MCLK_HZ, SPIKE_SAMPLE_RATE_HZ);
    ESP_LOGI(TAG, "CPU %d MHz (busy-wait resolution %d ns)", CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ,
             (int)(1000 / CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ));
    ESP_LOGI(TAG, "Watch the log above for any bclk_div or clock warning from the I2S driver.");

    pcnt_unit_handle_t ws0_cnt = ws_counter_new(s_lane[0].ws);
    pcnt_unit_handle_t ws1_cnt = ws_counter_new(s_lane[1].ws);
    capture_init();

    lane_init(&s_lane[0]);
    lane_init(&s_lane[1]);
    dump_pads("after init, before enable");

    /* Variant A: driver path. Cycle 0 is the cold start. Each cycle ends with both
     * lanes stopped. */
    static phase_set_t set_a;
    run_cycles("A driver", false, 0U, &set_a);

    /* Variants B and B': raw path. The lanes must be enabled by the driver first. */
    (void)start_both();
    vTaskDelay(pdMS_TO_TICKS(SETTLE_MS));

    static phase_set_t set_b;
    run_cycles("B raw", true, 0U, &set_b);

    const uint32_t delay = trim_delay();
    static phase_set_t set_t;
    run_cycles("B trimmed", true, delay, &set_t);

    /* The last raw restart is left running for the rate test and for the scope. */
    capture_stop();
    vTaskDelay(pdMS_TO_TICKS(SETTLE_MS));
    dump_pads("after both enabled");

    /* UNVERIFIED: gpio_input_enable() exists in v5.5.x and leaves OE alone. The pulse
     * counter reads WS through the input path, so make sure IE is set. */
    ESP_ERROR_CHECK(gpio_input_enable(s_lane[0].ws));
    ESP_ERROR_CHECK(gpio_input_enable(s_lane[1].ws));
    dump_pads("after gpio_input_enable on both WS pads");

    report_start_skew();
    rate_test(ws0_cnt, ws1_cnt);

    ESP_LOGI(TAG, "RUNNING (raw start, busy-wait %" PRIu32 " cycles): capture BCLK0, BCLK1, "
             "WS0, WS1, DOUT0, DOUT2 now (docs/gate-spike-two-master.md)", delay);
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(HEARTBEAT_MS));
        ESP_LOGI(TAG, "still running");
    }
}

void app_main(void)
{
    /* ADR 0018: start both lanes from one task at the highest priority, on core 1 so
     * that core 0 housekeeping does not run between the two enable calls. */
    const BaseType_t ok = xTaskCreatePinnedToCore(spike_task, "spike2", TASK_STACK_BYTES, NULL,
                                                  configMAX_PRIORITIES - 1, NULL, 1);
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "could not create the spike task");
        abort();
    }
}
