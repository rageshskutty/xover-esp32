/*
 * /api/user routes (ADR 0028 decision 4, V2-06). The same handlers serve the station server (port 80)
 * and the user AP server; no token, the network is the access control. The user AP server answers
 * only the user AP route table (index, status, /api/user) and only to clients of the AP interface.
 * Runtime UNVERIFIED.
 */
#include "xoweb_user_priv.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "esp_http_server.h"

#include "adminwin_idf.h"
#include "xoapp.h"
#include "xouserap.h"
#include "xoweb_req.h"

#define HDR_TYPE_MAX      48U
#define ERR_BODY_MAX      64U
#define STATUS_BODY_MAX   320U
#define GET_BODY_MAX      160U
#define USER_BODY_CAP    (XOWEB_USER_BODY_MAX + 1U)
#define RECV_MAX_TIMEOUTS 3U
#define OK_BODY           "{\"ok\":true}"

extern const char index_html_start[] asm("_binary_index_html_start");

static const char *status_line(int code)
{
    switch (code) {
    case 200: return "200 OK";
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

esp_err_t xoweb_user_route(httpd_req_t *req, xoweb_route_t route)
{
    return (route == XOWEB_ROUTE_USER_GET) ? user_get(req) : user_put(req);
}

/* User AP server: only the user AP table, only clients of the AP interface. */
static esp_err_t userap_handler(httpd_req_t *req)
{
    const xoweb_route_t route = xoweb_route_userap(method_of(req), req->uri);
    if (!adminwin_idf_request_from_ap(req) || !xoweb_route_on_userap(route)) {
        return send_err(req, "E_NONE");
    }
    switch (route) {
    case XOWEB_ROUTE_INDEX:
        (void)httpd_resp_set_type(req, "text/html");
        return httpd_resp_send(req, index_html_start, HTTPD_RESP_USE_STRLEN);
    case XOWEB_ROUTE_STATUS: {
        char body[STATUS_BODY_MAX];
        const size_t n = xoapp_status_json(body, sizeof body);
        return (n == 0U) ? send_err(req, "E_IO") : send_json(req, body, n);
    }
    default:
        return xoweb_user_route(req, route);
    }
}

esp_err_t xoweb_user_register(void)
{
    static const httpd_uri_t routes[] = {
        {.uri = "/*", .method = HTTP_GET, .handler = userap_handler, .user_ctx = NULL},
        {.uri = "/*", .method = HTTP_PUT, .handler = userap_handler, .user_ctx = NULL},
    };
    return xouserap_set_routes(routes, sizeof routes / sizeof routes[0]);
}
