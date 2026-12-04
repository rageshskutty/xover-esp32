/*
 * ESP-IDF glue for the admin window (ADR 0014 P3, ADR 0022). Core 0 only.
 *
 * One task owns the state machine. Other tasks (Wi-Fi event loop, HTTP
 * server, USB serial console) only post events to its queue. The admin AP is
 * open (no Wi-Fi password) and hidden; the physical button and the timeouts
 * are the gate, and every commit still needs the upload token (ADR 0022).
 * The HTTP server answers only requests that arrive on the AP interface from
 * an AP client. Behaviour on hardware is UNVERIFIED.
 */
#include "adminwin_idf.h"
#include "prov_gesture.h"

#include <stdatomic.h>
#include <stdint.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

#include "admin_window.h"
#include "board_config.h"
#include "xonet.h"

/*
 * Button level. GPIO0 is a strapping pin (ESP32-S3-WROOM-1 datasheet v1.8,
 * section 4, as recorded in docs/hw-pinmap.md); the dev board's BOOT key pulls
 * it low to select the download boot, so "pressed" is level 0 with the
 * internal pull-up enabled. Not in board_config.h yet: docs/questions.md Q19.
 * A wrong level still needs a physical key press to open the window.
 */
#define BUTTON_PRESSED_LEVEL 0
/* LED: GPIO21 -> 470 ohm -> LED -> GND (docs/hw-pinmap.md), lit at level 1. */
#define LED_ON_LEVEL 1

#define POLL_MS            10U
#define PROV_REBOOT_DELAY_MS 200U

/* Strong definition lives in xoprov (V2-02). Declared weak here because xoprov depends on xosec,
 * which depends on this component; the same pattern as xoapp_reload_token in xocons. */
esp_err_t xoprov_request(void);
__attribute__((weak)) esp_err_t xoprov_request(void) { return ESP_ERR_NOT_SUPPORTED; }
#define TASK_STACK_BYTES   4096U
#define TASK_PRIORITY      5U
#define TASK_CORE          0
#define QUEUE_DEPTH        8U
#define QUEUE_WAIT_MS      10U
#define MAC_BYTES          6U
#define AP_MAX_STATIONS    1U
#define MS_PER_S           1000U
#define ADMIN_HTTP_PORT       ADMINWIN_IDF_HTTP_PORT
#define ADMIN_HTTP_STACK_BYTES 10240U /* validate + build use 6668 B since V2-08d (board-measured) */
#define ADMIN_HTTP_CTRL_PORT  32769U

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
static bool s_events_ready;
static bool s_ap_running;
static httpd_handle_t s_httpd;
static const httpd_uri_t *s_routes;
static size_t s_route_count;
static atomic_bool s_sealed = false;      /* window committed or fail-closed: no more admin requests */
static atomic_int s_auth_pending;         /* auth failures posted but not yet applied by the task */
static adminwin_t s_snap;                 /* copy of the state machine for adminwin_idf_auth_allowed */
static portMUX_TYPE s_snap_lock = portMUX_INITIALIZER_UNLOCKED;
static adminwin_led_t s_last_led = ADMINWIN_LED_OFF;
static bool (*s_before_ap)(void);         /* user AP hand-over hooks, set before start */
static void (*s_after_ap)(void);
static void (*s_portal_request)(void);    /* setup network hooks (ADR 0034), set before start */
static bool (*s_portal_up)(void);

static uint32_t now_ms(void)
{
    return (uint32_t)((uint64_t)esp_timer_get_time() / 1000U);
}

static esp_err_t post(evt_t e)
{
    if (s_queue == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    return (xQueueSend(s_queue, &e, pdMS_TO_TICKS(QUEUE_WAIT_MS)) == pdTRUE) ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t adminwin_idf_serial_arm(void) { return post(EVT_SERIAL_ARM); }
bool adminwin_idf_mute_required(void) { return atomic_load(&s_mute_required); }
bool adminwin_idf_window_open(void) { return atomic_load(&s_window_open); }

/* Single use (S4): a commit or an authentication failure that could not be reported seals the
 * window at once, without waiting for the glue task (up to one poll, or the timeout if the post
 * fails). A sealed window accepts no further admin request until it closes and a new one opens. */
bool adminwin_idf_window_usable(void)
{
    return atomic_load(&s_window_open) && !atomic_load(&s_sealed);
}

esp_err_t adminwin_idf_report_commit(void)
{
    atomic_store(&s_sealed, true);
    return post(EVT_COMMIT);
}

esp_err_t adminwin_idf_report_auth_fail(void)
{
    (void)atomic_fetch_add(&s_auth_pending, 1);
    const esp_err_t rc = post(EVT_AUTH_FAIL);
    if (rc != ESP_OK) {
        (void)atomic_fetch_sub(&s_auth_pending, 1);
        atomic_store(&s_sealed, true); /* the failure cannot be counted: fail closed */
    }
    return rc;
}

/* Pure rate-limit rule on the last published copy of the state machine; failures still queued
 * for the glue task block further attempts, so a burst cannot slip through the publish lag. */
bool adminwin_idf_auth_allowed(void)
{
    if (!adminwin_idf_window_usable() || atomic_load(&s_auth_pending) != 0) {
        return false;
    }
    adminwin_t snap;
    portENTER_CRITICAL(&s_snap_lock);
    snap = s_snap;
    portEXIT_CRITICAL(&s_snap_lock);
    return adminwin_auth_allowed(&snap, now_ms());
}

esp_err_t adminwin_idf_set_routes(const httpd_uri_t *routes, size_t n)
{
    if (s_queue != NULL) {
        return ESP_ERR_INVALID_STATE; /* the glue task reads the routes: set them before start */
    }
    if (routes == NULL || n == 0U || n > ADMINWIN_IDF_MAX_ROUTES) {
        return ESP_ERR_INVALID_ARG;
    }
    s_routes = routes;
    s_route_count = n;
    return ESP_OK;
}

esp_err_t adminwin_idf_set_handover(bool (*before_ap)(void), void (*after_ap)(void))
{
    if (s_queue != NULL) {
        return ESP_ERR_INVALID_STATE; /* the glue task reads the hooks: set them before start */
    }
    s_before_ap = before_ap;
    s_after_ap = after_ap;
    return ESP_OK;
}

esp_err_t adminwin_idf_set_portal(void (*request)(void), bool (*up)(void))
{
    if (s_queue != NULL) {
        return ESP_ERR_INVALID_STATE; /* the glue task reads the hooks: set them before start */
    }
    s_portal_request = request;
    s_portal_up = up;
    return ESP_OK;
}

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

/* IPv4 address (host order) of a socket address; IPv4-mapped IPv6 accepted. */
static bool sockaddr_ipv4(const struct sockaddr_storage *ss, uint32_t *ip)
{
    if (ss->ss_family == AF_INET) {
        const struct sockaddr_in *in = (const struct sockaddr_in *)ss;
        *ip = lwip_ntohl(in->sin_addr.s_addr);
        return true;
    }
#if LWIP_IPV6
    if (ss->ss_family == AF_INET6) {
        const struct sockaddr_in6 *in6 = (const struct sockaddr_in6 *)ss;
        return adminwin_ipv4_from_mapped(in6->sin6_addr.s6_addr, ip);
    }
#endif
    return false;
}

/* True only for a request from a client of the admin AP, received on the AP
 * interface ("only devices in the same network", ADR 0022). */
bool adminwin_idf_request_from_ap(httpd_req_t *req)
{
    const uint32_t ap_ip = xonet_ap_ip();
    const uint32_t ap_mask = xonet_ap_mask();
    if (ap_ip == 0U) {
        return false;
    }
    const int fd = httpd_req_to_sockfd(req);
    struct sockaddr_storage peer;
    struct sockaddr_storage local;
    socklen_t peer_len = sizeof(peer);
    socklen_t local_len = sizeof(local);
    uint32_t peer_ip = 0U;
    uint32_t local_ip = 0U;
    if (fd < 0 || getpeername(fd, (struct sockaddr *)&peer, &peer_len) != 0 ||
        getsockname(fd, (struct sockaddr *)&local, &local_len) != 0 ||
        !sockaddr_ipv4(&peer, &peer_ip) || !sockaddr_ipv4(&local, &local_ip)) {
        return false;
    }
    return adminwin_request_on_admin_ap(local_ip, peer_ip, lwip_ntohl(ap_ip),
                                        lwip_ntohl(ap_mask));
}

static esp_err_t events_register(void)
{
    if (s_events_ready) {
        return ESP_OK;
    }
    const esp_err_t rc = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event, NULL);
    s_events_ready = (rc == ESP_OK);
    return rc;
}

/* SSID: Kconfig override, else "xover-admin-XXXX" from the soft-AP MAC.
 * Not a secret: it is logged so the admin can find the hidden network. */
static esp_err_t ap_ssid(wifi_config_t *cfg)
{
    const char *override = CONFIG_XOVER_ADMIN_AP_SSID;
    char derived[ADMINWIN_SSID_DEFAULT_BUF];
    const char *ssid = override;
    size_t len = strlen(override);
    if (len == 0U) {
        uint8_t mac[MAC_BYTES];
        const esp_err_t rc = esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
        if (rc != ESP_OK) {
            return rc;
        }
        len = adminwin_default_ssid(mac, derived, sizeof(derived));
        ssid = derived;
    }
    if (len == 0U || len > ADMINWIN_SSID_MAX) {
        return ESP_ERR_INVALID_SIZE;
    }
    memcpy(cfg->ap.ssid, ssid, len);
    cfg->ap.ssid_len = (uint8_t)len;
    ESP_LOGI(TAG, "admin AP (hidden, open): SSID \"%.*s\", channel %d", (int)len, ssid,
             CONFIG_XOVER_ADMIN_AP_CHANNEL);
    return ESP_OK;
}

static esp_err_t ap_start(void)
{
    wifi_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    esp_err_t rc = events_register();
    if (rc == ESP_OK && s_before_ap != NULL && !s_before_ap()) {
        ESP_LOGE(TAG, "user AP could not be stopped: the admin AP is not started");
        rc = ESP_ERR_INVALID_STATE;
    }
    if (rc == ESP_OK) {
        rc = ap_ssid(&cfg);
    }
    if (rc == ESP_OK) {
        s_ap_running = true; /* stop paths below tolerate partial starts */
        rc = xonet_ap_start((const char *)cfg.ap.ssid, (uint8_t)CONFIG_XOVER_ADMIN_AP_CHANNEL);
    }
    if (rc == ESP_OK) {
        httpd_config_t hc = HTTPD_DEFAULT_CONFIG();
        hc.core_id = TASK_CORE;
        hc.server_port = ADMIN_HTTP_PORT;
        hc.ctrl_port = ADMIN_HTTP_CTRL_PORT;
        hc.stack_size = ADMIN_HTTP_STACK_BYTES;
        hc.max_uri_handlers = (uint16_t)ADMINWIN_IDF_MAX_ROUTES;
        rc = (s_route_count == 0U) ? ESP_ERR_INVALID_STATE : httpd_start(&s_httpd, &hc);
        for (size_t i = 0U; rc == ESP_OK && i < s_route_count; i++) {
            rc = httpd_register_uri_handler(s_httpd, &s_routes[i]);
        }
    }
    if (rc == ESP_OK) {
        const uint32_t ip = lwip_ntohl(xonet_ap_ip());
        ESP_LOGI(TAG, "admin page http://%u.%u.%u.%u:%u/", (unsigned)((ip >> 24) & 0xFFU),
                 (unsigned)((ip >> 16) & 0xFFU), (unsigned)((ip >> 8) & 0xFFU), (unsigned)(ip & 0xFFU),
                 (unsigned)ADMIN_HTTP_PORT);
    }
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
        const esp_err_t rc = xonet_ap_stop();
        if (rc != ESP_OK) {
            ESP_LOGE(TAG, "xonet_ap_stop: %s", esp_err_to_name(rc));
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
    prov_gesture_t pg;
    prov_gesture_init(&pg);
    prov_gesture_led_t pg_last_led = PROV_GESTURE_LED_OFF;
    uint32_t pg_led_since = now_ms();
    uint32_t gen = adminwin_generation(&aw);
    uint32_t led_since = now_ms();
    for (;;) {
        const uint32_t t = now_ms();
        const bool pressed = gpio_get_level((gpio_num_t)XOVER_PIN_ADMIN_BUTTON) == BUTTON_PRESSED_LEVEL;
        prov_gesture_sample(&pg, pressed, adminwin_is_open(&aw), t);
        /* The gesture's second press is hidden from the admin hold detector (ADR 0027). */
        adminwin_button(&aw, pressed && !prov_gesture_consumed(&pg), t);
        if (prov_gesture_take_portal(&pg) && s_portal_request != NULL) {
            ESP_LOGI(TAG, "setup network gesture");
            s_portal_request();
        }
        if (prov_gesture_take_event(&pg)) {
            /* ADR 0027: set the one-shot flag and reboot into provisioning mode (outputs stay muted). */
            ESP_LOGI(TAG, "enter provisioning gesture");
            if (xoprov_request() == ESP_OK) {
                /* S7: publish mute first so xoapp (5 ms poll) ramps the outputs down before the reset. */
                atomic_store(&s_mute_required, true);
                vTaskDelay(pdMS_TO_TICKS(PROV_REBOOT_DELAY_MS));
                esp_restart();
            }
            ESP_LOGE(TAG, "provisioning flag not stored, staying in normal mode");
        }
        evt_t e;
        int fails_applied = 0;
        while (xQueueReceive(s_queue, &e, 0) == pdTRUE) {
            handle_event(&aw, e, t);
            if (e == EVT_AUTH_FAIL) {
                fails_applied++;
            }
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
                atomic_store(&s_sealed, false);
                ESP_LOGI(TAG, "internal heap free %u bytes, largest block %u bytes",
                         (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                         (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
                const esp_err_t rc = ap_start();
                if (rc != ESP_OK) {
                    ESP_LOGE(TAG, "admin AP start failed: %s", esp_err_to_name(rc));
                    adminwin_ap_failed(&aw, t);
                    gen = adminwin_generation(&aw);
                }
            }
            if (!adminwin_is_open(&aw)) {
                /* Refuse admin requests before stopping the AP, so a request in flight at timeout cannot commit. */
                atomic_store(&s_sealed, true);
                atomic_store(&s_window_open, false);
                ap_stop();
                if (s_after_ap != NULL) {
                    s_after_ap(); /* the user AP comes back, whatever the close reason */
                }
                ESP_LOGI(TAG, "admin window closed (%s)", adminwin_reason_str(adminwin_last_reason(&aw)));
            }
        }
        atomic_store(&s_window_open, adminwin_is_open(&aw));
        portENTER_CRITICAL(&s_snap_lock);
        s_snap = aw;
        portEXIT_CRITICAL(&s_snap_lock);
        (void)atomic_fetch_sub(&s_auth_pending, fails_applied);
        if (!adminwin_mute_required(&aw)) {
            atomic_store(&s_mute_required, false);
        }

        const adminwin_led_t led = adminwin_led(&aw);
        if (led != s_last_led) {
            s_last_led = led;
            led_since = t;
        }
        const prov_gesture_led_t pled = prov_gesture_led(&pg, t);
        if (pled != pg_last_led) {
            pg_last_led = pled;
            pg_led_since = t;
        }
        bool lit = false;
        if (led != ADMINWIN_LED_OFF) {
            lit = adminwin_led_level(led, (uint32_t)(t - led_since));
        } else if (pled != PROV_GESTURE_LED_OFF) {
            lit = prov_gesture_led_level(pled, (uint32_t)(t - pg_led_since));
        } else {
            lit = prov_gesture_status_level(s_portal_up != NULL && s_portal_up(), xonet_sta_connected(), t);
        }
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
    /* NVS holds the protection record and Wi-Fi calibration: never erase it
     * here; a failed init makes the AP start fail, which closes the window. */
    esp_err_t rc = nvs_flash_init();
    if (rc != ESP_OK) {
        ESP_LOGE(TAG, "nvs_flash_init: %s", esp_err_to_name(rc));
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
