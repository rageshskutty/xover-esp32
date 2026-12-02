/*
 * ESP-IDF glue for the admin window (ADR 0014 P3, ADR 0021). Core 0 only.
 *
 * One task owns the state machine. Other tasks (Wi-Fi event loop, HTTP
 * server, USB serial console) only post events to its queue. The AP SSID
 * and passphrase are per-device secrets read from NVS when the window opens
 * (X2); they are never logged and are wiped from RAM after use.
 * Behaviour on hardware is UNVERIFIED.
 */
#include "adminwin_idf.h"

#include <stdatomic.h>
#include <stdint.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

#include "admin_window.h"
#include "board_config.h"

/*
 * Button level. GPIO0 is a strapping pin (ESP32-S3-WROOM-1 datasheet v1.8,
 * section 4, as recorded in docs/hw-pinmap.md); the dev board's BOOT key pulls
 * it low to select the download boot, so "pressed" is level 0 with the
 * internal pull-up enabled. Not in board_config.h yet: docs/questions.md Q16.
 * A wrong level still needs a physical key press to open the window.
 */
#define BUTTON_PRESSED_LEVEL 0
/* LED: GPIO21 -> 470 ohm -> LED -> GND (docs/hw-pinmap.md), lit at level 1. */
#define LED_ON_LEVEL 1

#define POLL_MS            10U
#define TASK_STACK_BYTES   4096U
#define TASK_PRIORITY      5U
#define TASK_CORE          0
#define QUEUE_DEPTH        8U
#define QUEUE_WAIT_MS      10U
#define NVS_NAMESPACE      "xover_adm"   /* ADR 0021 */
#define NVS_KEY_SSID       "ap_ssid"
#define NVS_KEY_PSK        "ap_psk"
#define SSID_MAX           32U           /* 802.11 SSID length */
#define PSK_MIN            8U            /* WPA2 passphrase 8..63 */
#define PSK_MAX            63U
#define AP_MAX_STATIONS    1U
#define MS_PER_S           1000U

static const char *TAG = "adminwin";

typedef enum {
    EVT_SERIAL_ARM = 0,
    EVT_STA_JOIN,
    EVT_STA_LEAVE,
    EVT_AUTH_FAIL,
    EVT_COMMIT
} evt_t;

static QueueHandle_t s_queue;
static atomic_bool s_mute_required = true; /* fail closed until the first poll */
static atomic_bool s_window_open = false;
static bool s_wifi_ready;
static bool s_ap_running;
static httpd_handle_t s_httpd;
static adminwin_led_t s_last_led = ADMINWIN_LED_OFF;

static uint32_t now_ms(void)
{
    return (uint32_t)((uint64_t)esp_timer_get_time() / 1000U);
}

static void wipe(void *p, size_t n)
{
    volatile uint8_t *v = p;
    for (size_t i = 0U; i < n; i++) {
        v[i] = 0U;
    }
}

static esp_err_t post(evt_t e)
{
    if (s_queue == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    return (xQueueSend(s_queue, &e, pdMS_TO_TICKS(QUEUE_WAIT_MS)) == pdTRUE) ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t adminwin_idf_serial_arm(void) { return post(EVT_SERIAL_ARM); }
esp_err_t adminwin_idf_report_auth_fail(void) { return post(EVT_AUTH_FAIL); }
esp_err_t adminwin_idf_report_commit(void) { return post(EVT_COMMIT); }
bool adminwin_idf_mute_required(void) { return atomic_load(&s_mute_required); }
bool adminwin_idf_window_open(void) { return atomic_load(&s_window_open); }

static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)data;
    if (base != WIFI_EVENT) {
        return;
    }
    if (id == WIFI_EVENT_AP_STACONNECTED) {
        (void)post(EVT_STA_JOIN);
    } else if (id == WIFI_EVENT_AP_STADISCONNECTED) {
        (void)post(EVT_STA_LEAVE);
    }
}

/* Placeholder status page. The admin upload page and routes are CTRL-API and
 * WEB-UI; until then the window serves only this text. */
static esp_err_t status_get(httpd_req_t *req)
{
    static const char body[] =
        "<!doctype html><title>xover admin</title>"
        "<p>Admin window open. Outputs are muted.</p>"
        "<p>Changing protection can damage speakers and amplifiers.</p>"
        "<p>The upload page is not implemented yet (CTRL-API, WEB-UI).</p>";
    esp_err_t rc = httpd_resp_set_type(req, "text/html");
    if (rc == ESP_OK) {
        rc = httpd_resp_send(req, body, (ssize_t)(sizeof(body) - 1U));
    }
    return rc;
}

static esp_err_t wifi_prepare(void)
{
    if (s_wifi_ready) {
        return ESP_OK;
    }
    esp_err_t rc = esp_netif_init();
    if (rc != ESP_OK) {
        return rc;
    }
    rc = esp_event_loop_create_default();
    if (rc != ESP_OK && rc != ESP_ERR_INVALID_STATE) {
        return rc;
    }
    if (esp_netif_create_default_wifi_ap() == NULL) {
        return ESP_FAIL;
    }
    const wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    rc = esp_wifi_init(&init);
    if (rc != ESP_OK) {
        return rc;
    }
    rc = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event, NULL);
    if (rc == ESP_OK) {
        rc = esp_wifi_set_storage(WIFI_STORAGE_RAM); /* never persist the AP secret by the driver */
    }
    if (rc == ESP_OK) {
        rc = esp_wifi_set_mode(WIFI_MODE_AP);
    }
    s_wifi_ready = (rc == ESP_OK);
    return rc;
}

/* Reads SSID and passphrase from NVS into cfg. No value is logged. */
static esp_err_t load_ap_secret(wifi_config_t *cfg)
{
    nvs_handle_t h;
    esp_err_t rc = nvs_open(NVS_NAMESPACE, NVS_READONLY, &h);
    if (rc != ESP_OK) {
        return rc;
    }
    char ssid[SSID_MAX + 1U];
    char psk[PSK_MAX + 1U];
    size_t ssid_len = sizeof(ssid);
    size_t psk_len = sizeof(psk);
    rc = nvs_get_str(h, NVS_KEY_SSID, ssid, &ssid_len);
    if (rc == ESP_OK) {
        rc = nvs_get_str(h, NVS_KEY_PSK, psk, &psk_len);
    }
    nvs_close(h);
    /* nvs_get_str lengths include the terminating NUL. */
    if (rc == ESP_OK && (ssid_len < 2U || ssid_len > SSID_MAX + 1U ||
                         psk_len < PSK_MIN + 1U || psk_len > PSK_MAX + 1U)) {
        rc = ESP_ERR_INVALID_SIZE;
    }
    if (rc == ESP_OK) {
        memcpy(cfg->ap.ssid, ssid, ssid_len - 1U);
        cfg->ap.ssid_len = (uint8_t)(ssid_len - 1U);
        memcpy(cfg->ap.password, psk, psk_len - 1U);
    }
    wipe(ssid, sizeof(ssid));
    wipe(psk, sizeof(psk));
    return rc;
}

static esp_err_t ap_start(void)
{
    esp_err_t rc = wifi_prepare();
    if (rc != ESP_OK) {
        return rc;
    }
    wifi_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    rc = load_ap_secret(&cfg);
    if (rc == ESP_OK) {
        cfg.ap.channel = (uint8_t)CONFIG_XOVER_ADMIN_AP_CHANNEL;
        cfg.ap.authmode = WIFI_AUTH_WPA2_PSK;
        cfg.ap.ssid_hidden = 1U;
        cfg.ap.max_connection = (uint8_t)AP_MAX_STATIONS;
        rc = esp_wifi_set_config(WIFI_IF_AP, &cfg);
    }
    wipe(&cfg, sizeof(cfg));
    if (rc == ESP_OK) {
        rc = esp_wifi_start();
    }
    if (rc == ESP_OK) {
        httpd_config_t hc = HTTPD_DEFAULT_CONFIG();
        hc.core_id = TASK_CORE;
        rc = httpd_start(&s_httpd, &hc);
        if (rc == ESP_OK) {
            static const httpd_uri_t root = {
                .uri = "/", .method = HTTP_GET, .handler = status_get, .user_ctx = NULL,
            };
            rc = httpd_register_uri_handler(s_httpd, &root);
        }
    }
    s_ap_running = true; /* stop paths below tolerate partial starts */
    return rc;
}

static void ap_stop(void)
{
    if (s_httpd != NULL) {
        if (httpd_stop(s_httpd) != ESP_OK) {
            ESP_LOGE(TAG, "httpd_stop failed");
        }
        s_httpd = NULL;
    }
    if (s_ap_running) {
        const esp_err_t rc = esp_wifi_stop();
        if (rc != ESP_OK && rc != ESP_ERR_WIFI_NOT_INIT && rc != ESP_ERR_WIFI_NOT_STARTED) {
            ESP_LOGE(TAG, "esp_wifi_stop: %s", esp_err_to_name(rc));
        }
        s_ap_running = false;
    }
}

static const char *src_str(adminwin_arm_src_t s)
{
    return (s == ADMINWIN_ARM_BUTTON) ? "button" : (s == ADMINWIN_ARM_SERIAL) ? "serial" : "none";
}

static void handle_event(adminwin_t *aw, evt_t e, uint32_t t)
{
    switch (e) {
    case EVT_SERIAL_ARM:
        if (adminwin_serial_arm(aw, t) != ADMINWIN_OK) {
            ESP_LOGW(TAG, "serial arm refused (window open or boot not finished)");
        }
        break;
    case EVT_STA_JOIN:
        adminwin_station(aw, true, t);
        break;
    case EVT_STA_LEAVE:
        adminwin_station(aw, false, t); /* max_connection is 1 */
        break;
    case EVT_AUTH_FAIL:
        if (adminwin_auth_fail(aw, t) == ADMINWIN_OK) {
            ESP_LOGW(TAG, "admin authentication failure");
        }
        break;
    case EVT_COMMIT:
        if (adminwin_commit(aw, t) != ADMINWIN_OK) {
            ESP_LOGE(TAG, "commit reported while the window is closed");
        }
        break;
    default:
        break;
    }
}

static void admin_task(void *arg)
{
    (void)arg;
    adminwin_t aw;
    const adminwin_cfg_t cfg =
        adminwin_default_cfg((uint32_t)CONFIG_XOVER_ADMIN_CONNECT_TIMEOUT_S * MS_PER_S);
    if (adminwin_init(&aw, &cfg) != ADMINWIN_OK) {
        ESP_LOGE(TAG, "bad admin window configuration; window disabled");
        vTaskDelete(NULL);
        return;
    }
    adminwin_boot_finished(&aw, now_ms());
    uint32_t gen = adminwin_generation(&aw);
    uint32_t led_since = now_ms();
    for (;;) {
        const uint32_t t = now_ms();
        const bool pressed = gpio_get_level((gpio_num_t)XOVER_PIN_ADMIN_BUTTON) == BUTTON_PRESSED_LEVEL;
        adminwin_button(&aw, pressed, t);
        evt_t e;
        while (xQueueReceive(s_queue, &e, 0) == pdTRUE) {
            handle_event(&aw, e, t);
        }
        adminwin_tick(&aw, t);

        /* Publish mute before starting the AP and clear it only after the AP is down. */
        if (adminwin_mute_required(&aw)) {
            atomic_store(&s_mute_required, true);
        }
        if (adminwin_generation(&aw) != gen) {
            gen = adminwin_generation(&aw);
            if (adminwin_is_open(&aw)) {
                ESP_LOGI(TAG, "admin window armed (%s)", src_str(adminwin_arm_source(&aw)));
                const esp_err_t rc = ap_start();
                if (rc != ESP_OK) {
                    ESP_LOGE(TAG, "admin AP start failed: %s", esp_err_to_name(rc));
                    adminwin_ap_failed(&aw, t);
                    gen = adminwin_generation(&aw);
                }
            }
            if (!adminwin_is_open(&aw)) {
                ap_stop();
                ESP_LOGI(TAG, "admin window closed (%s)", adminwin_reason_str(adminwin_last_reason(&aw)));
            }
        }
        atomic_store(&s_window_open, adminwin_is_open(&aw));
        if (!adminwin_mute_required(&aw)) {
            atomic_store(&s_mute_required, false);
        }

        const adminwin_led_t led = adminwin_led(&aw);
        if (led != s_last_led) {
            s_last_led = led;
            led_since = t;
        }
        const bool lit = adminwin_led_level(led, (uint32_t)(t - led_since));
        if (gpio_set_level((gpio_num_t)XOVER_PIN_ADMIN_LED, lit ? LED_ON_LEVEL : (1 - LED_ON_LEVEL)) != ESP_OK) {
            ESP_LOGE(TAG, "admin LED write failed");
        }
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
    }
}

esp_err_t adminwin_idf_start(void)
{
    if (s_queue != NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    /* NVS holds the protection record: never erase it here, fail closed instead. */
    esp_err_t rc = nvs_flash_init();
    if (rc != ESP_OK) {
        ESP_LOGE(TAG, "nvs_flash_init: %s; admin AP will not start", esp_err_to_name(rc));
    }
    const gpio_config_t btn = {
        .pin_bit_mask = 1ULL << XOVER_PIN_ADMIN_BUTTON,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    rc = gpio_config(&btn);
    if (rc != ESP_OK) {
        return rc;
    }
    rc = gpio_set_level((gpio_num_t)XOVER_PIN_ADMIN_LED, 1 - LED_ON_LEVEL);
    if (rc != ESP_OK) {
        return rc;
    }
    const gpio_config_t led = {
        .pin_bit_mask = 1ULL << XOVER_PIN_ADMIN_LED,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    rc = gpio_config(&led);
    if (rc != ESP_OK) {
        return rc;
    }
    s_queue = xQueueCreate(QUEUE_DEPTH, sizeof(evt_t));
    if (s_queue == NULL) {
        return ESP_ERR_NO_MEM;
    }
    if (xTaskCreatePinnedToCore(admin_task, "adminwin", TASK_STACK_BYTES, NULL, TASK_PRIORITY,
                                NULL, TASK_CORE) != pdPASS) {
        vQueueDelete(s_queue);
        s_queue = NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
