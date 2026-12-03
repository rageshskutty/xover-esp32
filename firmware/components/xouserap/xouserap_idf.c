/*
 * User access point glue (ADR 0028 decision 4, V2-06). Core 0 only. The pure rules (hand-over with the
 * admin window, passphrase, SSID) are in userap_plan.c. Behaviour on hardware is UNVERIFIED.
 */
#include "xouserap.h"

#include <stdio.h>
#include <string.h>

#include <stdatomic.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"
#include "sdkconfig.h"

#include "adminwin_idf.h"
#include "userap_plan.h"
#include "xonet.h"
#include "xosec_nvs.h"

#define TAG "xouserap"

#define KEY_PASS         "uap_pass"
#define KEY_ON           "uap_on"
#define PASS_CAP         (USERAP_PASS_MAX + 1U)
#define MAC_BYTES        6U
#define USER_MAX_STATIONS 4U
#define LOCK_WAIT_MS     2000U

static userap_hand_t s_hand;
static char s_pass[PASS_CAP];
static char s_ssid[USERAP_SSID_BUF];
static SemaphoreHandle_t s_mx;
static StaticSemaphore_t s_mx_storage;
static bool s_started;
static atomic_bool s_up;   /* read by the port 80 handler (xoweb) */

bool xouserap_is_up(void)
{
    return atomic_load(&s_up);
}

static esp_err_t nvs_load(bool *have_pass, bool *enabled)
{
    nvs_handle_t h;
    *have_pass = false;
    *enabled = true;
    esp_err_t rc = nvs_open(XOSEC_NVS_NS_SEC, NVS_READONLY, &h);
    if (rc == ESP_ERR_NVS_NOT_FOUND) {
        return ESP_OK;
    }
    if (rc != ESP_OK) {
        return rc;
    }
    size_t n = sizeof s_pass;
    if (nvs_get_str(h, KEY_PASS, s_pass, &n) == ESP_OK && userap_pass_valid(s_pass)) {
        *have_pass = true;
    }
    uint8_t on = 1U;
    if (nvs_get_u8(h, KEY_ON, &on) == ESP_OK) {
        *enabled = (on != 0U);
    }
    nvs_close(h);
    return ESP_OK;
}

static esp_err_t nvs_store_pass(const char *pass)
{
    nvs_handle_t h;
    esp_err_t rc = nvs_open(XOSEC_NVS_NS_SEC, NVS_READWRITE, &h);
    if (rc != ESP_OK) {
        return rc;
    }
    rc = nvs_set_str(h, KEY_PASS, pass);
    if (rc == ESP_OK) {
        rc = nvs_commit(h);
    }
    nvs_close(h);
    return rc;
}

static esp_err_t nvs_store_enabled(bool on)
{
    nvs_handle_t h;
    esp_err_t rc = nvs_open(XOSEC_NVS_NS_SEC, NVS_READWRITE, &h);
    if (rc != ESP_OK) {
        return rc;
    }
    rc = nvs_set_u8(h, KEY_ON, on ? 1U : 0U);
    if (rc == ESP_OK) {
        rc = nvs_commit(h);
    }
    nvs_close(h);
    return rc;
}

static void log_heap(const char *what)
{
    ESP_LOGI(TAG, "%s: internal heap free %u bytes, largest block %u bytes", what,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
}

static void user_stop(void)
{
    atomic_store(&s_up, false);   /* port 80 stops serving AP clients before the AP goes away */
    const esp_err_t rc = xonet_ap_stop();
    if (rc != ESP_OK) {
        ESP_LOGE(TAG, "xonet_ap_stop: %s", esp_err_to_name(rc));
    }
}

static bool user_start(void)
{
    const esp_err_t rc =
        xonet_ap_start_wpa2(s_ssid, s_pass, (uint8_t)CONFIG_XOVER_ADMIN_AP_CHANNEL, USER_MAX_STATIONS);
    if (rc != ESP_OK) {
        ESP_LOGE(TAG, "user AP start failed: %s", esp_err_to_name(rc));
        user_stop();
        return false;
    }
    atomic_store(&s_up, true);
    ESP_LOGI(TAG, "user AP up: SSID \"%s\" (WPA2), page on port 80", s_ssid);
    log_heap("user AP up");
    return true;
}

/* Runs the plan to rest. Caller holds s_mx. */
static void run_plan(void)
{
    for (unsigned guard = 0U; guard < 4U; guard++) {
        const userap_act_t a = userap_hand_next(&s_hand);
        if (a == USERAP_ACT_NONE) {
            return;
        }
        if (a == USERAP_ACT_STOP_USER) {
            user_stop();
            userap_hand_done(&s_hand, a, true);
        } else {
            userap_hand_done(&s_hand, a, user_start());
        }
    }
}

static bool lock(void)
{
    return s_mx != NULL && xSemaphoreTake(s_mx, pdMS_TO_TICKS(LOCK_WAIT_MS)) == pdTRUE;
}

static void event(userap_ev_t ev)
{
    if (lock()) {
        userap_hand_event(&s_hand, ev);
        run_plan();
        (void)xSemaphoreGive(s_mx);
    }
}

/* Hooks of adminwin: stop the user AP before the admin AP starts; bring it back after it stopped. */
static bool before_admin_ap(void)
{
    bool ok = false;
    if (lock()) {
        userap_hand_event(&s_hand, USERAP_EV_WINDOW_OPEN);
        run_plan();
        ok = userap_hand_admin_ap_allowed(&s_hand);
        (void)xSemaphoreGive(s_mx);
    }
    return ok;
}

static void after_admin_ap(void)
{
    event(USERAP_EV_WINDOW_CLOSED);
}

esp_err_t xouserap_start(void)
{
    if (s_started) {
        return ESP_ERR_INVALID_STATE;
    }
    s_mx = xSemaphoreCreateMutexStatic(&s_mx_storage);
    uint8_t mac[MAC_BYTES];
    bool have = false;
    bool enabled = true;
    esp_err_t rc = (s_mx != NULL) ? ESP_OK : ESP_ERR_NO_MEM;
    if (rc == ESP_OK) {
        rc = esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    }
    if (rc == ESP_OK) {
        rc = (userap_ssid(mac, s_ssid, sizeof s_ssid) != 0U) ? ESP_OK : ESP_FAIL;
    }
    if (rc == ESP_OK) {
        rc = nvs_load(&have, &enabled);
    }
    if (rc == ESP_OK && !have) {
        uint8_t rnd[USERAP_PASS_GEN_LEN];
        esp_fill_random(rnd, sizeof rnd);
        userap_pass_generate(rnd, s_pass);
        (void)memset(rnd, 0, sizeof rnd);
        rc = nvs_store_pass(s_pass);
        ESP_LOGI(TAG, "user AP passphrase generated; show it with `userap show`");
    }
    if (rc == ESP_OK) {
        rc = adminwin_idf_set_handover(before_admin_ap, after_admin_ap);
    }
    if (rc != ESP_OK) {
        return rc;
    }
    s_started = true;
    userap_hand_init(&s_hand, enabled);
    event(USERAP_EV_WINDOW_CLOSED);   /* no window at boot: starts the AP if enabled */
    return ESP_OK;
}

esp_err_t xouserap_set_pass(const char *pass)
{
    if (!s_started || !userap_pass_valid(pass)) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t rc = nvs_store_pass(pass);
    if (rc != ESP_OK || !lock()) {
        return (rc != ESP_OK) ? rc : ESP_ERR_TIMEOUT;
    }
    (void)strcpy(s_pass, pass);   /* validated: at most 63 characters */
    if (s_hand.user_up) {          /* running: restart with the new passphrase */
        userap_hand_event(&s_hand, USERAP_EV_DISABLE);
        run_plan();
        userap_hand_event(&s_hand, USERAP_EV_ENABLE);
        run_plan();
    }
    (void)xSemaphoreGive(s_mx);
    return ESP_OK;
}

esp_err_t xouserap_set_enabled(bool on)
{
    if (!s_started) {
        return ESP_ERR_INVALID_STATE;
    }
    const esp_err_t rc = nvs_store_enabled(on);
    event(on ? USERAP_EV_ENABLE : USERAP_EV_DISABLE);
    return rc;
}

void xouserap_show(char *out, size_t cap)
{
    if (out == NULL || cap == 0U) {
        return;
    }
    out[0] = '\0';
    if (s_started && lock()) {
        (void)snprintf(out, cap, "ssid %s pass %s %s%s", s_ssid, s_pass, s_hand.enabled ? "on" : "off",
                       s_hand.user_up ? " (up)" : "");
        (void)xSemaphoreGive(s_mx);
    }
}
