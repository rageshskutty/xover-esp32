/*
 * GATE-SPIKE v4 bench firmware (ADR 0018). No DAC and no amplifier needed.
 * Status: UNVERIFIED. Not compiled with ESP-IDF and not run by the author; see
 * docs/gate-spike-v4.md. Only spike_pattern.c is HOST-VERIFIED (host_test/).
 *
 * Both I2S controllers are TDM masters (4 slots x 32 bit, 48 kHz, mclk_multiple 384),
 * each full duplex: TX sends a known RAM pattern and its own RX reads it back.
 * Two start methods are compared on the same pattern:
 *   BASELINE  RX enabled, then i2s_channel_enable() on TX0 and TX1 one after the other
 *             (the method of tools/gate-spike-two-master).
 *   GATED     RX enabled, both peripheral bus clocks gated with one write, TX enabled
 *             and I2S_TX_START set on both while gated, then both clocks enabled with
 *             one write.
 * Checks per cycle and lane: corruption, bit slew, slot slip, frame gaps (a counter in
 * every frame), lead frames, chunk interval jitter, and delay drift against the CPU
 * cycle counter. Phase offset in ns between the lanes still needs a scope.
 */
#include <inttypes.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

#include "driver/gpio.h"
#include "driver/i2s_tdm.h"
#include "esp_attr.h"
#include "esp_cpu.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "soc/i2s_reg.h"
#include "soc/soc.h"
#include "soc/system_reg.h"

#include "spike_config.h"
#include "spike_pattern.h"

#if !defined(I2S_TX_START) || !defined(SYSTEM_PERIP_CLK_EN0_REG) || \
    !defined(SYSTEM_I2S0_CLK_EN) || !defined(SYSTEM_I2S1_CLK_EN)
#error "ESP32-S3 register names I2S_TX_START or SYSTEM_I2Sx_CLK_EN not found in soc headers"
#endif
_Static_assert(SPIKE_RING_FRAMES == SPK_RING_FRAMES, "ring length must match the pattern period");
_Static_assert(SPIKE_SLOTS == (int)SPK_SLOTS, "slot count must match the pattern");

#define LANE_COUNT 2U
#define FRAME_BYTES (SPK_SLOTS * sizeof(uint32_t))
#define CHUNK_BYTES (SPIKE_DMA_FRAME_NUM * FRAME_BYTES)
#define READ_TIMEOUT_MS 100U
#define CYCLE_GAP_MS 50U
#define TASK_STACK_BYTES 8192U
#define READER_STACK_BYTES 4096U
#define READER_PRIO (configMAX_PRIORITIES - 2)
#define SPIKE_CORE 1
#define NS_PER_US 1000U
#define SPIKE_CLK_BITS (SYSTEM_I2S0_CLK_EN | SYSTEM_I2S1_CLK_EN)

static const char *TAG = "gate_spike4";

typedef enum { START_BASELINE = 0, START_GATED = 1 } start_method_t;
static const char *const k_method_name[] = {"BASELINE", "GATED"};

typedef struct {
    const char *name;
    uint32_t id;
    i2s_port_t port;
    gpio_num_t mclk, bclk, ws, dout, din;
    i2s_chan_handle_t tx, rx;
    spk_check_t chk;
    uint32_t t_start;                /* cycle stamp when the TX start call returned */
    uint32_t ts[SPIKE4_TS_MAX];      /* cycle stamp of each completed RX DMA descriptor */
    volatile uint32_t ts_n;
    volatile uint32_t read_timeouts;
    volatile bool stop;
    esp_err_t read_err;
    TaskHandle_t waiter;
} lane_t;

#if SPIKE4_LOOPBACK_INTERNAL
#define LANE_DIN(n) SPIKE_PIN_L##n##_DOUT
#else
#define LANE_DIN(n) SPIKE_PIN_L##n##_DIN
#endif

static lane_t s_lane[LANE_COUNT] = {
    {.name = "lane0 (I2S0)", .id = 0U, .port = I2S_NUM_0,
     .mclk = (gpio_num_t)SPIKE_PIN_L0_MCLK, .bclk = (gpio_num_t)SPIKE_PIN_L0_BCLK,
     .ws = (gpio_num_t)SPIKE_PIN_L0_WS, .dout = (gpio_num_t)SPIKE_PIN_L0_DOUT,
     .din = (gpio_num_t)LANE_DIN(0)},
    {.name = "lane1 (I2S1)", .id = 1U, .port = I2S_NUM_1,
     .mclk = (gpio_num_t)SPIKE_PIN_L1_MCLK, .bclk = (gpio_num_t)SPIKE_PIN_L1_BCLK,
     .ws = (gpio_num_t)SPIKE_PIN_L1_WS, .dout = (gpio_num_t)SPIKE_PIN_L1_DOUT,
     .din = (gpio_num_t)LANE_DIN(1)},
};

static uint32_t s_tx_pattern[LANE_COUNT][SPIKE_RING_FRAMES * SPK_SLOTS];
static uint32_t s_chunk[LANE_COUNT][SPIKE_DMA_FRAME_NUM * SPK_SLOTS];
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

typedef struct {
    spk_check_t chk[LANE_COUNT];
    uint32_t read_timeouts[LANE_COUNT];
    esp_err_t read_err[LANE_COUNT];
    uint32_t chunks[LANE_COUNT];
    int32_t lag_first_us[LANE_COUNT]; /* RX chunk time minus ideal time, first chunk */
    int32_t lag_last_us[LANE_COUNT];  /* same, last chunk */
    uint32_t ivl_min_us[LANE_COUNT];
    uint32_t ivl_max_us[LANE_COUNT];
    uint32_t tx_start_rb[LANE_COUNT]; /* I2S_TX_START read back after the clocks came on */
    uint32_t skew_cycles;             /* upper bound of start skew from the call timestamps */
    int32_t xl_first_us;              /* lane1 first chunk time minus lane0 first chunk time */
    int32_t xl_min_us, xl_max_us;     /* same over all chunk pairs */
    bool pass[LANE_COUNT];
} run_t;

typedef struct {
    uint32_t cycles, pass_cycles, bad_frames, gap_events, relocks, timeouts;
    uint64_t bit_errors;
    uint32_t skew_ns_max, lead_max[LANE_COUNT];
    uint32_t tx_start_rb_ok;
    int32_t xl_first_min_us, xl_first_max_us, xl_min_us, xl_max_us;
    int32_t drift_abs_max_us;
    uint32_t ivl_jitter_max_us;
} agg_t;

static uint32_t cyc_to_ns(uint32_t cyc)
{
    return (uint32_t)(((uint64_t)cyc * NS_PER_US) / SPIKE_CPU_MHZ);
}

static int32_t cyc_delta_us(uint32_t a, uint32_t b)
{
    return (int32_t)(a - b) / (int32_t)SPIKE_CPU_MHZ;
}

static bool pins_distinct(void)
{
    gpio_num_t pins[LANE_COUNT * 5U];
    size_t n = 0;
    for (size_t i = 0; i < LANE_COUNT; i++) {
        pins[n++] = s_lane[i].mclk;
        pins[n++] = s_lane[i].bclk;
        pins[n++] = s_lane[i].ws;
        pins[n++] = s_lane[i].dout;
#if !SPIKE4_LOOPBACK_INTERNAL
        pins[n++] = s_lane[i].din;
#endif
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

/* Runs in the I2S ISR. Only a cycle-counter read and two stores. */
static bool IRAM_ATTR rx_done_cb(i2s_chan_handle_t handle, i2s_event_data_t *event, void *user_ctx)
{
    (void)handle;
    (void)event;
    lane_t *l = (lane_t *)user_ctx;
    const uint32_t n = l->ts_n;
    if (n < SPIKE4_TS_MAX) {
        l->ts[n] = esp_cpu_get_cycle_count();
        l->ts_n = n + 1U;
    }
    return false;
}

static void lane_create(lane_t *l)
{
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(l->port, I2S_ROLE_MASTER);
    chan_cfg.dma_desc_num = SPIKE_DMA_DESC_NUM;
    chan_cfg.dma_frame_num = SPIKE_DMA_FRAME_NUM;
    chan_cfg.auto_clear_after_cb = false; /* keep repeating the preloaded pattern */
    ESP_ERROR_CHECK(i2s_new_channel(&chan_cfg, &l->tx, &l->rx));

    /* One config for both directions. With SPIKE4_LOOPBACK_INTERNAL, dout == din and
     * the driver connects the pad's output to the RX data input (UNVERIFIED). */
    i2s_tdm_config_t cfg = {
        .clk_cfg = I2S_TDM_CLK_DEFAULT_CONFIG(SPIKE_SAMPLE_RATE_HZ),
        .slot_cfg = I2S_TDM_PCM_SHORT_SLOT_DEFAULT_CONFIG(
            I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO, (i2s_tdm_slot_mask_t)SPIKE_SLOT_MASK),
        .gpio_cfg = {
            .mclk = l->mclk, .bclk = l->bclk, .ws = l->ws, .dout = l->dout, .din = l->din,
            .invert_flags = {.mclk_inv = false, .bclk_inv = false, .ws_inv = false},
        },
    };
    cfg.clk_cfg.clk_src = I2S_CLK_SRC_PLL_160M;
    cfg.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_384;
    cfg.slot_cfg.total_slot = (uint32_t)SPIKE_SLOTS;
    ESP_ERROR_CHECK(i2s_channel_init_tdm_mode(l->tx, &cfg));
    ESP_ERROR_CHECK(i2s_channel_init_tdm_mode(l->rx, &cfg));

    const i2s_event_callbacks_t cbs = {.on_recv = rx_done_cb};
    ESP_ERROR_CHECK(i2s_channel_register_event_callback(l->rx, &cbs, l));
}

static void lane_destroy(lane_t *l)
{
    ESP_ERROR_CHECK(i2s_del_channel(l->tx));
    ESP_ERROR_CHECK(i2s_del_channel(l->rx));
    l->tx = NULL;
    l->rx = NULL;
}

static void lane_prepare(lane_t *l)
{
    spk_check_init(&l->chk, l->id);
    l->ts_n = 0U;
    l->read_timeouts = 0U;
    l->read_err = ESP_OK;
    l->stop = false;
    size_t loaded = 0;
    ESP_ERROR_CHECK(i2s_channel_preload_data(l->tx, s_tx_pattern[l->id],
                                             sizeof(s_tx_pattern[l->id]), &loaded));
    if (loaded != sizeof(s_tx_pattern[l->id])) {
        ESP_LOGW(TAG, "%s preload loaded %u of %u bytes", l->name, (unsigned)loaded,
                 (unsigned)sizeof(s_tx_pattern[l->id]));
    }
}

static void clocks_gate_both(void)
{
    REG_CLR_BIT(SYSTEM_PERIP_CLK_EN0_REG, SPIKE_CLK_BITS);
}

/* One read-modify-write that sets both bits: the clocks of I2S0 and I2S1 come on
 * with a single store. */
static void clocks_enable_both(void)
{
    REG_SET_BIT(SYSTEM_PERIP_CLK_EN0_REG, SPIKE_CLK_BITS);
}

static bool clocks_both_on(void)
{
    return (REG_READ(SYSTEM_PERIP_CLK_EN0_REG) & SPIKE_CLK_BITS) == SPIKE_CLK_BITS;
}

/* RX first, so that the first TX frame, including any startup garbage, is seen. */
static void rx_enable_both(void)
{
    ESP_ERROR_CHECK(i2s_channel_enable(s_lane[0].rx));
    ESP_ERROR_CHECK(i2s_channel_enable(s_lane[1].rx));
}

static void start_baseline(run_t *r)
{
    const size_t first = SPIKE4_START_LANE1_FIRST ? 1U : 0U;
    const size_t second = 1U - first;
    rx_enable_both();
    const uint32_t t0 = esp_cpu_get_cycle_count();
    const esp_err_t e1 = i2s_channel_enable(s_lane[first].tx);
    const uint32_t t1 = esp_cpu_get_cycle_count();
    const esp_err_t e2 = i2s_channel_enable(s_lane[second].tx);
    const uint32_t t2 = esp_cpu_get_cycle_count();
    ESP_ERROR_CHECK(e1);
    ESP_ERROR_CHECK(e2);
    s_lane[first].t_start = t1;
    s_lane[second].t_start = t2;
    r->skew_cycles = t2 - t0;
    for (size_t i = 0; i < LANE_COUNT; i++) {
        r->tx_start_rb[i] = REG_READ(I2S_TX_CONF_REG(s_lane[i].port)) & I2S_TX_START;
    }
}

/* UNVERIFIED on hardware: whether register writes made while the bus clock is gated
 * are kept or dropped, and whether the TX DMA keeps the FIFO fed after the clocks
 * come on. The read-back of I2S_TX_START and the lead-frame count record the outcome. */
static void start_gated(run_t *r)
{
    rx_enable_both();
    if (!clocks_both_on()) {
        ESP_LOGE(TAG, "I2S bus clocks are not both on before gating; aborting this start");
        abort();
    }
    clocks_gate_both();
    ESP_ERROR_CHECK(i2s_channel_enable(s_lane[0].tx));
    ESP_ERROR_CHECK(i2s_channel_enable(s_lane[1].tx));
    REG_SET_BIT(I2S_TX_CONF_REG(s_lane[0].port), I2S_TX_START);
    REG_SET_BIT(I2S_TX_CONF_REG(s_lane[1].port), I2S_TX_START);

    portENTER_CRITICAL(&s_mux);
    const uint32_t t0 = esp_cpu_get_cycle_count();
    clocks_enable_both();
    const uint32_t t1 = esp_cpu_get_cycle_count();
    portEXIT_CRITICAL(&s_mux);

    s_lane[0].t_start = t1;
    s_lane[1].t_start = t1;
    r->skew_cycles = t1 - t0;
    for (size_t i = 0; i < LANE_COUNT; i++) {
        r->tx_start_rb[i] = REG_READ(I2S_TX_CONF_REG(s_lane[i].port)) & I2S_TX_START;
    }
}

static void stop_both(void)
{
    ESP_ERROR_CHECK(i2s_channel_disable(s_lane[1].tx));
    ESP_ERROR_CHECK(i2s_channel_disable(s_lane[0].tx));
    ESP_ERROR_CHECK(i2s_channel_disable(s_lane[1].rx));
    ESP_ERROR_CHECK(i2s_channel_disable(s_lane[0].rx));
}

static void reader_task(void *arg)
{
    lane_t *l = (lane_t *)arg;
    uint32_t *buf = s_chunk[l->id];
    while (!l->stop) {
        size_t got = 0;
        const esp_err_t e = i2s_channel_read(l->rx, buf, CHUNK_BYTES, &got, READ_TIMEOUT_MS);
        if (e != ESP_OK && e != ESP_ERR_TIMEOUT) {
            l->read_err = e;
            break;
        }
        if (e == ESP_ERR_TIMEOUT) {
            l->read_timeouts++;
        }
        spk_check_feed(&l->chk, buf, got / FRAME_BYTES);
    }
    xTaskNotifyGive(l->waiter);
    vTaskDelete(NULL);
}

static void soak(void)
{
    for (size_t i = 0; i < LANE_COUNT; i++) {
        s_lane[i].waiter = xTaskGetCurrentTaskHandle();
        const BaseType_t ok = xTaskCreatePinnedToCore(reader_task, "spk_rd", READER_STACK_BYTES,
                                                      &s_lane[i], READER_PRIO, NULL, SPIKE_CORE);
        if (ok != pdPASS) {
            ESP_LOGE(TAG, "could not create reader task %u", (unsigned)i);
            abort();
        }
    }
    vTaskDelay(pdMS_TO_TICKS(SPIKE4_SOAK_MS));
    for (size_t i = 0; i < LANE_COUNT; i++) {
        s_lane[i].stop = true;
    }
    for (size_t i = 0; i < LANE_COUNT; i++) {
        (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    }
}

static void evaluate(run_t *r)
{
    for (size_t i = 0; i < LANE_COUNT; i++) {
        const lane_t *l = &s_lane[i];
        r->chk[i] = l->chk;
        r->read_timeouts[i] = l->read_timeouts;
        r->read_err[i] = l->read_err;
        const uint32_t n = (l->ts_n < SPIKE4_TS_MAX) ? l->ts_n : SPIKE4_TS_MAX;
        r->chunks[i] = n;
        r->ivl_min_us[i] = UINT32_MAX;
        r->ivl_max_us[i] = 0U;
        r->lag_first_us[i] = 0;
        r->lag_last_us[i] = 0;
        if (n >= 2U) {
            r->lag_first_us[i] = cyc_delta_us(l->ts[0], l->t_start) - (int32_t)SPIKE_CHUNK_US;
            r->lag_last_us[i] = cyc_delta_us(l->ts[n - 1U], l->t_start) -
                                (int32_t)(n * SPIKE_CHUNK_US);
            for (uint32_t k = 1U; k < n; k++) {
                const uint32_t ivl = (uint32_t)cyc_delta_us(l->ts[k], l->ts[k - 1U]);
                if (ivl < r->ivl_min_us[i]) {
                    r->ivl_min_us[i] = ivl;
                }
                if (ivl > r->ivl_max_us[i]) {
                    r->ivl_max_us[i] = ivl;
                }
            }
        }
    }
    const uint32_t m = (r->chunks[0] < r->chunks[1]) ? r->chunks[0] : r->chunks[1];
    r->xl_first_us = 0;
    r->xl_min_us = INT32_MAX;
    r->xl_max_us = INT32_MIN;
    for (uint32_t k = 0U; k < m; k++) {
        const int32_t d = cyc_delta_us(s_lane[1].ts[k], s_lane[0].ts[k]);
        if (k == 0U) {
            r->xl_first_us = d;
        }
        if (d < r->xl_min_us) {
            r->xl_min_us = d;
        }
        if (d > r->xl_max_us) {
            r->xl_max_us = d;
        }
    }
    if (m == 0U) {
        r->xl_min_us = 0;
        r->xl_max_us = 0;
    }
    for (size_t i = 0; i < LANE_COUNT; i++) {
        const spk_check_t *c = &r->chk[i];
        const int32_t drift = r->lag_last_us[i] - r->lag_first_us[i];
        const int32_t drift_abs = (drift < 0) ? -drift : drift;
        r->pass[i] = c->locked && c->frames_good > 0U && c->frames_bad == 0U &&
                     c->gap_events == 0U && c->relock_events == 0U &&
                     r->read_timeouts[i] == 0U && r->read_err[i] == ESP_OK && r->chunks[i] >= 2U &&
                     (r->ivl_max_us[i] - r->ivl_min_us[i]) <= (uint32_t)SPIKE4_IVL_JITTER_US &&
                     drift_abs <= SPIKE4_DRIFT_US;
    }
}

static void report_cycle(start_method_t m, uint32_t cycle, const run_t *r)
{
    ESP_LOGI(TAG, "%s cycle %2" PRIu32 "%s: skew bound %" PRIu32 " ns, TX_START rb %" PRIu32 "/%" PRIu32
             ", xlane first %" PRId32 " us (min %" PRId32 ", max %" PRId32 ")",
             k_method_name[m], cycle, (cycle == 0U) ? " (cold)" : "", cyc_to_ns(r->skew_cycles),
             (uint32_t)(r->tx_start_rb[0] != 0U), (uint32_t)(r->tx_start_rb[1] != 0U), r->xl_first_us,
             r->xl_min_us, r->xl_max_us);
    for (size_t i = 0; i < LANE_COUNT; i++) {
        const spk_check_t *c = &r->chk[i];
        const int32_t drift = r->lag_last_us[i] - r->lag_first_us[i];
        ESP_LOGI(TAG, "  %s: %s lead %" PRIu64 " (zero %" PRIu32 ") first_seq %" PRIu32 " good %" PRIu64
                 " bad %" PRIu64 " biterr %" PRIu64 " gap %" PRIu32 "/%" PRId64 " slew %" PRIu32
                 " slot %" PRIu32 " relock %" PRIu32,
                 s_lane[i].name, r->pass[i] ? "PASS" : "FAIL", c->lead_frames, c->zero_frames,
                 c->first_seq, c->frames_good, c->frames_bad, c->bit_errors, c->gap_events,
                 c->gap_frames, c->bit_slew_events, c->slot_slip_events, c->relock_events);
        ESP_LOGI(TAG, "      chunks %" PRIu32 " timeouts %" PRIu32 " ivl %" PRIu32 "..%" PRIu32
                 " us lag %" PRId32 " -> %" PRId32 " us (drift %" PRId32 ")%s",
                 r->chunks[i], r->read_timeouts[i], r->ivl_min_us[i], r->ivl_max_us[i],
                 r->lag_first_us[i], r->lag_last_us[i], drift,
                 (r->read_err[i] != ESP_OK) ? " READ ERROR" : "");
    }
}

static void agg_add(agg_t *a, const run_t *r)
{
    const bool first = (a->cycles == 0U);
    a->cycles++;
    if (r->pass[0] && r->pass[1]) {
        a->pass_cycles++;
    }
    const uint32_t skew = cyc_to_ns(r->skew_cycles);
    if (skew > a->skew_ns_max) {
        a->skew_ns_max = skew;
    }
    for (size_t i = 0; i < LANE_COUNT; i++) {
        const spk_check_t *c = &r->chk[i];
        a->bad_frames += (uint32_t)c->frames_bad;
        a->gap_events += c->gap_events;
        a->relocks += c->relock_events;
        a->timeouts += r->read_timeouts[i];
        a->bit_errors += c->bit_errors;
        if ((uint32_t)c->lead_frames > a->lead_max[i]) {
            a->lead_max[i] = (uint32_t)c->lead_frames;
        }
        if (r->tx_start_rb[i] != 0U) {
            a->tx_start_rb_ok++;
        }
        const int32_t drift = r->lag_last_us[i] - r->lag_first_us[i];
        const int32_t drift_abs = (drift < 0) ? -drift : drift;
        if (drift_abs > a->drift_abs_max_us) {
            a->drift_abs_max_us = drift_abs;
        }
        const uint32_t jit = (r->chunks[i] >= 2U) ? (r->ivl_max_us[i] - r->ivl_min_us[i]) : 0U;
        if (jit > a->ivl_jitter_max_us) {
            a->ivl_jitter_max_us = jit;
        }
    }
    if (first || r->xl_first_us < a->xl_first_min_us) {
        a->xl_first_min_us = r->xl_first_us;
    }
    if (first || r->xl_first_us > a->xl_first_max_us) {
        a->xl_first_max_us = r->xl_first_us;
    }
    if (first || r->xl_min_us < a->xl_min_us) {
        a->xl_min_us = r->xl_min_us;
    }
    if (first || r->xl_max_us > a->xl_max_us) {
        a->xl_max_us = r->xl_max_us;
    }
}

static void report_summary(start_method_t m, const agg_t *a)
{
    ESP_LOGI(TAG, "SUMMARY %-8s: %" PRIu32 "/%" PRIu32 " cycles PASS (bench thresholds), bad frames %" PRIu32
             ", bit errors %" PRIu64 ", gap events %" PRIu32 ", relocks %" PRIu32
             ", read timeouts %" PRIu32,
             k_method_name[m], a->pass_cycles, a->cycles, a->bad_frames, a->bit_errors,
             a->gap_events, a->relocks, a->timeouts);
    ESP_LOGI(TAG, "SUMMARY %-8s: skew bound max %" PRIu32 " ns, lead frames max %" PRIu32 "/%" PRIu32
             ", TX_START read back set %" PRIu32 "/%" PRIu32,
             k_method_name[m], a->skew_ns_max, a->lead_max[0], a->lead_max[1], a->tx_start_rb_ok,
             a->cycles * (uint32_t)LANE_COUNT);
    ESP_LOGI(TAG, "SUMMARY %-8s: xlane first chunk %" PRId32 "..%" PRId32 " us, all chunks %" PRId32
             "..%" PRId32 " us, drift max %" PRId32 " us, interval jitter max %" PRIu32 " us",
             k_method_name[m], a->xl_first_min_us, a->xl_first_max_us, a->xl_min_us, a->xl_max_us,
             a->drift_abs_max_us, a->ivl_jitter_max_us);
}

static agg_t run_method(start_method_t m)
{
    agg_t agg = {0};
    ESP_LOGI(TAG, "=== %s start, %u cycles, soak %u ms each ===", k_method_name[m],
             (unsigned)SPIKE4_CYCLES, (unsigned)SPIKE4_SOAK_MS);
    for (size_t i = 0; i < LANE_COUNT; i++) {
        lane_create(&s_lane[i]);
    }
    for (uint32_t c = 0U; c < SPIKE4_CYCLES; c++) {
        run_t r = {0};
        for (size_t i = 0; i < LANE_COUNT; i++) {
            lane_prepare(&s_lane[i]);
        }
        if (m == START_BASELINE) {
            start_baseline(&r);
        } else {
            start_gated(&r);
        }
        soak();
        stop_both();
        evaluate(&r);
        report_cycle(m, c, &r);
        agg_add(&agg, &r);
        vTaskDelay(pdMS_TO_TICKS(CYCLE_GAP_MS));
    }
    for (size_t i = 0; i < LANE_COUNT; i++) {
        lane_destroy(&s_lane[i]);
    }
    report_summary(m, &agg);
    return agg;
}

static void spike_task(void *arg)
{
    (void)arg;
    if (!pins_distinct()) {
        ESP_LOGE(TAG, "SPIKE_PIN_* values must all be distinct GPIOs");
        abort();
    }
    for (size_t i = 0; i < LANE_COUNT; i++) {
        spk_pattern_fill(s_lane[i].id, s_tx_pattern[i], SPIKE_RING_FRAMES);
    }
    ESP_LOGI(TAG, "CONFIGURED (not measured): both masters full duplex, fs=%d Hz, %d slots x %d bit, "
             "mclk_multiple %d, ring %u frames (%u ms), loopback %s",
             SPIKE_SAMPLE_RATE_HZ, SPIKE_SLOTS, SPIKE_SLOT_BITS, SPIKE_MCLK_MULTIPLE,
             (unsigned)SPIKE_RING_FRAMES,
             (unsigned)(SPIKE_RING_FRAMES * 1000U / SPIKE_SAMPLE_RATE_HZ),
             SPIKE4_LOOPBACK_INTERNAL ? "internal (GPIO matrix)" : "external jumper");
    ESP_LOGI(TAG, "Bench thresholds (not product gates): interval jitter %d us, drift %d us",
             SPIKE4_IVL_JITTER_US, SPIKE4_DRIFT_US);

#if SPIKE4_RUN_BASELINE
    const agg_t base = run_method(START_BASELINE);
#endif
#if SPIKE4_RUN_GATED
    const agg_t gated = run_method(START_GATED);
#endif
#if SPIKE4_RUN_BASELINE && !SPIKE4_RUN_GATED
    (void)base;
#endif
#if SPIKE4_RUN_GATED && !SPIKE4_RUN_BASELINE
    (void)gated;
#endif
#if SPIKE4_RUN_BASELINE && SPIKE4_RUN_GATED
    ESP_LOGI(TAG, "COMPARE (GATED minus BASELINE): skew bound max %" PRId32 " ns, xlane first span %"
             PRId32 " us, bad frames %" PRId32 ", gap events %" PRId32 ", lead max lane0 %" PRId32
             " lane1 %" PRId32 " frames",
             (int32_t)gated.skew_ns_max - (int32_t)base.skew_ns_max,
             (gated.xl_first_max_us - gated.xl_first_min_us) -
                 (base.xl_first_max_us - base.xl_first_min_us),
             (int32_t)gated.bad_frames - (int32_t)base.bad_frames,
             (int32_t)gated.gap_events - (int32_t)base.gap_events,
             (int32_t)gated.lead_max[0] - (int32_t)base.lead_max[0],
             (int32_t)gated.lead_max[1] - (int32_t)base.lead_max[1]);
#endif
    ESP_LOGI(TAG, "DONE. Results are UNVERIFIED until a human records them (docs/gate-spike-v4.md).");
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(CYCLE_GAP_MS * 100U));
    }
}

void app_main(void)
{
    /* Start both lanes from one task at the highest priority, on core 1 so that core 0
     * housekeeping does not run between the two start calls. */
    const BaseType_t ok = xTaskCreatePinnedToCore(spike_task, "spike4", TASK_STACK_BYTES, NULL,
                                                  configMAX_PRIORITIES - 1, NULL, SPIKE_CORE);
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "could not create the spike task");
        abort();
    }
}
