/*
 * T40 lane-offset diagnostic (bring-up only).
 *
 * Measures WS1 minus WS0 (first rising edge of lane 1 minus first rising edge of
 * lane 0, the definition used by gate spike v4 and ADR 0018) once per tdmout
 * start, with Wi-Fi and a status web page running. It is a diagnostic, not a
 * control loop: above the ADR 0018 budget it reports and stops; it never tunes
 * the start sequence.
 *
 * Safety: the DAC mute pin is driven low by app_main before this runs and is
 * never touched here (AGENTS S2). Only the silence preload of tdmout_start is
 * played; no test signal is generated (S3). All pins come from board_config.h
 * (S1). The capture code is ported from branch task/gate-spike-v4-ws-capture.
 *
 * Everything this file measures is UNVERIFIED until a human records it in
 * docs/bringup-log.md (AGENTS V1).
 */
#include "bringup_laneoffset.h"

#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "driver/mcpwm_cap.h"
#include "esp_attr.h"
#include "esp_err.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs_flash.h"

#include "board_config.h"
#include "tdmout.h"

#if !defined(CONFIG_XOVER_BRINGUP_MODE_LANEOFFSET)
#error "bringup_laneoffset.c is built only in CONFIG_XOVER_BRINGUP_MODE_LANEOFFSET"
#endif

static const char *TAG = "laneoff";

/* ADR 0018 decision 6: 100 us skew budget between lane 0 and lane 1. Not a Kconfig
 * value on purpose: the budget is a gate (AGENTS V3). */
static const int32_t LO_BUDGET_NS = 100000;
/* Card contract: one capture timer at 80 MHz (12.5 ns per tick). */
static const uint32_t LO_CAP_RES_HZ = 80000000U;
static const int64_t LO_NS_PER_S = 1000000000LL;
/* Interval check: every captured WS interval must be within 1/LO_PERIOD_TOL_DIV of
 * the nominal frame period, otherwise an edge was missed and the cycle is invalid. */
static const int64_t LO_PERIOD_TOL_DIV = 50;
static const uint32_t LO_SETTLE_MS = 100U;
static const uint32_t LO_WIFI_CONNECT_TIMEOUT_MS = 15000U;
static const uint32_t LO_IDLE_MS = 1000U;
static const uint32_t LO_TASK_STACK_BYTES = 6144U;
static const UBaseType_t LO_TASK_PRIORITY = 10U;
static const BaseType_t LO_TASK_CORE = 1; /* tdmout_start/stop belong to core 1 */
static const EventBits_t LO_WIFI_GOT_IP_BIT = BIT0;

#define LO_LANES TDMOUT_LANE_COUNT
#define LO_EDGES 16U
#define LO_STATUS_LEN 512U

_Static_assert(LO_LANES == 2U, "the diagnostic compares exactly two lanes (ADR 0018)");
_Static_assert(CONFIG_XOVER_LANEOFFSET_CYCLES >= 1, "XOVER_LANEOFFSET_CYCLES must be >= 1");
_Static_assert(sizeof(CONFIG_XOVER_LANEOFFSET_WIFI_SSID) - 1U <= sizeof(((wifi_config_t *)0)->sta.ssid),
               "XOVER_LANEOFFSET_WIFI_SSID is longer than the Wi-Fi SSID field");
_Static_assert(sizeof(CONFIG_XOVER_LANEOFFSET_WIFI_PASSWORD) - 1U <= sizeof(((wifi_config_t *)0)->sta.password),
               "XOVER_LANEOFFSET_WIFI_PASSWORD is longer than the Wi-Fi password field");

static const int LO_WS_PIN[LO_LANES] = {XOVER_PIN_I2S_WS, XOVER_PIN_I2S1_WS};

/* Written only by the capture ISR while the timer runs; read by the task after
 * the capture is disarmed. */
typedef struct {
    volatile uint32_t n;
    uint32_t cap[LO_EDGES];
} lo_edges_t;

typedef struct {
    bool ok;
    const char *why;          /* reason when !ok */
    int32_t offset_ns;        /* lane 1 first WS edge minus lane 0 first WS edge */
    int32_t span_ns;          /* max minus min of the paired edge differences */
    int32_t period_ns[LO_LANES];
} lo_cycle_t;

static lo_edges_t s_edges[LO_LANES];
static mcpwm_cap_timer_handle_t s_cap_timer;
static mcpwm_cap_channel_handle_t s_cap_chan[LO_LANES];
static uint32_t s_cap_res_hz;

static EventGroupHandle_t s_wifi_events;
static SemaphoreHandle_t s_status_lock;
static char s_status[LO_STATUS_LEN] = "lane-offset diagnostic: starting\n";

static void lo_set_status(const char *text)
{
    if (xSemaphoreTake(s_status_lock, portMAX_DELAY) == pdTRUE) {
        (void)snprintf(s_status, sizeof(s_status), "%s", text);
        (void)xSemaphoreGive(s_status_lock);
    }
}

/* ---- Web page (stand-in for the xoweb UI, which is still a stub, T11) ---- */

static esp_err_t lo_http_get(httpd_req_t *req)
{
    char copy[LO_STATUS_LEN];
    if (xSemaphoreTake(s_status_lock, portMAX_DELAY) != pdTRUE) {
        return ESP_FAIL;
    }
    (void)snprintf(copy, sizeof(copy), "%s", s_status);
    (void)xSemaphoreGive(s_status_lock);
    ESP_ERROR_CHECK(httpd_resp_set_type(req, "text/plain"));
    return httpd_resp_sendstr(req, copy);
}

static void lo_http_start(void)
{
    httpd_handle_t server = NULL;
    const httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    const esp_err_t err = httpd_start(&server, &cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "web page not started: %s", esp_err_to_name(err));
        return;
    }
    const httpd_uri_t root = {.uri = "/", .method = HTTP_GET, .handler = lo_http_get, .user_ctx = NULL};
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &root));
    ESP_LOGI(TAG, "web page running on port %u", (unsigned int)cfg.server_port);
}

/* ---- Wi-Fi station ---- */

static void lo_wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && (id == WIFI_EVENT_STA_START || id == WIFI_EVENT_STA_DISCONNECTED)) {
        (void)esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *ev = (const ip_event_got_ip_t *)data;
        ESP_LOGI(TAG, "Wi-Fi connected, web page at http://" IPSTR "/", IP2STR(&ev->ip_info.ip));
        (void)xEventGroupSetBits(s_wifi_events, LO_WIFI_GOT_IP_BIT);
    }
}

/* Returns true when the radio was started (connected or not). */
static bool lo_wifi_start(void)
{
    if (strlen(CONFIG_XOVER_LANEOFFSET_WIFI_SSID) == 0U) {
        ESP_LOGW(TAG, "no Wi-Fi SSID configured (XOVER_LANEOFFSET_WIFI_SSID empty): measuring WITHOUT Wi-Fi");
        return false;
    }
    const esp_err_t nvs = nvs_flash_init();
    if (nvs != ESP_OK) {
        /* No erase here: the NVS partition will hold the upload token (X2). */
        ESP_LOGE(TAG, "nvs_flash_init failed (%s): measuring WITHOUT Wi-Fi", esp_err_to_name(nvs));
        return false;
    }
    s_wifi_events = xEventGroupCreate();
    if (s_wifi_events == NULL) {
        ESP_LOGE(TAG, "no memory for the Wi-Fi event group: measuring WITHOUT Wi-Fi");
        return false;
    }
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    (void)esp_netif_create_default_wifi_sta();
    const wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, lo_wifi_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, lo_wifi_event, NULL));

    wifi_config_t wcfg;
    (void)memset(&wcfg, 0, sizeof(wcfg));
    (void)memcpy(wcfg.sta.ssid, CONFIG_XOVER_LANEOFFSET_WIFI_SSID, strlen(CONFIG_XOVER_LANEOFFSET_WIFI_SSID));
    (void)memcpy(wcfg.sta.password, CONFIG_XOVER_LANEOFFSET_WIFI_PASSWORD,
                 strlen(CONFIG_XOVER_LANEOFFSET_WIFI_PASSWORD));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wcfg));
    ESP_ERROR_CHECK(esp_wifi_start());

    const EventBits_t bits = xEventGroupWaitBits(s_wifi_events, LO_WIFI_GOT_IP_BIT, pdFALSE, pdTRUE,
                                                 pdMS_TO_TICKS(LO_WIFI_CONNECT_TIMEOUT_MS));
    if ((bits & LO_WIFI_GOT_IP_BIT) == 0U) {
        ESP_LOGW(TAG, "Wi-Fi not connected after %" PRIu32 " ms; radio stays on and keeps retrying",
                 LO_WIFI_CONNECT_TIMEOUT_MS);
    }
    return true;
}

/* ---- MCPWM capture of both WS pins (ported from gate spike v4) ---- */

static bool IRAM_ATTR lo_cap_cb(mcpwm_cap_channel_handle_t chan, const mcpwm_capture_event_data_t *edata,
                                void *user_ctx)
{
    (void)chan;
    lo_edges_t *e = (lo_edges_t *)user_ctx;
    const uint32_t n = e->n;
    if (n < LO_EDGES) {
        e->cap[n] = edata->cap_value;
        e->n = n + 1U;
    }
    return false;
}

/* Both channels hang on one capture timer, so the edge times share one time base.
 * Created after tdmout_init: the capture driver switches the pad to GPIO function
 * and enables its input; io_loop_back keeps the output enable so the I2S signal
 * routed through the GPIO matrix still drives the pad (UNVERIFIED on hardware). */
static esp_err_t lo_capture_create(void)
{
    const mcpwm_capture_timer_config_t tcfg = {
        .group_id = 0,
        .clk_src = MCPWM_CAPTURE_CLK_SRC_DEFAULT,
        /* 0: on the S3 the capture timer runs from APB and its resolution is not
         * adjustable (the driver warns if one is given). 80 MHz is checked below. */
        .resolution_hz = 0U,
    };
    esp_err_t err = mcpwm_new_capture_timer(&tcfg, &s_cap_timer);
    if (err != ESP_OK) {
        return err;
    }
    err = mcpwm_capture_timer_get_resolution(s_cap_timer, &s_cap_res_hz);
    if (err != ESP_OK) {
        return err;
    }
    if (s_cap_res_hz != LO_CAP_RES_HZ) {
        ESP_LOGE(TAG, "capture timer runs at %" PRIu32 " Hz, card needs %" PRIu32 " Hz", s_cap_res_hz,
                 LO_CAP_RES_HZ);
        return ESP_ERR_INVALID_STATE;
    }
    for (size_t i = 0U; i < LO_LANES; i++) {
        const mcpwm_capture_channel_config_t ccfg = {
            .gpio_num = LO_WS_PIN[i],
            .prescale = 1U,
            .flags = {.pos_edge = true, .neg_edge = false, .io_loop_back = true},
        };
        err = mcpwm_new_capture_channel(s_cap_timer, &ccfg, &s_cap_chan[i]);
        if (err != ESP_OK) {
            return err;
        }
        const mcpwm_capture_event_callbacks_t cbs = {.on_cap = lo_cap_cb};
        err = mcpwm_capture_channel_register_event_callbacks(s_cap_chan[i], &cbs, &s_edges[i]);
        if (err != ESP_OK) {
            return err;
        }
    }
    return ESP_OK;
}

/* Order as in the ESP-IDF capture example: channels, then timer enable, then start. */
static void lo_capture_arm(void)
{
    for (size_t i = 0U; i < LO_LANES; i++) {
        s_edges[i].n = 0U;
        ESP_ERROR_CHECK(mcpwm_capture_channel_enable(s_cap_chan[i]));
    }
    ESP_ERROR_CHECK(mcpwm_capture_timer_enable(s_cap_timer));
    ESP_ERROR_CHECK(mcpwm_capture_timer_start(s_cap_timer));
}

static void lo_capture_disarm(void)
{
    ESP_ERROR_CHECK(mcpwm_capture_timer_stop(s_cap_timer));
    ESP_ERROR_CHECK(mcpwm_capture_timer_disable(s_cap_timer));
    for (size_t i = 0U; i < LO_LANES; i++) {
        ESP_ERROR_CHECK(mcpwm_capture_channel_disable(s_cap_chan[i]));
    }
}

static int32_t lo_ticks_to_ns(int32_t ticks)
{
    return (int32_t)(((int64_t)ticks * LO_NS_PER_S) / (int64_t)s_cap_res_hz);
}

static lo_cycle_t lo_evaluate(void)
{
    lo_cycle_t r = {.ok = false, .why = "", .offset_ns = 0, .span_ns = 0, .period_ns = {0, 0}};
    const int64_t nominal_ns = LO_NS_PER_S / (int64_t)XOVER_SAMPLE_RATE_HZ;
    uint32_t n[LO_LANES];
    for (size_t i = 0U; i < LO_LANES; i++) {
        n[i] = (s_edges[i].n < LO_EDGES) ? s_edges[i].n : LO_EDGES;
        if (n[i] < 2U) {
            r.why = "fewer than 2 WS edges captured on a lane";
            return r;
        }
        for (uint32_t k = 1U; k < n[i]; k++) {
            const int64_t d = lo_ticks_to_ns((int32_t)(s_edges[i].cap[k] - s_edges[i].cap[k - 1U]));
            const int64_t err = (d > nominal_ns) ? (d - nominal_ns) : (nominal_ns - d);
            if (err > nominal_ns / LO_PERIOD_TOL_DIV) {
                r.why = "WS interval off the frame period (missed or extra edge)";
                return r;
            }
        }
        const uint32_t span = s_edges[i].cap[n[i] - 1U] - s_edges[i].cap[0];
        r.period_ns[i] = (int32_t)(((int64_t)span * LO_NS_PER_S) / (int64_t)s_cap_res_hz / (int64_t)(n[i] - 1U));
    }
    const uint32_t m = (n[0] < n[1]) ? n[0] : n[1];
    int32_t dmin = INT32_MAX;
    int32_t dmax = INT32_MIN;
    for (uint32_t k = 0U; k < m; k++) {
        const int32_t d = lo_ticks_to_ns((int32_t)(s_edges[1].cap[k] - s_edges[0].cap[k]));
        if (k == 0U) {
            r.offset_ns = d;
        }
        dmin = (d < dmin) ? d : dmin;
        dmax = (d > dmax) ? d : dmax;
    }
    r.span_ns = dmax - dmin;
    r.ok = true;
    return r;
}

static void lo_idle_forever(void)
{
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(LO_IDLE_MS));
    }
}

static void lo_task(void *arg)
{
    (void)arg;
    char line[LO_STATUS_LEN];
    esp_err_t err = tdmout_init();
    if (err == ESP_OK) {
        err = lo_capture_create();
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "setup failed: %s; diagnostic stopped", esp_err_to_name(err));
        lo_set_status("lane-offset diagnostic: setup failed, see serial log\n");
        lo_idle_forever();
    }
    ESP_LOGI(TAG, "capture %" PRIu32 " Hz, WS0 GPIO%d, WS1 GPIO%d, %d cycles of %d ms, budget %" PRId32 " ns",
             s_cap_res_hz, LO_WS_PIN[0], LO_WS_PIN[1], CONFIG_XOVER_LANEOFFSET_CYCLES,
             CONFIG_XOVER_LANEOFFSET_RUN_MS, LO_BUDGET_NS);

    int32_t omin = INT32_MAX;
    int32_t omax = INT32_MIN;
    int64_t osum = 0;
    int32_t span_max = 0;
    uint32_t valid = 0U;
    uint32_t invalid = 0U;
    bool over_budget = false;

    for (uint32_t c = 0U; c < (uint32_t)CONFIG_XOVER_LANEOFFSET_CYCLES; c++) {
        lo_capture_arm();
        /* tdmout_start preloads silence; the mute pin stays low (S2, S3). */
        err = tdmout_start();
        if (err == ESP_OK) {
            vTaskDelay(pdMS_TO_TICKS(CONFIG_XOVER_LANEOFFSET_RUN_MS));
            err = tdmout_stop();
        }
        lo_capture_disarm();
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "cycle %" PRIu32 ": tdmout start/stop failed: %s; diagnostic stopped", c,
                     esp_err_to_name(err));
            lo_set_status("lane-offset diagnostic: tdmout failed, see serial log\n");
            lo_idle_forever();
        }

        const lo_cycle_t r = lo_evaluate();
        if (!r.ok) {
            invalid++;
            ESP_LOGW(TAG, "cycle %" PRIu32 ": INVALID (%s), edges %" PRIu32 "/%" PRIu32, c, r.why, s_edges[0].n,
                     s_edges[1].n);
        } else {
            valid++;
            osum += r.offset_ns;
            omin = (r.offset_ns < omin) ? r.offset_ns : omin;
            omax = (r.offset_ns > omax) ? r.offset_ns : omax;
            span_max = (r.span_ns > span_max) ? r.span_ns : span_max;
            ESP_LOGI(TAG, "cycle %" PRIu32 ": WS1-WS0 %" PRId32 " ns (span %" PRId32 " ns, period %" PRId32
                     "/%" PRId32 " ns)", c, r.offset_ns, r.span_ns, r.period_ns[0], r.period_ns[1]);
            const int32_t mag = (r.offset_ns < 0) ? -r.offset_ns : r.offset_ns;
            if (mag > LO_BUDGET_NS) {
                over_budget = true;
                ESP_LOGE(TAG, "cycle %" PRIu32 ": |WS1-WS0| %" PRId32 " ns is ABOVE the %" PRId32
                         " ns budget (ADR 0018); stopping, not tuning", c, mag, LO_BUDGET_NS);
                break;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(LO_SETTLE_MS));
    }

    if (valid == 0U) {
        (void)snprintf(line, sizeof(line), "lane-offset: no valid cycle (%" PRIu32 " invalid)\n", invalid);
    } else {
        const int32_t mean = (int32_t)(osum / (int64_t)valid);
        (void)snprintf(line, sizeof(line),
                       "lane-offset: %s; WS1-WS0 min %" PRId32 " mean %" PRId32 " max %" PRId32
                       " ns over %" PRIu32 " valid cycles (%" PRIu32 " invalid), max in-cycle span %" PRId32
                       " ns, budget %" PRId32 " ns. UNVERIFIED until recorded by a human.\n",
                       over_budget ? "OVER BUDGET, stopped" : "within budget", omin, mean, omax, valid, invalid,
                       span_max, LO_BUDGET_NS);
    }
    ESP_LOGI(TAG, "SUMMARY %s", line);
    lo_set_status(line);
    lo_idle_forever();
}

void bringup_laneoffset_run(void)
{
    s_status_lock = xSemaphoreCreateMutex();
    if (s_status_lock == NULL) {
        ESP_LOGE(TAG, "no memory for the status lock; diagnostic stopped");
        lo_idle_forever();
    }
    if (lo_wifi_start()) {
        lo_http_start();
    }
    if (xTaskCreatePinnedToCore(lo_task, "laneoff", LO_TASK_STACK_BYTES, NULL, LO_TASK_PRIORITY, NULL,
                                LO_TASK_CORE) != pdPASS) {
        ESP_LOGE(TAG, "measurement task not created; diagnostic stopped");
    }
    lo_idle_forever();
}
