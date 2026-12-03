/*
 * BLE-PROV (ADR 0027, V2-02): provisioning boot mode. Core 0 only, runs instead of the normal path.
 * Never logs the proof of possession, the SSID or the password (X2). Behaviour on hardware is UNVERIFIED.
 */
#include "xoprov.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_srp.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "protocomm_ble.h"
#include "wifi_provisioning/manager.h"
#include "wifi_provisioning/scheme_ble.h"

#include "board_config.h"
#include "xosec_nvs.h"

#define TAG "xoprov"

#define PROV_KEY_FLAG       "prov_boot"   /* u8 in namespace xover_sec, one-shot */
#define PROV_KEY_SECRET     "prov_pop"    /* str, XOPROV_POP_LEN characters */
#define PROV_USERNAME       "wifiprov"    /* security 2 user name used by the ESP BLE Provisioning app */
#define PROV_POLL_MS        100U
#define PROV_REBOOT_MS      500U
#define PROV_DONE_GRACE_MS  3000U         /* lets the phone read the success status */
#define PROV_LED_ON_LEVEL   1             /* same wiring as the admin LED (docs/hw-pinmap.md) */
#define PROV_LED_HALF_MS    500U          /* 1 Hz blink while a phone is connected */
#define PROV_BLE_MAC_BYTES  6U
#define MS_PER_US           1000

typedef struct {
    atomic_bool connected;
    atomic_bool got_creds;
    atomic_bool success;
    atomic_bool failed;
    atomic_bool ended;
} prov_flags_t;

static prov_flags_t s_flags;
static uint8_t s_ssid[XOPROV_SSID_MAX + 1U];
static uint8_t s_pass[XOPROV_PASS_MAX + 1U];
static size_t s_ssid_len;
static size_t s_pass_len;

static void wipe(void *p, size_t n)
{
    volatile uint8_t *v = (volatile uint8_t *)p;
    while (n-- > 0U) {
        *v++ = 0U;
    }
}

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / MS_PER_US);
}

/* ---- boot flag and proof of possession (NVS namespace xover_sec) ---- */
bool xoprov_boot_take(void)
{
    nvs_handle_t h;
    esp_err_t rc = nvs_open(XOSEC_NVS_NS_SEC, NVS_READWRITE, &h);
    if (rc != ESP_OK) {
        return false;
    }
    uint8_t value = 0U;
    rc = nvs_get_u8(h, PROV_KEY_FLAG, &value);
    const bool have = (rc == ESP_OK);
    if (!have && (rc != ESP_ERR_NVS_NOT_FOUND)) {
        nvs_close(h);
        return false;
    }
    bool clear = false;
    const xoprov_boot_t mode = xoprov_boot_decide(have, value, &clear);
    bool cleared_ok = true;
    if (clear) {
        rc = nvs_erase_key(h, PROV_KEY_FLAG);
        if (rc == ESP_OK) {
            rc = nvs_commit(h);
        }
        cleared_ok = (rc == ESP_OK);
    }
    nvs_close(h);
    /* A flag that cannot be cleared must not be honoured: it would repeat on every boot. */
    return (mode == XOPROV_BOOT_PROVISION) && cleared_ok;
}

esp_err_t xoprov_request(void)
{
    nvs_handle_t h;
    esp_err_t rc = nvs_open(XOSEC_NVS_NS_SEC, NVS_READWRITE, &h);
    if (rc != ESP_OK) {
        return rc;
    }
    rc = nvs_set_u8(h, PROV_KEY_FLAG, (uint8_t)XOPROV_FLAG_SET);
    if (rc == ESP_OK) {
        rc = nvs_commit(h);
    }
    nvs_close(h);
    return rc;
}

esp_err_t xoprov_pop_get(char out[XOPROV_POP_CAP])
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    nvs_handle_t h;
    esp_err_t rc = nvs_open(XOSEC_NVS_NS_SEC, NVS_READWRITE, &h);
    if (rc != ESP_OK) {
        return rc;
    }
    char stored[XOPROV_POP_CAP];
    size_t n = sizeof stored;
    memset(stored, 0, sizeof stored);
    rc = nvs_get_str(h, PROV_KEY_SECRET, stored, &n);
    const char *have = (rc == ESP_OK) ? stored : NULL;
    uint8_t rnd[XOPROV_POP_LEN];
    esp_fill_random(rnd, sizeof rnd);
    bool generated = false;
    xoprov_pop_resolve(have, rnd, out, &generated);
    wipe(rnd, sizeof rnd);
    wipe(stored, sizeof stored);
    rc = ESP_OK;
    if (generated) {
        rc = nvs_set_str(h, PROV_KEY_SECRET, out);
        if (rc == ESP_OK) {
            rc = nvs_commit(h);
        }
        if (rc != ESP_OK) {
            wipe(out, XOPROV_POP_CAP);
        }
    }
    nvs_close(h);
    return rc;
}

/* ---- provisioning mode ---- */
static size_t bounded_len(const uint8_t *s, size_t max)
{
    const uint8_t *z = memchr(s, 0, max);
    return (z == NULL) ? max : (size_t)(z - s);
}

static void on_prov_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    switch (id) {
    case WIFI_PROV_CRED_RECV: {
        const wifi_sta_config_t *cfg = (const wifi_sta_config_t *)data;
        s_ssid_len = bounded_len(cfg->ssid, sizeof cfg->ssid);
        s_pass_len = bounded_len(cfg->password, sizeof cfg->password);
        memcpy(s_ssid, cfg->ssid, s_ssid_len);
        memcpy(s_pass, cfg->password, s_pass_len);
        if (xoprov_creds_valid(s_ssid, s_ssid_len, s_pass, s_pass_len)) {
            atomic_store(&s_flags.got_creds, true);
            ESP_LOGI(TAG, "credentials received, trying the network");
        } else {
            atomic_store(&s_flags.failed, true);
            ESP_LOGW(TAG, "credentials rejected: bad length");
        }
        break;
    }
    case WIFI_PROV_CRED_FAIL:
        atomic_store(&s_flags.failed, true);
        ESP_LOGW(TAG, "network join failed, old credentials unchanged");
        break;
    case WIFI_PROV_CRED_SUCCESS:
        atomic_store(&s_flags.success, true);
        break;
    case WIFI_PROV_END:
        atomic_store(&s_flags.ended, true);
        break;
    default:
        break;
    }
}

static void on_ble_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)data;
    if (id == PROTOCOMM_TRANSPORT_BLE_CONNECTED) {
        atomic_store(&s_flags.connected, true);
    } else if (id == PROTOCOMM_TRANSPORT_BLE_DISCONNECTED) {
        atomic_store(&s_flags.connected, false);
    }
}

static void led_set(bool on)
{
    (void)gpio_set_level((gpio_num_t)XOVER_PIN_ADMIN_LED, on ? PROV_LED_ON_LEVEL : (1 - PROV_LED_ON_LEVEL));
}

static void led_init(void)
{
    const gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << XOVER_PIN_ADMIN_LED,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    if (gpio_config(&cfg) == ESP_OK) {
        led_set(true);
    }
}

static void reboot_normal(const char *why)
{
    ESP_LOGI(TAG, "leaving provisioning mode (%s), rebooting into normal mode", why);
    vTaskDelay(pdMS_TO_TICKS(PROV_REBOOT_MS));
    esp_restart();
}

static esp_err_t radio_init(void)
{
    esp_err_t rc = esp_netif_init();
    if (rc == ESP_OK) {
        rc = esp_event_loop_create_default();
    }
    if (rc == ESP_OK) {
        (void)esp_netif_create_default_wifi_sta();
        const wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
        rc = esp_wifi_init(&init);
    }
    if (rc == ESP_OK) {
        rc = esp_wifi_set_storage(WIFI_STORAGE_RAM);   /* credentials live only in xosec NVS */
    }
    if (rc == ESP_OK) {
        rc = esp_event_handler_register(WIFI_PROV_EVENT, ESP_EVENT_ANY_ID, on_prov_event, NULL);
    }
    if (rc == ESP_OK) {
        rc = esp_event_handler_register(PROTOCOMM_TRANSPORT_BLE_EVENT, ESP_EVENT_ANY_ID, on_ble_event, NULL);
    }
    return rc;
}

/* SRP6a salt length in bytes; esp_srp_gen_salt_verifier takes it as an input (esp_srp.h, IDF 5.5.6). */
#define PROV_SALT_LEN 16

/* Security 2 salt and verifier from the PoP. They stay allocated until the reboot. */
static esp_err_t start_security2(const char *name, const char *secret)
{
    char *salt = NULL;
    char *verifier = NULL;
    int verifier_len = 0;
    esp_err_t rc = esp_srp_gen_salt_verifier(PROV_USERNAME, (uint16_t)strlen(PROV_USERNAME), secret,
                                             (uint16_t)strlen(secret), &salt, PROV_SALT_LEN, &verifier,
                                             &verifier_len);
    if (rc != ESP_OK) {
        return rc;
    }
    const wifi_prov_security2_params_t sec2 = {
        .salt = salt,
        .salt_len = (uint16_t)PROV_SALT_LEN,
        .verifier = verifier,
        .verifier_len = (uint16_t)verifier_len,
    };
    return wifi_prov_mgr_start_provisioning(WIFI_PROV_SECURITY_2, &sec2, name, NULL);
}

static esp_err_t prov_start(const char *name, const char *secret)
{
    const wifi_prov_mgr_config_t cfg = {
        .scheme = wifi_prov_scheme_ble,
        .scheme_event_handler = WIFI_PROV_EVENT_HANDLER_NONE,
    };
    esp_err_t rc = radio_init();
    if (rc == ESP_OK) {
        rc = wifi_prov_mgr_init(cfg);
    }
    if (rc == ESP_OK) {
        rc = start_security2(name, secret);
    }
    return rc;
}

void xoprov_run(void)
{
    char secret[XOPROV_POP_CAP];
    char name[XOPROV_NAME_CAP];
    uint8_t mac[PROV_BLE_MAC_BYTES];

    ESP_LOGI(TAG, "provisioning mode: outputs muted, no audio, no HTTP");
    led_init();
    esp_err_t rc = xoprov_pop_get(secret);
    if (rc == ESP_OK) {
        rc = esp_read_mac(mac, ESP_MAC_BT);
    }
    if (rc != ESP_OK) {
        ESP_LOGE(TAG, "provisioning setup failed: %s", esp_err_to_name(rc));
        reboot_normal("error");
    }
    xoprov_name(mac, name);
    rc = prov_start(name, secret);
    wipe(secret, sizeof secret);
    if (rc != ESP_OK) {
        ESP_LOGE(TAG, "provisioning start failed: %s", esp_err_to_name(rc));
        reboot_normal("error");
    }
    ESP_LOGI(TAG, "advertising as %s, timeout %u s", name, (unsigned)(XOPROV_TIMEOUT_MS / 1000U));

    const uint32_t start = now_ms();
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(PROV_POLL_MS));
        const uint32_t t = now_ms();
        if (atomic_load(&s_flags.connected)) {
            led_set(((t - start) / PROV_LED_HALF_MS) % 2U == 0U);
        } else {
            led_set(true);
        }
        if (atomic_load(&s_flags.success) && atomic_load(&s_flags.got_creds)) {
            rc = xosec_nvs_wifi_set((const char *)s_ssid, (const char *)s_pass);
            wipe(s_ssid, sizeof s_ssid);
            wipe(s_pass, sizeof s_pass);
            if (rc != ESP_OK) {
                ESP_LOGE(TAG, "storing credentials failed: %s", esp_err_to_name(rc));
                reboot_normal("error");
            }
            ESP_LOGI(TAG, "success: network credentials stored");
            const uint32_t done = now_ms();
            while (!atomic_load(&s_flags.ended) && !xoprov_timed_out(done, now_ms(), PROV_DONE_GRACE_MS)) {
                vTaskDelay(pdMS_TO_TICKS(PROV_POLL_MS));
            }
            reboot_normal("success");
        }
        if (atomic_load(&s_flags.failed)) {
            wipe(s_ssid, sizeof s_ssid);
            wipe(s_pass, sizeof s_pass);
            reboot_normal("error");
        }
        if (xoprov_timed_out(start, t, XOPROV_TIMEOUT_MS)) {
            ESP_LOGW(TAG, "timeout, old credentials unchanged");
            reboot_normal("timeout");
        }
    }
}
