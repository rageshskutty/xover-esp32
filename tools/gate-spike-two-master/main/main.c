/*
 * GATE-SPIKE two-master bench firmware (ADR 0018). No DAC and no amplifier needed.
 * Status: UNVERIFIED. Not compiled with ESP-IDF by the author; see
 * docs/gate-spike-two-master.md.
 *
 * Both I2S controllers are TDM masters with their own MCLK, BCLK, WS and data pins.
 * Both: 4 slots x 32 bit, 48 kHz, mclk_multiple 384, 160 MHz PLL clock source.
 * v5 sequence: zero-data priming run, public-API stop, then repeated frame-counter data.
 *
 * Two checks that need no scope (ADR 0018, "Checks without a scope"):
 *   1. Start skew bound: time each i2s_channel_enable() call with esp_timer.
 *   2. Lane rate equality: count WS0 and WS1 rising edges with the pulse counter.
 * The phase offset in ns between the lanes still needs a scope or logic analyzer.
 */
#include <inttypes.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "driver/gpio.h"
#include "driver/i2s_tdm.h"
#include "driver/pulse_cnt.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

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

static uint32_t s_pattern[PRELOAD_FRAMES * SPIKE_SLOTS];

/* The priming pass deliberately sends zeros in every slot. */
static void fill_zero_pattern(void)
{
    for (size_t i = 0; i < PRELOAD_FRAMES * (size_t)SPIKE_SLOTS; i++) {
        s_pattern[i] = 0U;
    }
}

/* Counter advances once per TDM frame and is copied to every slot.
 * Both lanes use this exact same buffer, so corresponding slots carry the
 * same frame marker. The DMA ring repeats after PRELOAD_FRAMES frames. */
static void fill_frame_counter_pattern(void)
{
    for (size_t f = 0; f < PRELOAD_FRAMES; f++) {
        const uint32_t frame_counter = (uint32_t)f;
        for (size_t s = 0; s < (size_t)SPIKE_SLOTS; s++) {
            s_pattern[f * (size_t)SPIKE_SLOTS + s] = frame_counter;
        }
    }
}

typedef struct {
    int64_t first_us;  /* duration of the first i2s_channel_enable() call */
    int64_t second_us; /* duration of the second call */
} start_result_t;

static start_result_t s_results[SPIKE_START_CYCLES];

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

/* Preload both rings, then enable both lanes back to back, nothing in between.
 * Only esp_timer reads are taken; no logging until both are running. */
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

static void report_start_skew(void)
{
    int64_t worst_bound = 0;
    int64_t best_bound = INT64_MAX;
    int64_t sum_bound = 0;
    ESP_LOGI(TAG, "START ORDER: %s first, then %s", s_lane[SPIKE_START_LANE1_FIRST ? 1 : 0].name,
             s_lane[SPIKE_START_LANE1_FIRST ? 0 : 1].name);
    for (size_t c = 0; c < SPIKE_START_CYCLES; c++) {
        /* tx_start of the first lane happens inside the first call, and tx_start of the
         * second lane inside the second call, so the skew cannot exceed the sum. */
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
                 "measurement; check DOUT0 against DOUT1 on a scope for a slip.");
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
    ESP_LOGI(TAG, "CONFIGURED (not measured): both masters, fs=%d Hz, %d slots x %d bit = %d "
             "BCK/frame, mclk_multiple %d", SPIKE_SAMPLE_RATE_HZ, SPIKE_SLOTS, SPIKE_SLOT_BITS,
             SPIKE_FRAME_BCK, SPIKE_MCLK_MULTIPLE);
    ESP_LOGI(TAG, "EXPECTED at the pins of each lane: BCLK %d Hz, MCLK %d Hz, WS %d Hz",
             SPIKE_BCLK_HZ, SPIKE_MCLK_HZ, SPIKE_SAMPLE_RATE_HZ);
    ESP_LOGI(TAG, "Watch the log above for any bclk_div or clock warning from the I2S driver.");

    pcnt_unit_handle_t ws0_cnt = ws_counter_new(s_lane[0].ws);
    pcnt_unit_handle_t ws1_cnt = ws_counter_new(s_lane[1].ws);

    lane_init(&s_lane[0]);
    lane_init(&s_lane[1]);
    dump_pads("after init, before enable");

    /* Stage 1: normal IDF initialization and a zero-data TDM run. This is
     * only a priming/baseline pass; it does not synchronize the two masters. */
    fill_zero_pattern();
    ESP_LOGI(TAG, "PHASE ZERO-PRIME: both lanes start through the normal IDF API; all slots are zero");
    (void)start_both();
    vTaskDelay(pdMS_TO_TICKS(SETTLE_MS));
    stop_both();
    ESP_LOGI(TAG, "PHASE ZERO-PRIME: both channels stopped through i2s_channel_disable");

    /* Stage 2: same monotonically increasing frame marker in every slot on
     * both lanes. Each start still uses sequential public IDF enable calls. */
    fill_frame_counter_pattern();
    ESP_LOGI(TAG, "PHASE FRAME-COUNTER: frames 0..%u repeat; all %u slots carry the same counter",
             (unsigned)(PRELOAD_FRAMES - 1U), (unsigned)SPIKE_SLOTS);

    for (size_t c = 0; c < SPIKE_START_CYCLES; c++) {
        s_results[c] = start_both();
        if (c + 1U < SPIKE_START_CYCLES) {
            vTaskDelay(pdMS_TO_TICKS(RUN_BEFORE_STOP_MS));
            stop_both();
            vTaskDelay(pdMS_TO_TICKS(CYCLE_GAP_MS));
        }
    }
    /* The last cycle is left running for the rate test and for the scope. */
    vTaskDelay(pdMS_TO_TICKS(SETTLE_MS));
    dump_pads("after both enabled");

    /* UNVERIFIED: gpio_input_enable() exists in v5.5.x and leaves OE alone. The pulse
     * counter reads WS through the input path, so make sure IE is set. */
    ESP_ERROR_CHECK(gpio_input_enable(s_lane[0].ws));
    ESP_ERROR_CHECK(gpio_input_enable(s_lane[1].ws));
    dump_pads("after gpio_input_enable on both WS pads");

    report_start_skew();
    rate_test(ws0_cnt, ws1_cnt);

    ESP_LOGI(TAG, "RUNNING FRAME-COUNTER: capture BCLK0, BCLK1, WS0, WS1, DOUT0, DOUT2 now "
             "(docs/gate-spike-two-master.md). Each TDM frame carries one repeated 32-bit count.");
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
