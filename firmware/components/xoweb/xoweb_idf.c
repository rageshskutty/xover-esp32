/* Main HTTP server on the station interface (ADR 0023 D8, V1-22). Runtime UNVERIFIED. */
#include "xoweb_srv.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "mdns.h"

#include "adminwin_idf.h"
#include "xoapp.h"
#include "xonet.h"
#include "xouserap.h"
#include "xoweb_buf_priv.h"
#include "xoweb_user_priv.h"
#include "xoweb_req.h"

#define TAG "xoweb"

#define SRV_PORT           80U
/* V2-08e (ADR 0030): the device answers as xover.local and advertises its page as _http._tcp. */
#define MDNS_HOST          "xover"
#define MDNS_INSTANCE      "XOVER crossover"
#define SRV_MAX_HANDLERS   8U
/* xoapp_apply runs xocfg_validate + xocfg_build on this stack. V1-31b measured about 21.3 KB used
 * (12 KB overflowed). V2-08d walks the protection grid in chunks: board measurement (LOOPBACK-DSP,
 * docs/bringup-logs/loopback-dsp-20261204-v2-08d.txt): main_stack_free_min=26100 of 32768 bytes,
 * i.e. 6668 bytes used; 10 KB keeps over 50 % margin and fits internal RAM next to Wi-Fi and the
 * audio DMA (ADR 0029). The PUT log line prints the high-water mark. */
#define SRV_STACK_BYTES    10240U
#define RECV_MAX_TIMEOUTS  3U /* consecutive recv timeouts (default 5 s each) before the request fails */
#define HDR_AUTH_MAX       96U
#define HDR_TYPE_MAX       48U
#define ERR_BODY_MAX       64U
#define SEQ_BODY_MAX       40U
#define XOWEB_ID_MAX       32U /* "?id=" value, [A-Za-z0-9_-]{1,31} plus NUL */
#define V4_MAPPED_ZEROS    10U
#define V4_MAPPED_OFFSET   12U
#define V4_BYTES           4U
#define BYTE_BITS          8U
#define BYTE_ONES          0xFFU
#define OK_BODY            "{\"ok\":true}"
#define OK_WARN_BODY       "{\"ok\":true,\"warnings\":[\"W_PEAK_GAIN_HIGH\"]}"

/* One request at a time (single-threaded server task); holds the request body or a response. */
/* Core 0 only, never read by the DSP task: placed in PSRAM (ADR 0029). Flash writes from it go through
 * the esp_flash bounce buffer. */
static EXT_RAM_BSS_ATTR char s_buf[XOAPP_DOC_MAX + 1U];
static httpd_handle_t s_srv;
static SemaphoreHandle_t s_buf_mx;
static StaticSemaphore_t s_buf_mx_storage;

esp_err_t xoweb_buf_init(void)
{
    if (s_buf_mx == NULL) {
        s_buf_mx = xSemaphoreCreateMutexStatic(&s_buf_mx_storage);
    }
    return (s_buf_mx != NULL) ? ESP_OK : ESP_ERR_NO_MEM;
}

char *xoweb_buf_take(void)
{
    return (s_buf_mx != NULL && xSemaphoreTake(s_buf_mx, 0) == pdTRUE) ? s_buf : NULL;
}

void xoweb_buf_give(void)
{
    (void)xSemaphoreGive(s_buf_mx);
}

typedef struct {
    int code;
    const char *line;
} status_line_t;

static const status_line_t k_lines[] = {
    {200, "200 OK"}, {400, "400 Bad Request"}, {401, "401 Unauthorized"}, {404, "404 Not Found"},
    {409, "409 Conflict"}, {413, "413 Content Too Large"}, {415, "415 Unsupported Media Type"},
    {422, "422 Unprocessable Content"}, {423, "423 Locked"}, {500, "500 Internal Server Error"},
    {503, "503 Service Unavailable"},
};

static const char *status_line(int code)
{
    for (size_t i = 0U; i < sizeof k_lines / sizeof k_lines[0]; i++) {
        if (k_lines[i].code == code) {
            return k_lines[i].line;
        }
    }
    return "500 Internal Server Error";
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

/* IPv4 (host order) of a socket address; IPv4-mapped IPv6 accepted. */
static bool sockaddr_ipv4(const struct sockaddr_storage *ss, uint32_t *ip)
{
    if (ss->ss_family == AF_INET) {
        *ip = lwip_ntohl(((const struct sockaddr_in *)ss)->sin_addr.s_addr);
        return true;
    }
#if LWIP_IPV6
    if (ss->ss_family == AF_INET6) {
        const uint8_t *a = ((const struct sockaddr_in6 *)ss)->sin6_addr.s6_addr;
        for (size_t i = 0U; i < V4_MAPPED_ZEROS; i++) {
            if (a[i] != 0U) {
                return false;
            }
        }
        if (a[V4_MAPPED_ZEROS] != BYTE_ONES || a[V4_MAPPED_ZEROS + 1U] != BYTE_ONES) {
            return false;
        }
        uint32_t v = 0U;
        for (size_t i = 0U; i < V4_BYTES; i++) {
            v = (v << BYTE_BITS) | a[V4_MAPPED_OFFSET + i];
        }
        *ip = v;
        return true;
    }
#endif
    return false;
}

static bool request_on_sta(httpd_req_t *req)
{
    const uint32_t sta = xonet_sta_ip();
    const int fd = httpd_req_to_sockfd(req);
    struct sockaddr_storage local;
    socklen_t len = sizeof(local);
    uint32_t local_ip = 0U;
    if (sta == 0U || fd < 0 || getsockname(fd, (struct sockaddr *)&local, &len) != 0 ||
        !sockaddr_ipv4(&local, &local_ip)) {
        return false;
    }
    return xoweb_request_on_sta(local_ip, lwip_ntohl(sta));
}

static xoweb_method_t method_of(const httpd_req_t *req)
{
    switch (req->method) {
    case HTTP_GET:
        return XOWEB_M_GET;
    case HTTP_PUT:
        return XOWEB_M_PUT;
    case HTTP_POST:
        return XOWEB_M_POST;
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

static xo_err_t check_token(httpd_req_t *req)
{
    char auth[HDR_AUTH_MAX];
    if (httpd_req_get_hdr_value_str(req, "Authorization", auth, sizeof auth) != ESP_OK) {
        auth[0] = '\0';
    }
    return xoapp_check_token(auth, strlen(auth));
}

/* Receives exactly req->content_len bytes (already checked <= 32768) into s_buf. */
static bool recv_body(httpd_req_t *req)
{
    size_t got = 0U;
    uint32_t timeouts = 0U;
    while (got < req->content_len) {
        const int r = httpd_req_recv(req, &s_buf[got], req->content_len - got);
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
    s_buf[got] = '\0';
    return true;
}

static esp_err_t do_route(httpd_req_t *req, xoweb_route_t route)
{
    switch (route) {
    case XOWEB_ROUTE_STATUS: {
        const size_t n = xoapp_status_json(s_buf, sizeof s_buf);
        return (n == 0U) ? send_err(req, "E_IO") : send_json(req, s_buf, n);
    }
    case XOWEB_ROUTE_CONFIG_GET: {
        const size_t n = xoapp_active_config(s_buf, sizeof s_buf);
        return (n == 0U) ? send_err(req, "E_NONE") : send_json(req, s_buf, n);
    }
    case XOWEB_ROUTE_CONFIG_PUT: {
        if (!recv_body(req)) {
            return ESP_FAIL;
        }
        const xo_err_t rc = xoapp_apply(s_buf, req->content_len);
        ESP_LOGI(TAG, "PUT /api/config -> %s (stack high water mark %u bytes)", xo_err_str(rc),
                 (unsigned)uxTaskGetStackHighWaterMark(NULL));
        if (rc != XO_OK) {
            return send_err(req, xo_err_str(rc));
        }
        const char *ok = xoapp_peak_warn() ? OK_WARN_BODY : OK_BODY;
        return send_json(req, ok, strlen(ok));
    }
    case XOWEB_ROUTE_CONFIG_COMMIT: {
        uint32_t seq = 0U;
        const xo_err_t rc = xoapp_commit(&seq);
        if (rc != XO_OK) {
            return send_err(req, xo_err_str(rc));
        }
        char body[SEQ_BODY_MAX];
        const int n = snprintf(body, sizeof body, "{\"ok\":true,\"seq\":%lu}", (unsigned long)seq);
        return (n > 0 && (size_t)n < sizeof body) ? send_json(req, body, (size_t)n)
                                                  : send_err(req, "E_IO");
    }
    case XOWEB_ROUTE_RESPONSE: {
        char id[XOWEB_ID_MAX];
        if (!xoweb_query_id(req->uri, id, sizeof id)) {
            return send_err(req, "E_SCHEMA");
        }
        const size_t n = xoapp_response_json(id, s_buf, sizeof s_buf);
        return (n == 0U) ? send_err(req, "E_NONE") : send_json(req, s_buf, n);
    }
    default:
        return send_err(req, "E_NONE");
    }
}

static esp_err_t handler(httpd_req_t *req)
{
    const bool on_sta = request_on_sta(req);
    const xoweb_table_t table = xoweb_pick_table(on_sta, !on_sta && adminwin_idf_request_from_ap(req),
                                                 xouserap_is_up(), xouserap_portal_up());
    if (table == XOWEB_TABLE_PORTAL) {
        return xoweb_portal_route(req); /* setup network clients: setup page, scan list and save only */
    }
    if (table == XOWEB_TABLE_USERAP) {
        return xoweb_user_ap_route(req); /* user AP clients: index, status and /api/user only */
    }
    if (table != XOWEB_TABLE_STA) {
        return send_err(req, "E_NONE");
    }
    const xoweb_route_t route = xoweb_route(method_of(req), req->uri, false);
    if (route == XOWEB_ROUTE_UNKNOWN) {
        return send_err(req, "E_NONE");
    }
    if (xoweb_route_needs_token(route)) {
        const xo_err_t rc = check_token(req);
        if (rc != XO_OK) {
            return send_err(req, xo_err_str(rc));
        }
    }
    char type[HDR_TYPE_MAX];
    const char *ct = NULL;
    if (httpd_req_get_hdr_value_str(req, "Content-Type", type, sizeof type) != ESP_ERR_NOT_FOUND) {
        ct = type;
    }
    const xoweb_body_err_t be = xoweb_check_body(route, req->content_len, ct);
    if (be != XOWEB_BODY_OK) {
        return send_err(req, body_err_name(be));
    }
    if (route == XOWEB_ROUTE_USER_GET || route == XOWEB_ROUTE_USER_PUT) {
        return xoweb_user_route(req, route); /* small stack buffers: the shared document buffer stays free */
    }
    if (route == XOWEB_ROUTE_INDEX || route == XOWEB_ROUTE_MANIFEST || route == XOWEB_ROUTE_ICON) {
        return xoweb_send_asset(req, route); /* embedded constants: the shared document buffer stays free */
    }
    if (route == XOWEB_ROUTE_CONFIG_COMMIT) {
        return do_route(req, route); /* commit leaves the shared document buffer alone */
    }
    if (xoweb_buf_take() == NULL) {
        return send_err(req, "E_BUSY"); /* the admin server holds the buffer */
    }
    const esp_err_t rc = do_route(req, route);
    xoweb_buf_give();
    return rc;
}

/* mDNS runs on core 0 from the first successful server start; it answers on the station and the
 * user AP interfaces. A failure only costs the name (the IP address still works), so it is logged
 * and the server keeps running. */
static void mdns_up(void)
{
    static bool s_mdns_on;
    if (s_mdns_on) {
        return;
    }
    esp_err_t e = mdns_init();
    if (e == ESP_OK) {
        e = mdns_hostname_set(MDNS_HOST);
    }
    if (e == ESP_OK) {
        e = mdns_instance_name_set(MDNS_INSTANCE);
    }
    if (e == ESP_OK) {
        e = mdns_service_add(NULL, "_http", "_tcp", (uint16_t)SRV_PORT, NULL, 0U);
    }
    if (e != ESP_OK) {
        ESP_LOGW(TAG, "mdns: %s", esp_err_to_name(e));
        mdns_free();
        return;
    }
    s_mdns_on = true;
    ESP_LOGI(TAG, "mdns: http://%s.local/", MDNS_HOST);
}

esp_err_t xoweb_start(void)
{
    if (s_srv != NULL) {
        return ESP_OK;
    }
    const esp_err_t be = xoweb_buf_init();
    if (be != ESP_OK) {
        return be;
    }
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.server_port = (uint16_t)SRV_PORT;
    cfg.max_uri_handlers = (uint16_t)SRV_MAX_HANDLERS;
    cfg.lru_purge_enable = true;
    cfg.stack_size = SRV_STACK_BYTES;
    cfg.uri_match_fn = httpd_uri_match_wildcard;
    httpd_handle_t h = NULL;
    esp_err_t e = httpd_start(&h, &cfg);
    if (e != ESP_OK) {
        return e;
    }
    static const httpd_method_t methods[] = {HTTP_GET, HTTP_PUT, HTTP_POST};
    for (size_t i = 0U; i < sizeof methods / sizeof methods[0]; i++) {
        const httpd_uri_t u = {.uri = "/*", .method = methods[i], .handler = handler, .user_ctx = NULL};
        e = httpd_register_uri_handler(h, &u);
        if (e != ESP_OK) {
            (void)httpd_stop(h);
            return e;
        }
    }
    s_srv = h;
    ESP_LOGI(TAG, "main server listening on port %u", (unsigned)SRV_PORT);
    mdns_up();
    return ESP_OK;
}
