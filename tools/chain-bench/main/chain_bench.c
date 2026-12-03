/* V1-28 chain bench: cycles of dspfeed_process_block for the worst-case V1 chain.
 * Workload: 2 inputs x 3 pre filters, 6 outputs x 15 PEQ (96 sections in total), protection on
 * all six slots (4 weighting, 2 thermal). Results are only valid when printed by a real board. */
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_cpu.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

#include "dspchain.h"
#include "dspfeed.h"
#include "dspprot.h"

#define CB_CPU_MHZ          240U
#define CB_TIMED_BLOCKS     10000U
#define CB_WARMUP_BLOCKS    200U
#define CB_YIELD_INTERVAL   64U
#define CB_TASK_STACK       8192U
#define CB_TASK_PRIO        20
#define CB_TASK_CORE        1
#define CB_PEQ_PER_OUTPUT   15U
#define CB_PRE_PER_INPUT    3U
#define CB_NUM_INPUTS       2U
#define CB_LCG_MUL          1664525U
#define CB_LCG_ADD          1013904223U
#define CB_LCG_SHIFT        8U
#define CB_NOISE_MASK       0x3FFFFFU
#define CB_NOISE_MID        0x200000
#define CB_ARENA_ALIGN      8U
#define CB_WIFI_POLL_MS     250U
#define CB_MS_PER_S         1000U

typedef struct { const char *phase; uint32_t min, p50, p99, max; uint32_t stack_free; uint32_t heap_free; uint32_t heap_min; uint32_t state; } cb_row_t;

static dspfeed_t s_feed;
static dspengine_t s_engine;
static uint32_t s_lcg = 1U;

static void cb_peq(dspchain_filter_t *f, uint32_t i)
{
    f->type = DSPCHAIN_F_PEQ;
    f->f_hz = 60.0 * (double)(i + 1U) * 1.4;
    f->q = 1.0;
    f->gain_db = (i % 2U == 0U) ? 2.0 : -2.0;
}

static void cb_fill_cfg(dspchain_cfg_t *c)
{
    memset(c, 0, sizeof(*c));
    c->n_inputs = (uint8_t)CB_NUM_INPUTS;
    c->n_pre = (uint8_t)CB_NUM_INPUTS;
    for (uint32_t ch = 0U; ch < CB_NUM_INPUTS; ++ch) {
        c->inputs[ch] = (uint8_t)ch;
        c->pre[ch].channel = (uint8_t)ch;
        c->pre[ch].n = (uint8_t)CB_PRE_PER_INPUT;
        for (uint32_t i = 0U; i < CB_PRE_PER_INPUT; ++i) {
            cb_peq(&c->pre[ch].f[i], i + ch);
        }
    }
    c->n_outputs = (uint8_t)DSPCHAIN_MAX_OUTPUTS;
    for (uint32_t o = 0U; o < DSPCHAIN_MAX_OUTPUTS; ++o) {
        dspchain_out_cfg_t *out = &c->out[o];
        out->slot = (uint8_t)o;
        out->n_in = (uint8_t)CB_NUM_INPUTS;
        for (uint32_t ch = 0U; ch < CB_NUM_INPUTS; ++ch) {
            out->in[ch].channel = (uint8_t)ch;
            out->in[ch].weight = 0.5;
        }
        out->n_filters = (uint8_t)CB_PEQ_PER_OUTPUT;
        for (uint32_t i = 0U; i < CB_PEQ_PER_OUTPUT; ++i) {
            cb_peq(&out->filters[i], i + o);
        }
        out->gain_db = 0.0;
        out->polarity = 1;
        out->delay_samples = 0U;
    }
}

static void cb_fill_prot(dspprot_cfg_t *p)
{
    static const dspchain_filter_t weighting[DSPPROT_MAX_WEIGHTING] = {
        { DSPCHAIN_F_HP2, 30.0, 0.707, 0.0 },
        { DSPCHAIN_F_LP2, 18000.0, 0.707, 0.0 },
        { DSPCHAIN_F_PEQ, 1000.0, 1.0, 3.0 },
        { DSPCHAIN_F_PEQ, 3000.0, 2.0, -3.0 },
    };
    memset(p, 0, sizeof(*p));
    p->n_outputs = (uint8_t)DSPCHAIN_MAX_OUTPUTS;
    for (uint32_t o = 0U; o < DSPCHAIN_MAX_OUTPUTS; ++o) {
        dspprot_out_cfg_t *out = &p->out[o];
        out->slot = (uint8_t)o;
        out->n_weighting = (uint8_t)DSPPROT_MAX_WEIGHTING;
        for (uint32_t i = 0U; i < DSPPROT_MAX_WEIGHTING; ++i) {
            out->weighting[i] = weighting[i];
        }
        out->peak_threshold_dbfs = -3.0;
        out->hold_ms = 10.0;
        out->n_thermal = (uint8_t)DSPPROT_MAX_THERMAL;
        out->thermal[0].rms_threshold_dbfs = -12.0;
        out->thermal[0].rms_tau_ms = 200.0;
        out->thermal[1].rms_threshold_dbfs = -15.0;
        out->thermal[1].rms_tau_ms = 2000.0;
        out->release_ms = 200.0;
        out->ceiling_dbfs = -1.0;
    }
}

static void *cb_arena(size_t bytes)
{
    return heap_caps_aligned_alloc(CB_ARENA_ALIGN, bytes, MALLOC_CAP_INTERNAL);
}

static bool cb_setup(void)
{
    static dspchain_cfg_t cfg;
    static dspprot_cfg_t pcfg;
    size_t cbytes = 0U, pbytes = 0U, used = 0U;
    dspchain_t *chain = NULL;
    dspprot_t *prot = NULL;
    float ceil_lin[DSPCHAIN_NUM_SLOTS];

    cb_fill_cfg(&cfg);
    cb_fill_prot(&pcfg);
    if (dspchain_size(&cfg, &cbytes) != DSPCHAIN_OK || dspprot_size(&pcfg, &pbytes) != DSPPROT_OK) {
        printf("CHAIN-BENCH FAIL size\n");
        return false;
    }
    void *carena = cb_arena(cbytes);
    void *parena = cb_arena(pbytes);
    if (carena == NULL || parena == NULL) {
        printf("CHAIN-BENCH FAIL arena\n");
        return false;
    }
    if (dspchain_build(&cfg, carena, cbytes, &chain, &used) != DSPCHAIN_OK ||
        dspprot_build(&pcfg, parena, pbytes, &prot, &used) != DSPPROT_OK ||
        dspprot_ceilings(prot, ceil_lin) != DSPPROT_OK) {
        printf("CHAIN-BENCH FAIL build\n");
        return false;
    }
    printf("CHAIN-BENCH sections=%u chain_bytes=%u prot_bytes=%u\n",
           (unsigned)dspchain_section_count(chain), (unsigned)cbytes, (unsigned)pbytes);
    dspfeed_init(&s_feed);
    dspengine_init(&s_engine);
    if (dspengine_set_protect(&s_engine, dspprot_process, prot, dspprot_slot_mask(prot),
                              ceil_lin, XOVER_LIMITER_LOOKAHEAD_SAMPLES) != DSPCHAIN_OK ||
        dspengine_request_activate(&s_engine, chain) != DSPCHAIN_OK) {
        printf("CHAIN-BENCH FAIL engine\n");
        return false;
    }
    return true;
}

static void cb_noise(dspfeed_frame_t *frames)
{
    for (uint32_t i = 0U; i < DSPFEED_FRAMES; ++i) {
        s_lcg = s_lcg * CB_LCG_MUL + CB_LCG_ADD;
        const int32_t l = (int32_t)((s_lcg >> CB_LCG_SHIFT) & CB_NOISE_MASK) - CB_NOISE_MID;
        s_lcg = s_lcg * CB_LCG_MUL + CB_LCG_ADD;
        const int32_t r = (int32_t)((s_lcg >> CB_LCG_SHIFT) & CB_NOISE_MASK) - CB_NOISE_MID;
        frames[i].left = l; /* +-2^21: -12 dBFS peak in s24 */
        frames[i].right = r;
    }
}

static int cb_cmp(const void *a, const void *b)
{
    const uint32_t x = *(const uint32_t *)a;
    const uint32_t y = *(const uint32_t *)b;
    return (x > y) - (x < y);
}

static bool cb_run_phase(const char *name, cb_row_t *row)
{
    static dspfeed_frame_t frames[DSPFEED_FRAMES];
    uint32_t *samples = heap_caps_malloc(CB_TIMED_BLOCKS * sizeof(uint32_t), MALLOC_CAP_INTERNAL);

    if (samples == NULL) {
        printf("CHAIN-BENCH FAIL samples\n");
        return false;
    }
    for (uint32_t b = 0U; b < CB_WARMUP_BLOCKS; ++b) {
        cb_noise(frames);
        (void)dspfeed_process_block(&s_feed, &s_engine, frames, DSPFEED_FRAMES);
    }
    for (uint32_t b = 0U; b < CB_TIMED_BLOCKS; ++b) {
        cb_noise(frames);
        const uint32_t t0 = esp_cpu_get_cycle_count();
        const dspchain_err_t err = dspfeed_process_block(&s_feed, &s_engine, frames, DSPFEED_FRAMES);
        samples[b] = esp_cpu_get_cycle_count() - t0;
        if (err != DSPCHAIN_OK) {
            printf("CHAIN-BENCH FAIL process err=%d\n", (int)err);
            heap_caps_free(samples);
            return false;
        }
        if ((b % CB_YIELD_INTERVAL) == (CB_YIELD_INTERVAL - 1U)) {
            vTaskDelay(1);
        }
    }
    row->phase = name;
    row->stack_free = (uint32_t)uxTaskGetStackHighWaterMark(NULL) * (uint32_t)sizeof(StackType_t);
    row->heap_free = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    row->heap_min = (uint32_t)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
    row->state = (uint32_t)dspengine_state(&s_engine);
    qsort(samples, CB_TIMED_BLOCKS, sizeof(uint32_t), cb_cmp);
    row->min = samples[0];
    row->p50 = samples[CB_TIMED_BLOCKS / 2U];
    row->p99 = samples[(CB_TIMED_BLOCKS * 99U) / 100U];
    row->max = samples[CB_TIMED_BLOCKS - 1U];
    heap_caps_free(samples);
    return true;
}

static void cb_print_row(const cb_row_t *r)
{
    const uint32_t v[4] = { r->min, r->p50, r->p99, r->max };
    printf("| %s |", r->phase);
    for (uint32_t i = 0U; i < 4U; ++i) {
        printf(" %" PRIu32 " (%" PRIu32 ".%02" PRIu32 " us) |", v[i], v[i] / CB_CPU_MHZ,
               ((v[i] % CB_CPU_MHZ) * 100U) / CB_CPU_MHZ);
    }
    printf(" %" PRIu32 " | %" PRIu32 " | %" PRIu32 " | %" PRIu32 " |\n", r->stack_free, r->heap_free,
           r->heap_min, r->state);
}

static bool cb_wifi_up(void)
{
    if (CONFIG_CHAINBENCH_WIFI_SSID[0] == '\0') {
        return false;
    }
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        (void)nvs_flash_erase();
        e = nvs_flash_init();
    }
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    wifi_config_t wc;
    memset(&wc, 0, sizeof(wc));
    strlcpy((char *)wc.sta.ssid, CONFIG_CHAINBENCH_WIFI_SSID, sizeof(wc.sta.ssid));
    strlcpy((char *)wc.sta.password, CONFIG_CHAINBENCH_WIFI_PASS, sizeof(wc.sta.password));
    esp_netif_t *netif = NULL;
    if (e != ESP_OK || esp_netif_init() != ESP_OK || esp_event_loop_create_default() != ESP_OK) {
        return false;
    }
    netif = esp_netif_create_default_wifi_sta();
    if (netif == NULL || esp_wifi_init(&init) != ESP_OK || esp_wifi_set_mode(WIFI_MODE_STA) != ESP_OK ||
        esp_wifi_set_config(WIFI_IF_STA, &wc) != ESP_OK || esp_wifi_start() != ESP_OK ||
        esp_wifi_connect() != ESP_OK) {
        return false;
    }
    for (uint32_t t = 0U; t < CONFIG_CHAINBENCH_WIFI_WAIT_S * CB_MS_PER_S; t += CB_WIFI_POLL_MS) {
        esp_netif_ip_info_t ip;
        if (esp_netif_get_ip_info(netif, &ip) == ESP_OK && ip.ip.addr != 0U) {
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(CB_WIFI_POLL_MS));
    }
    return false;
}

static void cb_task(void *arg)
{
    (void)arg;
    cb_row_t rows[2];
    uint32_t n = 0U;

    if (cb_setup() && cb_run_phase("wifi off", &rows[n])) {
        ++n;
        if (cb_wifi_up()) {
            if (cb_run_phase("wifi on", &rows[n])) {
                ++n;
            }
        } else {
            printf("CHAIN-BENCH wifi phase skipped (no SSID or no IP)\n");
        }
    }
    printf("CHAIN-BENCH TABLE blocks=%u cpu=%u MHz\n", (unsigned)CB_TIMED_BLOCKS,
           (unsigned)CB_CPU_MHZ);
    printf("| phase | min | p50 | p99 | max | stack free B | heap free B | heap min B | engine state |\n");
    printf("|---|---|---|---|---|---|---|---|---|\n");
    for (uint32_t i = 0U; i < n; ++i) {
        cb_print_row(&rows[i]);
    }
    printf("CHAIN-BENCH DONE\n");
    vTaskDelete(NULL);
}

void app_main(void)
{
    (void)xTaskCreatePinnedToCore(cb_task, "chainbench", CB_TASK_STACK, NULL, CB_TASK_PRIO, NULL,
                                  CB_TASK_CORE);
}
