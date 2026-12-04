/*
 * Wi-Fi ownership for the firmware (ADR 0023 D8, D10). Core 0 only.
 * Behaviour on hardware is UNVERIFIED.
 */
#include "xonet.h"

#include <stdatomic.h>
#include <stdint.h>
#include <string.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "nvs_flash.h"

#include "xosec_nvs.h"

#define RECONNECT_US    5000000LL   /* first retry after a failed join */
#define RECONNECT_MAX_S 120U        /* retries double up to this; a join or reload resets them */
#define US_PER_S        1000000LL
#define SSID_BUF        33U
#define PASS_BUF        65U
#define AP_MAX_STATIONS 1U
#define WPA2_PASS_MIN   8U
#define WPA2_PASS_MAX   63U

static const char *TAG = "xonet";

static bool s_inited;
static bool s_have_sta;
static bool s_started;
static bool s_ap_on;
static esp_netif_t *s_sta_netif;
static esp_netif_t *s_ap_netif;
static esp_timer_handle_t s_reconnect;
static atomic_bool s_connected = false;
static atomic_uint s_last_reason;   /* last disconnect reason; 0 = none since the last join or reload */
static atomic_uint s_ap_clients;    /* stations on the soft-AP: while > 0 the station does not scan */
static atomic_uint s_retry_s;       /* next retry delay in seconds */
static atomic_bool s_setup = false; /* the setup network is up: the station neither joins nor retries (ADR 0034) */

static void retry_reset(void)
{
    atomic_store(&s_retry_s, (unsigned)(RECONNECT_US / US_PER_S));
}

static void retry_arm(int64_t us)
{
    (void)esp_timer_stop(s_reconnect); /* ESP_ERR_INVALID_STATE when idle is fine */
    if (esp_timer_start_once(s_reconnect, (uint64_t)us) != ESP_OK) {
        ESP_LOGE(TAG, "reconnect timer failed");
    }
}

/* A failed join scans every channel and takes the radio off the soft-AP channel for about 2 s, which
 * breaks the handshake of a phone joining the user AP. So retries back off (5 s doubling to 120 s), and
 * while a client is on the soft-AP they wait. xonet_sta_reload still joins at once. */
static void reconnect_cb(void *arg)
{
    (void)arg;
    if (atomic_load(&s_ap_clients) > 0U || atomic_load(&s_setup)) {
        retry_arm(RECONNECT_US);
        return;
    }
    (void)esp_wifi_connect();
}

static void net_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        if (s_have_sta && !atomic_load(&s_setup)) {
            (void)esp_wifi_connect();
        } else if (s_have_sta) {
            retry_arm(RECONNECT_US); /* joins once the setup network has closed */
        }
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        atomic_store(&s_connected, false);
        const wifi_event_sta_disconnected_t *ev = (const wifi_event_sta_disconnected_t *)data;
        /* Log only when the reason changes, so a retry every 5 s does not flood the console. */
        if (ev != NULL && ev->reason != atomic_load(&s_last_reason)) {
            atomic_store(&s_last_reason, ev->reason);
            ESP_LOGW(TAG, "STA disconnected: reason %u, rssi %d (retries back off up to %u s)",
                     (unsigned)ev->reason, (int)ev->rssi, (unsigned)RECONNECT_MAX_S);
        }
        if (s_have_sta && s_reconnect != NULL) {
            const unsigned delay_s = atomic_load(&s_retry_s);
            retry_arm((int64_t)delay_s * US_PER_S);
            atomic_store(&s_retry_s, (delay_s * 2U > RECONNECT_MAX_S) ? RECONNECT_MAX_S : delay_s * 2U);
        }
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STACONNECTED) {
        atomic_fetch_add(&s_ap_clients, 1U);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STADISCONNECTED) {
        if (atomic_load(&s_ap_clients) > 0U) {
            atomic_fetch_sub(&s_ap_clients, 1U);
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        atomic_store(&s_connected, true);
        atomic_store(&s_last_reason, 0U);
        retry_reset();
        ESP_LOGI(TAG, "STA connected");
    }
}

static esp_err_t sta_config_from_nvs(void)
{
    char ssid[SSID_BUF];
    char pass[PASS_BUF];
    bool have = false;
    esp_err_t rc = xosec_nvs_wifi_load(ssid, pass, &have);
    if (rc != ESP_OK) {
        return rc;
    }
    s_have_sta = have;
    if (!have) {
        ESP_LOGW(TAG, "no Wi-Fi credentials stored: station disabled");
        return ESP_OK;
    }
    wifi_config_t cfg;
    (void)memset(&cfg, 0, sizeof(cfg));
    (void)memcpy(cfg.sta.ssid, ssid, strnlen(ssid, sizeof(cfg.sta.ssid)));
    (void)memcpy(cfg.sta.password, pass, strnlen(pass, sizeof(cfg.sta.password)));
    rc = esp_wifi_set_config(WIFI_IF_STA, &cfg);
    (void)memset(pass, 0, sizeof(pass));
    (void)memset(&cfg, 0, sizeof(cfg));
    return rc;
}

esp_err_t xonet_start(void)
{
    if (s_inited) {
        return ESP_OK;
    }
    esp_err_t rc = nvs_flash_init();
    if (rc == ESP_OK) {
        rc = esp_netif_init();
    }
    if (rc == ESP_OK) {
        rc = esp_event_loop_create_default();
        if (rc == ESP_ERR_INVALID_STATE) {
            rc = ESP_OK;
        }
    }
    if (rc != ESP_OK) {
        return rc;
    }
    s_sta_netif = esp_netif_create_default_wifi_sta();
    s_ap_netif = esp_netif_create_default_wifi_ap();
    if (s_sta_netif == NULL || s_ap_netif == NULL) {
        return ESP_FAIL;
    }
    const esp_timer_create_args_t targs = {.callback = reconnect_cb, .name = "xonet_rc"};
    rc = esp_timer_create(&targs, &s_reconnect);
    retry_reset();
    const wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    if (rc == ESP_OK) {
        rc = esp_wifi_init(&init);
    }
    if (rc == ESP_OK) {
        rc = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    }
    if (rc == ESP_OK) {
        rc = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, net_event, NULL);
    }
    if (rc == ESP_OK) {
        rc = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, net_event, NULL);
    }
    if (rc == ESP_OK) {
        rc = esp_wifi_set_mode(WIFI_MODE_STA);
    }
    if (rc == ESP_OK) {
        rc = sta_config_from_nvs();
    }
    if (rc == ESP_OK && s_have_sta) {
        rc = esp_wifi_start();
        s_started = (rc == ESP_OK);
    }
    s_inited = (rc == ESP_OK);
    return rc;
}

/* Shared by the admin AP, the user AP and the setup network: mode, config, start. Takes the finished AP
 * config. setup: APSTA even without credentials (the scan needs the station), station joins held. */
static esp_err_t ap_apply(wifi_config_t *cfg, bool setup)
{
    esp_err_t rc = xonet_start();
    if (rc != ESP_OK) {
        return rc;
    }
    s_ap_on = true; /* xonet_ap_stop tolerates a partial start */
    atomic_store(&s_setup, setup);
    rc = esp_wifi_set_mode((s_have_sta || setup) ? WIFI_MODE_APSTA : WIFI_MODE_AP);
    if (rc == ESP_OK) {
        rc = esp_wifi_set_config(WIFI_IF_AP, cfg);
    }
    if (rc == ESP_OK && !s_started) {
        rc = esp_wifi_start();
        s_started = (rc == ESP_OK);
    }
    return rc;
}

static bool ap_fill_ssid(wifi_config_t *cfg, const char *ssid)
{
    const size_t len = (ssid != NULL) ? strlen(ssid) : 0U;
    if (len == 0U || len > sizeof(cfg->ap.ssid)) {
        return false;
    }
    (void)memcpy(cfg->ap.ssid, ssid, len);
    cfg->ap.ssid_len = (uint8_t)len;
    return true;
}

esp_err_t xonet_ap_start(const char *ssid, uint8_t channel)
{
    if (ssid == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    wifi_config_t cfg;
    (void)memset(&cfg, 0, sizeof(cfg));
    if (!ap_fill_ssid(&cfg, ssid)) {
        return ESP_ERR_INVALID_SIZE;
    }
    cfg.ap.channel = channel;
    cfg.ap.authmode = WIFI_AUTH_OPEN; /* maintainer decision 2026-12-03, ADR 0022 */
    cfg.ap.ssid_hidden = 1U;
    cfg.ap.max_connection = (uint8_t)AP_MAX_STATIONS;
    return ap_apply(&cfg, false);
}

esp_err_t xonet_ap_start_wpa2(const char *ssid, const char *pass, uint8_t channel, uint8_t max_stations)
{
    if (ssid == NULL || pass == NULL || max_stations == 0U) {
        return ESP_ERR_INVALID_ARG;
    }
    const size_t plen = strlen(pass);
    if (plen < WPA2_PASS_MIN || plen > WPA2_PASS_MAX) {
        return ESP_ERR_INVALID_ARG;
    }
    wifi_config_t cfg;
    (void)memset(&cfg, 0, sizeof(cfg));
    if (!ap_fill_ssid(&cfg, ssid)) {
        return ESP_ERR_INVALID_SIZE;
    }
    (void)memcpy(cfg.ap.password, pass, plen);   /* never logged (X2) */
    cfg.ap.channel = channel;
    cfg.ap.authmode = WIFI_AUTH_WPA2_PSK;
    cfg.ap.ssid_hidden = 0U;
    cfg.ap.max_connection = max_stations;
    const esp_err_t rc = ap_apply(&cfg, false);
    (void)memset(&cfg, 0, sizeof(cfg));
    return rc;
}

esp_err_t xonet_ap_start_setup(const char *ssid, uint8_t channel, uint8_t max_stations)
{
    if (ssid == NULL || max_stations == 0U) {
        return ESP_ERR_INVALID_ARG;
    }
    wifi_config_t cfg;
    (void)memset(&cfg, 0, sizeof(cfg));
    if (!ap_fill_ssid(&cfg, ssid)) {
        return ESP_ERR_INVALID_SIZE;
    }
    cfg.ap.channel = channel;
    cfg.ap.authmode = WIFI_AUTH_OPEN; /* ADR 0034: open, visible, short-lived */
    cfg.ap.ssid_hidden = 0U;
    cfg.ap.max_connection = max_stations;
    return ap_apply(&cfg, true);
}

esp_err_t xonet_ap_stop(void)
{
    if (!s_inited || !s_ap_on) {
        return ESP_OK;
    }
    s_ap_on = false;
    atomic_store(&s_ap_clients, 0U);
    atomic_store(&s_setup, false);
    if (s_have_sta) {
        return esp_wifi_set_mode(WIFI_MODE_STA);
    }
    s_started = false;
    const esp_err_t rc = esp_wifi_stop();
    return (rc == ESP_ERR_WIFI_NOT_STARTED) ? ESP_OK : rc;
}

static uint32_t netif_addr(esp_netif_t *netif, bool mask)
{
    esp_netif_ip_info_t info;
    if (netif == NULL || esp_netif_get_ip_info(netif, &info) != ESP_OK) {
        return 0U;
    }
    return mask ? info.netmask.addr : info.ip.addr;
}

uint32_t xonet_sta_ip(void) { return netif_addr(s_sta_netif, false); }
uint32_t xonet_ap_ip(void) { return netif_addr(s_ap_netif, false); }
uint32_t xonet_ap_mask(void) { return netif_addr(s_ap_netif, true); }
bool xonet_sta_connected(void) { return atomic_load(&s_connected); }
bool xonet_sta_configured(void) { return s_inited && s_have_sta; }
uint32_t xonet_sta_last_reason(void) { return atomic_load(&s_last_reason); }

esp_err_t xonet_sta_reload(void)
{
    if (!s_inited) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t rc = esp_wifi_set_mode(s_ap_on ? WIFI_MODE_APSTA : WIFI_MODE_STA);
    if (rc == ESP_OK) {
        rc = sta_config_from_nvs();
    }
    if (rc != ESP_OK || !s_have_sta) {
        return rc;
    }
    atomic_store(&s_last_reason, 0U);
    retry_reset();
    if (!s_started) {
        rc = esp_wifi_start(); /* STA_START then connects */
        s_started = (rc == ESP_OK);
        return rc;
    }
    if (atomic_load(&s_connected)) {
        return esp_wifi_disconnect(); /* the disconnect event arms the reconnect timer */
    }
    (void)esp_wifi_connect(); /* already connecting after a mode change is fine: the event log shows the outcome */
    return ESP_OK;
}
