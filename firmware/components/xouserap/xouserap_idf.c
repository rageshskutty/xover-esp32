/*
 * User access point glue (ADR 0028 decision 4, V2-06). Core 0 only. The pure rules (hand-over with the
 * admin window, passphrase, SSID) are in userap_plan.c. Behaviour on hardware is UNVERIFIED.
 * The setup network `xover-connect` (ADR 0034, V2-13) shares the soft-AP: its task runs the triggers of
 * portal_plan.c, answers DNS on UDP 53 for setup clients, scans once when it opens and joins the stored
 * network after a save.
 */
#include "xouserap.h"

#include <stdio.h>
#include <string.h>

#include <stdatomic.h>

#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "nvs.h"
#include "sdkconfig.h"

#include "adminwin_idf.h"
#include "portal_plan.h"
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
#define SETUP_STACK      3072U    /* fits the freed main-task block; high-water mark logged on exit */
#define SETUP_PRIO       3U       /* below the httpd task (5), above idle */
#define SETUP_CORE       0
#define SETUP_TICK_MS    200U     /* trigger tick and DNS receive timeout */
#define DNS_PORT         53U
#define SCAN_RECORDS     24U
#define SCAN_TRIES       3U
#define US_PER_MS        1000LL
#define MS_PER_TICK_US   1000U

static userap_hand_t s_hand;
static char s_pass[PASS_CAP];
static char s_ssid[USERAP_SSID_BUF];
static SemaphoreHandle_t s_mx;
static StaticSemaphore_t s_mx_storage;
static bool s_started;
static atomic_bool s_up;   /* read by the port 80 handler (xoweb) */
static atomic_bool s_portal_up;     /* the setup network is up (port 80 and DNS serve its clients) */
static atomic_bool s_portal_req;    /* button or console asked for it */
static atomic_bool s_task_alive;    /* the setup task runs and owns s_trig; else the watch timer owns it */
static portal_trig_t s_trig;
static esp_timer_handle_t s_watch;
static atomic_bool s_portal_saved;  /* the page stored a network */
static unsigned s_scan_tries;       /* scans left for the current setup network (setup task only) */
static EXT_RAM_BSS_ATTR portal_ap_t s_scan[PORTAL_SCAN_MAX];
static size_t s_scan_n;             /* s_scan and s_scan_n are guarded by s_mx */
static EXT_RAM_BSS_ATTR wifi_ap_record_t s_records[SCAN_RECORDS];  /* setup task only */
static EXT_RAM_BSS_ATTR portal_ap_t s_found[SCAN_RECORDS];         /* setup task only */

bool xouserap_is_up(void)
{
    return atomic_load(&s_up);
}

static esp_err_t nvs_load(bool *have_pass, bool *enabled)
{
    nvs_handle_t h;
    *have_pass = false;
    *enabled = USERAP_ENABLED_DEFAULT;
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
    uint8_t on = 0U;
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

static void portal_stop(void)
{
    atomic_store(&s_portal_up, false); /* port 80 and DNS stop serving setup clients first */
    const esp_err_t rc = xonet_ap_stop();
    if (rc != ESP_OK) {
        ESP_LOGE(TAG, "xonet_ap_stop: %s", esp_err_to_name(rc));
    }
    ESP_LOGI(TAG, "setup network closed");
}

static bool portal_start(void)
{
    const esp_err_t rc =
        xonet_ap_start_setup(PORTAL_SSID, (uint8_t)CONFIG_XOVER_ADMIN_AP_CHANNEL, (uint8_t)PORTAL_MAX_STATIONS);
    if (rc != ESP_OK) {
        ESP_LOGE(TAG, "setup network start failed: %s", esp_err_to_name(rc));
        portal_stop();
        return false;
    }
    s_scan_tries = SCAN_TRIES;
    atomic_store(&s_portal_up, true);
    ESP_LOGI(TAG, "setup network up: SSID \"%s\" (open, 1 client, 5 min), page on port 80", PORTAL_SSID);
    log_heap("setup network up");
    return true;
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
        } else if (a == USERAP_ACT_STOP_PORTAL) {
            portal_stop();
            userap_hand_done(&s_hand, a, true);
        } else if (a == USERAP_ACT_START_PORTAL) {
            userap_hand_done(&s_hand, a, portal_start());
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

/* ---- setup network task ---- */

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / US_PER_MS);
}

/* One blocking scan (about 2 s) right after the setup network opened; the list is kept for the page. */
static void portal_scan(void)
{
    s_scan_tries--;
    wifi_scan_config_t cfg;
    (void)memset(&cfg, 0, sizeof cfg);
    esp_err_t rc = esp_wifi_scan_start(&cfg, true);
    uint16_t n = (uint16_t)SCAN_RECORDS;
    if (rc == ESP_OK) {
        rc = esp_wifi_scan_get_ap_records(&n, s_records);
    }
    if (rc != ESP_OK) {
        ESP_LOGW(TAG, "setup scan: %s (%u tries left)", esp_err_to_name(rc), s_scan_tries);
        return;
    }
    s_scan_tries = 0U;
    for (size_t i = 0U; i < n; i++) {
        (void)memset(&s_found[i], 0, sizeof s_found[i]);
        (void)memcpy(s_found[i].ssid, s_records[i].ssid, PORTAL_SSID_MAX); /* ssid[32] stays NUL */
        s_found[i].rssi = s_records[i].rssi;
        s_found[i].open = (s_records[i].authmode == WIFI_AUTH_OPEN);
    }
    if (lock()) {
        s_scan_n = portal_scan_merge(s_found, n, s_scan, PORTAL_SCAN_MAX);
        ESP_LOGI(TAG, "setup scan: %u networks", (unsigned)s_scan_n);
        (void)xSemaphoreGive(s_mx);
    }
}

/* Answers one DNS query from a setup client with the setup address. */
static void dns_serve(int sock)
{
    static EXT_RAM_BSS_ATTR uint8_t q[PORTAL_DNS_MAX];
    static EXT_RAM_BSS_ATTR uint8_t a[PORTAL_DNS_MAX];
    struct sockaddr_in from;
    socklen_t flen = sizeof from;
    const int n = recvfrom(sock, q, sizeof q, 0, (struct sockaddr *)&from, &flen);
    const uint32_t ip = xonet_ap_ip();
    const uint32_t mask = xonet_ap_mask();
    if (n <= 0 || !atomic_load(&s_portal_up) || ip == 0U || (from.sin_addr.s_addr & mask) != (ip & mask)) {
        return;
    }
    uint8_t ipb[4];
    (void)memcpy(ipb, &ip, sizeof ipb); /* lwIP keeps the address in network order */
    const size_t len = portal_dns_answer(q, (size_t)n, ipb, a, sizeof a);
    if (len > 0U) {
        (void)sendto(sock, a, len, 0, (const struct sockaddr *)&from, flen);
    }
}

static int dns_open(void)
{
    const int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        return -1;
    }
    struct sockaddr_in addr;
    (void)memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)DNS_PORT);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    const struct timeval tv = {.tv_sec = 0, .tv_usec = (long)SETUP_TICK_MS * (long)MS_PER_TICK_US};
    if (bind(sock, (const struct sockaddr *)&addr, sizeof addr) != 0 ||
        setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv) != 0) {
        (void)close(sock);
        return -1;
    }
    return sock;
}

static void portal_tick(portal_trig_t *t)
{
    if (atomic_exchange(&s_portal_req, false)) {
        portal_trig_request(t);
    }
    const uint32_t now = now_ms();
    if (atomic_exchange(&s_portal_saved, false)) {
        portal_trig_saved(t, now);
    }
    const portal_act_t act =
        portal_trig_tick(t, xonet_sta_configured(), xonet_sta_connected(), adminwin_idf_window_open(), now);
    if (act == PORTAL_ACT_OPEN) {
        event(USERAP_EV_PORTAL_OPEN);
        if (!atomic_load(&s_portal_up)) {
            portal_trig_failed(t);
        }
    } else if (act == PORTAL_ACT_CLOSE) {
        event(USERAP_EV_PORTAL_CLOSE);
    }
    if (portal_trig_take_join(t)) {
        const esp_err_t rc = xonet_sta_reload();
        ESP_LOGI(TAG, "setup: joining the stored network (%s)", esp_err_to_name(rc));
    }
    if (atomic_load(&s_portal_up) && s_scan_tries > 0U) {
        portal_scan();
    }
}

/* Lives only while the setup network is wanted, so its stack costs no internal RAM at other times
 * (board finding 2026-12-04: a resident task left the admin window task without memory). Opens the
 * network, serves DNS and ticks the triggers until the network is closed and the join is done. */
static void setup_task(void *arg)
{
    (void)arg;
    event(USERAP_EV_PORTAL_OPEN);
    if (!atomic_load(&s_portal_up)) {
        portal_trig_failed(&s_trig);
    }
    int sock = -1;
    bool dns_logged = false;
    while (atomic_load(&s_portal_up) || s_trig.open) {
        if (atomic_load(&s_portal_up) && sock < 0) {
            sock = dns_open();
            if (sock < 0 && !dns_logged) {
                ESP_LOGE(TAG, "setup DNS socket failed");
                dns_logged = true;
            }
        }
        if (sock >= 0) {
            dns_serve(sock); /* waits up to SETUP_TICK_MS */
        } else {
            vTaskDelay(pdMS_TO_TICKS(SETUP_TICK_MS));
        }
        portal_tick(&s_trig);
    }
    if (sock >= 0) {
        (void)close(sock);
    }
    ESP_LOGI(TAG, "setup task done: %u stack bytes never used", (unsigned)uxTaskGetStackHighWaterMark(NULL));
    atomic_store(&s_task_alive, false); /* s_trig goes back to the watch timer */
    vTaskDelete(NULL);
}

/* esp_timer callback, every SETUP_TICK_MS while no setup task runs: only the pure trigger tick. Opening
 * needs the soft-AP calls and a bigger stack, so an open starts the setup task, which does it. */
static void watch_cb(void *arg)
{
    (void)arg;
    if (atomic_load(&s_task_alive)) {
        return;
    }
    if (atomic_exchange(&s_portal_req, false)) {
        portal_trig_request(&s_trig);
    }
    (void)atomic_exchange(&s_portal_saved, false); /* no page is served while the network is down */
    const portal_act_t act = portal_trig_tick(&s_trig, xonet_sta_configured(), xonet_sta_connected(),
                                              adminwin_idf_window_open(), now_ms());
    /* PORTAL_ACT_CLOSE here only follows an admin window that already stopped the network: nothing to do */
    if (act != PORTAL_ACT_OPEN) {
        return;
    }
    atomic_store(&s_task_alive, true);
    if (xTaskCreatePinnedToCore(setup_task, "xo_setup", SETUP_STACK, NULL, SETUP_PRIO, NULL, SETUP_CORE) != pdPASS) {
        atomic_store(&s_task_alive, false);
        portal_trig_failed(&s_trig);
        ESP_LOGE(TAG, "setup network not opened: no memory for its task (largest internal block %u)",
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    }
}

static void portal_request_hook(void)
{
    (void)xouserap_portal_request();
}

bool xouserap_portal_up(void)
{
    return atomic_load(&s_portal_up);
}

esp_err_t xouserap_portal_request(void)
{
    if (!s_started) {
        return ESP_ERR_INVALID_STATE;
    }
    atomic_store(&s_portal_req, true);
    return ESP_OK;
}

void xouserap_portal_saved(void)
{
    atomic_store(&s_portal_saved, true);
}

size_t xouserap_portal_scan_json(char *out, size_t cap)
{
    size_t n = 0U;
    if (out != NULL && cap > 0U && lock()) {
        n = portal_scan_json(s_scan, s_scan_n, out, cap);
        (void)xSemaphoreGive(s_mx);
    }
    return n;
}

esp_err_t xouserap_start(void)
{
    if (s_started) {
        return ESP_ERR_INVALID_STATE;
    }
    s_mx = xSemaphoreCreateMutexStatic(&s_mx_storage);
    uint8_t mac[MAC_BYTES];
    bool have = false;
    bool enabled = USERAP_ENABLED_DEFAULT;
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
    if (rc == ESP_OK) {
        rc = adminwin_idf_set_portal(portal_request_hook, xouserap_portal_up);
    }
    if (rc != ESP_OK) {
        return rc;
    }
    s_started = true;
    userap_hand_init(&s_hand, enabled);
    event(USERAP_EV_WINDOW_CLOSED);   /* no window at boot: starts the user AP only if `userap on` */
    portal_trig_init(&s_trig);
    const esp_timer_create_args_t watch = {.callback = watch_cb, .name = "xo_setup_watch"};
    if (esp_timer_create(&watch, &s_watch) != ESP_OK ||
        esp_timer_start_periodic(s_watch, (uint64_t)SETUP_TICK_MS * (uint64_t)US_PER_MS) != ESP_OK) {
        ESP_LOGE(TAG, "setup watch timer not started: no setup network");
    }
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
