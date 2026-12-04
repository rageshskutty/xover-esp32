/*
 * /api/user routes (ADR 0028 decision 4, V2-06). One server on port 80 serves both interfaces: station
 * clients get the station table, user AP clients only the user AP table (index, status, /api/user); no
 * token, the network is the access control. Runtime UNVERIFIED.
 * /api/wifi (V2-12, ADR 0033): station Wi-Fi setup, user AP only, gated by the device setup code.
 * Setup network table (V2-13, ADR 0034): page, scan list and PUT /api/setup for `xover-connect` clients.
 */
#include "xoweb_user_priv.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_http_server.h"
#include "esp_log.h"

#include "xoapp.h"
#include "xonet.h"
#include "xoprov.h"
#include "portal_plan.h"
#include "xosec_nvs.h"
#include "xouserap.h"
#include "xoweb_req.h"
#include "xoweb_wifi.h"

#define HDR_TYPE_MAX      48U
#define ERR_BODY_MAX      64U
#define STATUS_BODY_MAX   320U
#define GET_BODY_MAX      640U   /* source list, volume and the EQ (ADR 0038) */
#define USER_BODY_CAP    (XOWEB_USER_BODY_MAX + 1U)
#define RECV_MAX_TIMEOUTS 3U
#define OK_BODY           "{\"ok\":true}"
#define WIFI_BODY_CAP     (XOWEB_WIFI_PUT_MAX + 1U)
#define WIFI_GET_MAX      96U
#define IP_OCTET_MASK     0xFFU
#define IP_SHIFT_1        8U
#define IP_SHIFT_2        16U
#define IP_SHIFT_3        24U
#define PORTAL_HOME       "http://192.168.4.1/" /* the soft-AP address (esp_netif default) */
#define HTTP_FOUND        302

_Static_assert(XOWEB_WIFI_PUT_MAX == XOWEB_WIFI_BODY_MAX, "route cap and parser cap must agree");
_Static_assert(XOWEB_WIFI_CODE_LEN + 1U == XOPROV_POP_CAP, "setup code is the BLE proof of possession");

static const char *TAG = "xoweb";
static uint32_t s_wifi_fails; /* wrong setup codes since boot; only the httpd task touches it */

extern const char index_html_start[] asm("_binary_index_html_start");
extern const char manifest_json_start[] asm("_binary_manifest_json_start");
extern const char setup_html_start[] asm("_binary_setup_html_start");
extern const uint8_t icon_png_start[] asm("_binary_icon_png_start");
extern const uint8_t icon_png_end[] asm("_binary_icon_png_end");

/* The manifest and icon never change within one firmware image (V2-09b). */
#define ASSET_CACHE "public, max-age=86400"

static const char *status_line(int code)
{
    switch (code) {
    case 200: return "200 OK";
    case 302: return "302 Found";
    case 400: return "400 Bad Request";
    case 404: return "404 Not Found";
    case 409: return "409 Conflict";
    case 413: return "413 Content Too Large";
    case 415: return "415 Unsupported Media Type";
    case 503: return "503 Service Unavailable";
    default:  return "500 Internal Server Error";
    }
}

static esp_err_t send_err(httpd_req_t *req, const char *name)
{
    char body[ERR_BODY_MAX];
    size_t n = xoweb_err_body(name, body, sizeof body);
    if (n == 0U) {
        name = "E_IO";
        n = xoweb_err_body(name, body, sizeof body);
    }
    (void)httpd_resp_set_status(req, status_line(xoweb_http_status(name)));
    (void)httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, body, (ssize_t)n);
}

static esp_err_t send_json(httpd_req_t *req, const char *body, size_t n)
{
    (void)httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, body, (ssize_t)n);
}

static xoweb_method_t method_of(const httpd_req_t *req)
{
    switch (req->method) {
    case HTTP_GET:
        return XOWEB_M_GET;
    case HTTP_PUT:
        return XOWEB_M_PUT;
    default:
        return XOWEB_M_OTHER;
    }
}

static const char *body_err_name(xoweb_body_err_t e)
{
    if (e == XOWEB_BODY_E_TOO_LARGE) {
        return "E_TOO_LARGE";
    }
    return (e == XOWEB_BODY_E_MEDIA) ? "E_MEDIA" : "E_EMPTY";
}

static bool recv_body(httpd_req_t *req, char *buf)
{
    size_t got = 0U;
    uint32_t timeouts = 0U;
    while (got < req->content_len) {
        const int r = httpd_req_recv(req, &buf[got], req->content_len - got);
        if (r == HTTPD_SOCK_ERR_TIMEOUT) {
            timeouts++;
            if (timeouts > RECV_MAX_TIMEOUTS) {
                return false;
            }
            continue;
        }
        if (r <= 0) {
            return false;
        }
        timeouts = 0U;
        got += (size_t)r;
    }
    buf[got] = '\0';
    return true;
}

static esp_err_t user_get(httpd_req_t *req)
{
    char body[GET_BODY_MAX];
    const size_t n = xoapp_user_json(body, sizeof body);
    return (n == 0U) ? send_err(req, "E_BUSY") : send_json(req, body, n);
}

static esp_err_t user_put(httpd_req_t *req)
{
    char type[HDR_TYPE_MAX];
    const char *ct = NULL;
    if (httpd_req_get_hdr_value_str(req, "Content-Type", type, sizeof type) != ESP_ERR_NOT_FOUND) {
        ct = type;
    }
    const xoweb_body_err_t be = xoweb_check_body(XOWEB_ROUTE_USER_PUT, req->content_len, ct);
    if (be != XOWEB_BODY_OK) {
        return send_err(req, body_err_name(be));
    }
    char body[USER_BODY_CAP];
    if (!recv_body(req, body)) {
        return ESP_FAIL;
    }
    const xo_err_t rc = xoapp_user_apply(body, req->content_len);
    return (rc == XO_OK) ? send_json(req, OK_BODY, strlen(OK_BODY)) : send_err(req, xo_err_str(rc));
}

static esp_err_t wifi_get(httpd_req_t *req)
{
    const uint32_t ip = xonet_sta_connected() ? xonet_sta_ip() : 0U; /* lwIP order: first octet in the low byte */
    char body[WIFI_GET_MAX];
    const int n = snprintf(body, sizeof body,
                           "{\"configured\":%s,\"connected\":%s,\"reason\":%u,\"ip\":\"%u.%u.%u.%u\"}",
                           xonet_sta_configured() ? "true" : "false", (ip != 0U) ? "true" : "false",
                           (unsigned)xonet_sta_last_reason(),
                           (unsigned)(ip & IP_OCTET_MASK), (unsigned)((ip >> IP_SHIFT_1) & IP_OCTET_MASK),
                           (unsigned)((ip >> IP_SHIFT_2) & IP_OCTET_MASK), (unsigned)((ip >> IP_SHIFT_3) & IP_OCTET_MASK));
    if (n <= 0 || (size_t)n >= sizeof body) {
        return send_err(req, "E_IO");
    }
    return send_json(req, body, (size_t)n);
}

/* Order: body bounds, lockout, schema, setup code, store, join. Nothing is stored unless every check passed. */
static esp_err_t wifi_put(httpd_req_t *req)
{
    char type[HDR_TYPE_MAX];
    const char *ct = NULL;
    if (httpd_req_get_hdr_value_str(req, "Content-Type", type, sizeof type) != ESP_ERR_NOT_FOUND) {
        ct = type;
    }
    const xoweb_body_err_t be = xoweb_check_body(XOWEB_ROUTE_WIFI_PUT, req->content_len, ct);
    if (be != XOWEB_BODY_OK) {
        return send_err(req, body_err_name(be));
    }
    if (xoweb_wifi_locked(s_wifi_fails)) {
        return send_err(req, "E_BUSY");
    }
    char body[WIFI_BODY_CAP];
    if (!recv_body(req, body)) {
        return ESP_FAIL;
    }
    xoweb_wifi_req_t w;
    const xoweb_wifi_err_t pe = xoweb_wifi_parse(body, &w);
    (void)memset(body, 0, sizeof body);
    if (pe != XOWEB_WIFI_OK) {
        return send_err(req, "E_SCHEMA");
    }
    char pop[XOPROV_POP_CAP];
    const char *err = NULL;
    if (xoprov_pop_get(pop) != ESP_OK) {
        err = "E_IO";
    } else if (!xoweb_wifi_code_eq(w.code, pop)) {
        s_wifi_fails++;
        ESP_LOGW(TAG, "wifi setup: wrong setup code (%u of %u)", (unsigned)s_wifi_fails, (unsigned)XOWEB_WIFI_FAIL_MAX);
        err = "E_AUTH";
    } else if (xosec_nvs_wifi_set(w.ssid, w.pass) != ESP_OK) {
        err = "E_IO";
    }
    (void)memset(pop, 0, sizeof pop);
    xoweb_wifi_req_wipe(&w);
    if (err != NULL) {
        return send_err(req, err);
    }
    ESP_LOGI(TAG, "wifi setup: station network stored from the user AP page");
    const esp_err_t rc = send_json(req, OK_BODY, strlen(OK_BODY));
    if (xonet_sta_reload() != ESP_OK) {
        ESP_LOGE(TAG, "wifi setup: station reload failed, the stored network applies after reboot");
    }
    return rc;
}

/* PUT /api/setup (ADR 0034): body bounds, schema, store; then the setup network closes and the station
 * joins. No setup code: the open network is short-lived and single-client instead. */
static esp_err_t setup_put(httpd_req_t *req)
{
    char type[HDR_TYPE_MAX];
    const char *ct = NULL;
    if (httpd_req_get_hdr_value_str(req, "Content-Type", type, sizeof type) != ESP_ERR_NOT_FOUND) {
        ct = type;
    }
    const xoweb_body_err_t be = xoweb_check_body(XOWEB_ROUTE_PORTAL_SETUP, req->content_len, ct);
    if (be != XOWEB_BODY_OK) {
        return send_err(req, body_err_name(be));
    }
    char body[WIFI_BODY_CAP];
    if (!recv_body(req, body)) {
        return ESP_FAIL;
    }
    xoweb_wifi_req_t w;
    const xoweb_wifi_err_t pe = xoweb_wifi_parse_setup(body, &w);
    (void)memset(body, 0, sizeof body);
    if (pe != XOWEB_WIFI_OK) {
        return send_err(req, "E_SCHEMA");
    }
    const esp_err_t se = xosec_nvs_wifi_set(w.ssid, w.pass);
    xoweb_wifi_req_wipe(&w);
    if (se != ESP_OK) {
        return send_err(req, "E_IO");
    }
    ESP_LOGI(TAG, "setup: station network stored from the setup network page");
    const esp_err_t rc = send_json(req, OK_BODY, strlen(OK_BODY));
    xouserap_portal_saved(); /* closes in 3 s, then the station joins */
    return rc;
}

static esp_err_t portal_scan(httpd_req_t *req)
{
    static EXT_RAM_BSS_ATTR char json[PORTAL_SCAN_JSON]; /* one httpd task: a static buffer keeps the stack small */
    const size_t n = xouserap_portal_scan_json(json, sizeof json);
    return (n == 0U) ? send_err(req, "E_BUSY") : send_json(req, json, n);
}

esp_err_t xoweb_portal_route(httpd_req_t *req)
{
    const xoweb_method_t m = method_of(req);
    switch (xoweb_route_portal(m, req->uri)) {
    case XOWEB_ROUTE_PORTAL_PAGE:
        (void)httpd_resp_set_type(req, "text/html");
        (void)httpd_resp_set_hdr(req, "Cache-Control", "no-store");
        return httpd_resp_send(req, setup_html_start, HTTPD_RESP_USE_STRLEN);
    case XOWEB_ROUTE_PORTAL_SCAN:
        return portal_scan(req);
    case XOWEB_ROUTE_PORTAL_SETUP:
        return setup_put(req);
    default:
        break;
    }
    if (m != XOWEB_M_GET) {
        return send_err(req, "E_NONE");
    }
    /* phone and laptop connectivity probes land here: the redirect makes them show the setup page */
    (void)httpd_resp_set_status(req, status_line(HTTP_FOUND));
    (void)httpd_resp_set_hdr(req, "Location", PORTAL_HOME);
    (void)httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, NULL, 0);
}

esp_err_t xoweb_user_route(httpd_req_t *req, xoweb_route_t route)
{
    return (route == XOWEB_ROUTE_USER_GET) ? user_get(req) : user_put(req);
}

esp_err_t xoweb_send_asset(httpd_req_t *req, xoweb_route_t route)
{
    switch (route) {
    case XOWEB_ROUTE_INDEX:
        (void)httpd_resp_set_type(req, "text/html");
        return httpd_resp_send(req, index_html_start, HTTPD_RESP_USE_STRLEN);
    case XOWEB_ROUTE_MANIFEST:
        (void)httpd_resp_set_type(req, "application/manifest+json");
        (void)httpd_resp_set_hdr(req, "Cache-Control", ASSET_CACHE);
        return httpd_resp_send(req, manifest_json_start, HTTPD_RESP_USE_STRLEN);
    case XOWEB_ROUTE_ICON:
        (void)httpd_resp_set_type(req, "image/png");
        (void)httpd_resp_set_hdr(req, "Cache-Control", ASSET_CACHE);
        return httpd_resp_send(req, (const char *)icon_png_start, (ssize_t)(icon_png_end - icon_png_start));
    default:
        return send_err(req, "E_NONE");
    }
}

/* Port 80 requests from user AP clients (the caller chose XOWEB_TABLE_USERAP): only the user AP table. */
esp_err_t xoweb_user_ap_route(httpd_req_t *req)
{
    const xoweb_route_t route = xoweb_route_userap(method_of(req), req->uri);
    if (!xoweb_route_on_userap(route)) {
        return send_err(req, "E_NONE");
    }
    switch (route) {
    case XOWEB_ROUTE_INDEX:
    case XOWEB_ROUTE_MANIFEST:
    case XOWEB_ROUTE_ICON:
        return xoweb_send_asset(req, route);
    case XOWEB_ROUTE_STATUS: {
        char body[STATUS_BODY_MAX];
        const size_t n = xoapp_status_json(body, sizeof body);
        return (n == 0U) ? send_err(req, "E_IO") : send_json(req, body, n);
    }
    case XOWEB_ROUTE_WIFI_GET:
        return wifi_get(req);
    case XOWEB_ROUTE_WIFI_PUT:
        return wifi_put(req);
    default:
        return xoweb_user_route(req, route);
    }
}
