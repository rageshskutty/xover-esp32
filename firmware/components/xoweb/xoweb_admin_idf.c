/*
 * Admin window routes (ADR 0014 P3, ADR 0023 D7, V1-23). They run on the admin
 * server of adminwin (AP interface only, 32 KB task). Nothing here arms the
 * window: only the button or the USB serial command can (S4). Runtime UNVERIFIED.
 */
#include "xoweb_buf_priv.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "esp_http_server.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"

#include "adminwin_idf.h"
#include "xoapp.h"
#include "xoaudit.h"
#include "xoaudit_nvs.h"
#include "xonet.h"
#include "xoweb_req.h"

#define TAG "xoweb_admin"

#define HDR_AUTH_MAX      96U
#define HDR_TYPE_MAX      48U
#define HDR_HOST_MAX      48U
#define ADDR_TEXT_MAX     16U
#define HDR_ORIGIN_MAX    48U
#define ERR_BODY_MAX      64U
#define RECV_MAX_TIMEOUTS 3U /* consecutive recv timeouts (default 5 s each) before the request fails */
#define BYTE_BITS         8U
#define BYTE_MASK         0xFFU
#define OK_BODY           "{\"ok\":true}"
#define AUDIT_REASON_NONE 0U
#define AUDIT_DETAIL_NONE 0U
#define HTTP_FORBIDDEN    403

extern const char admin_html_start[] asm("_binary_admin_html_start");

static const char *status_line(int code)
{
    switch (code) {
    case 200: return "200 OK";
    case 401: return "401 Unauthorized";
    case 403: return "403 Forbidden";
    case 409: return "409 Conflict";
    case 413: return "413 Content Too Large";
    case 415: return "415 Unsupported Media Type";
    case 422: return "422 Unprocessable Content";
    case 423: return "423 Locked";
    case 503: return "503 Service Unavailable";
    default:  return "500 Internal Server Error";
    }
}

static esp_err_t send_err(httpd_req_t *req, const char *name, int code)
{
    char body[ERR_BODY_MAX];
    const size_t n = xoweb_err_body(name, body, sizeof body);
    if (n == 0U) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, NULL);
    }
    (void)httpd_resp_set_status(req, status_line(code));
    (void)httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, body, (ssize_t)n);
}

static esp_err_t send_xo_err(httpd_req_t *req, const char *name)
{
    return send_err(req, name, xoweb_http_status(name));
}

/* Same answer as an unknown path (window closed, or not the admin AP). */
static esp_err_t send_unknown(httpd_req_t *req)
{
    return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, NULL);
}

static bool visible(httpd_req_t *req)
{
    return adminwin_idf_window_usable() && adminwin_idf_request_from_ap(req);
}

static esp_err_t page_get(httpd_req_t *req)
{
    if (!visible(req)) {
        return send_unknown(req);
    }
    (void)httpd_resp_set_type(req, "text/html");
    return httpd_resp_send(req, admin_html_start, HTTPD_RESP_USE_STRLEN);
}

/* "a.b.c.d" of the AP address (xonet returns network byte order). */
static size_t ap_ip_text(char *out, size_t cap)
{
    const uint32_t ip = lwip_ntohl(xonet_ap_ip());
    const int n = snprintf(out, cap, "%u.%u.%u.%u", (unsigned)((ip >> (3U * BYTE_BITS)) & BYTE_MASK),
                           (unsigned)((ip >> (2U * BYTE_BITS)) & BYTE_MASK),
                           (unsigned)((ip >> BYTE_BITS) & BYTE_MASK), (unsigned)(ip & BYTE_MASK));
    return (n > 0 && (size_t)n < cap) ? (size_t)n : 0U;
}

/* A header value, or NULL if missing or truncated (the pure gate treats both as a mismatch). */
static const char *header_or_null(httpd_req_t *req, const char *name, char *buf, size_t cap)
{
    return (httpd_req_get_hdr_value_str(req, name, buf, cap) == ESP_OK) ? buf : NULL;
}

static bool origin_present(httpd_req_t *req)
{
    return httpd_req_get_hdr_value_len(req, "Origin") != 0U;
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

/* A bad or missing token: audit, count against the window (fail closed if it cannot be counted). */
static esp_err_t token_failed(httpd_req_t *req, const char *name)
{
    if (xoweb_admin_counts_as_auth_fail(name)) {
        xoaudit_nvs_log((uint8_t)XOAUDIT_EV_AUTH_FAIL, AUDIT_REASON_NONE, AUDIT_DETAIL_NONE);
        if (adminwin_idf_report_auth_fail() != ESP_OK) {
            ESP_LOGE(TAG, "auth failure could not be reported: admin window sealed");
        }
        ESP_LOGW(TAG, "admin authentication failure");
    }
    return send_xo_err(req, name);
}

static esp_err_t config_put(httpd_req_t *req)
{
    char ip[ADDR_TEXT_MAX];
    char host[HDR_HOST_MAX];
    char origin[HDR_ORIGIN_MAX];
    const bool ip_ok = ap_ip_text(ip, sizeof ip) != 0U;
    const bool vis = visible(req);
    const xoweb_admin_gate_t gate = xoweb_admin_gate(
        vis && ip_ok, vis && adminwin_idf_auth_allowed(), header_or_null(req, "Host", host, sizeof host),
        origin_present(req), header_or_null(req, "Origin", origin, sizeof origin), ip,
        (uint16_t)ADMINWIN_IDF_HTTP_PORT);
    if (gate == XOWEB_ADMIN_UNKNOWN) {
        return send_unknown(req);
    }
    if (gate == XOWEB_ADMIN_BUSY) {
        return send_xo_err(req, "E_BUSY");
    }
    if (gate == XOWEB_ADMIN_FORBIDDEN) {
        return send_err(req, "E_AUTH", HTTP_FORBIDDEN);
    }
    char auth[HDR_AUTH_MAX];
    if (httpd_req_get_hdr_value_str(req, "Authorization", auth, sizeof auth) != ESP_OK) {
        auth[0] = '\0';
    }
    const xo_err_t tc = xoapp_check_admin_token(auth, strlen(auth));
    if (tc != XO_OK) {
        return token_failed(req, xo_err_str(tc));
    }
    char type[HDR_TYPE_MAX];
    const char *ct = NULL;
    if (httpd_req_get_hdr_value_str(req, "Content-Type", type, sizeof type) != ESP_ERR_NOT_FOUND) {
        ct = type;
    }
    const xoweb_body_err_t be = xoweb_check_body(XOWEB_ROUTE_ADMIN_CONFIG_PUT, req->content_len, ct);
    if (be != XOWEB_BODY_OK) {
        return send_xo_err(req, body_err_name(be));
    }
    char *buf = xoweb_buf_take(); /* shared with the main server, which answers E_BUSY meanwhile */
    if (buf == NULL) {
        return send_xo_err(req, "E_BUSY");
    }
    esp_err_t out = ESP_FAIL;
    if (recv_body(req, buf)) {
        const xo_err_t rc = xoapp_admin_commit(buf, req->content_len);
        ESP_LOGI(TAG, "PUT /admin/config -> %s (stack high water mark %u bytes)", xo_err_str(rc),
                 (unsigned)uxTaskGetStackHighWaterMark(NULL));
        if (rc != XO_OK) {
            out = send_xo_err(req, xo_err_str(rc));
        } else {
            (void)httpd_resp_set_type(req, "application/json");
            out = httpd_resp_send(req, OK_BODY, HTTPD_RESP_USE_STRLEN);
        }
    }
    xoweb_buf_give();
    return out;
}

esp_err_t xoweb_admin_register(void)
{
    static const httpd_uri_t routes[] = {
        {.uri = "/", .method = HTTP_GET, .handler = page_get, .user_ctx = NULL},
        {.uri = "/admin", .method = HTTP_GET, .handler = page_get, .user_ctx = NULL},
        {.uri = "/admin/config", .method = HTTP_PUT, .handler = config_put, .user_ctx = NULL},
    };
    const esp_err_t rc = xoweb_buf_init();
    if (rc != ESP_OK) {
        return rc;
    }
    return adminwin_idf_set_routes(routes, sizeof routes / sizeof routes[0]);
}
