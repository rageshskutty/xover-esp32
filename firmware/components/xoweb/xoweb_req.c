#include "xoweb_req.h"

#include <stdio.h>
#include <string.h>

#define ERR_NAME_MAX 31U
#define ID_MAX 31U
#define ERR_PREFIX "{\"err\":\""
#define ERR_SUFFIX "\"}"
#define JSON_TYPE "application/json"
#define ASCII_CASE_BIT 0x20

typedef struct {
    xoweb_method_t method;
    const char *path;
    xoweb_route_t route;
} route_row_t;

static const route_row_t k_main[] = {
    {XOWEB_M_GET, "/", XOWEB_ROUTE_INDEX},
    {XOWEB_M_GET, "/api/status", XOWEB_ROUTE_STATUS},
    {XOWEB_M_GET, "/api/config", XOWEB_ROUTE_CONFIG_GET},
    {XOWEB_M_PUT, "/api/config", XOWEB_ROUTE_CONFIG_PUT},
    {XOWEB_M_POST, "/api/config/commit", XOWEB_ROUTE_CONFIG_COMMIT},
    {XOWEB_M_GET, "/api/response", XOWEB_ROUTE_RESPONSE},
    {XOWEB_M_GET, "/api/user", XOWEB_ROUTE_USER_GET},
    {XOWEB_M_PUT, "/api/user", XOWEB_ROUTE_USER_PUT},
    {XOWEB_M_GET, "/manifest.json", XOWEB_ROUTE_MANIFEST},
    {XOWEB_M_GET, "/icon.png", XOWEB_ROUTE_ICON},
};

static const route_row_t k_userap[] = {
    {XOWEB_M_GET, "/", XOWEB_ROUTE_INDEX},
    {XOWEB_M_GET, "/api/status", XOWEB_ROUTE_STATUS},
    {XOWEB_M_GET, "/api/user", XOWEB_ROUTE_USER_GET},
    {XOWEB_M_PUT, "/api/user", XOWEB_ROUTE_USER_PUT},
    {XOWEB_M_GET, "/manifest.json", XOWEB_ROUTE_MANIFEST},
    {XOWEB_M_GET, "/icon.png", XOWEB_ROUTE_ICON},
    {XOWEB_M_GET, "/api/wifi", XOWEB_ROUTE_WIFI_GET},
    {XOWEB_M_PUT, "/api/wifi", XOWEB_ROUTE_WIFI_PUT},
};

static const route_row_t k_portal[] = {
    {XOWEB_M_GET, "/", XOWEB_ROUTE_PORTAL_PAGE},
    {XOWEB_M_GET, "/api/scan", XOWEB_ROUTE_PORTAL_SCAN},
    {XOWEB_M_PUT, "/api/setup", XOWEB_ROUTE_PORTAL_SETUP},
};

static const route_row_t k_admin[] = {
    {XOWEB_M_GET, "/", XOWEB_ROUTE_ADMIN_PAGE},
    {XOWEB_M_GET, "/admin", XOWEB_ROUTE_ADMIN_PAGE},
    {XOWEB_M_PUT, "/admin/config", XOWEB_ROUTE_ADMIN_CONFIG_PUT},
};

typedef struct {
    const char *name;
    int status;
} status_row_t;

static const status_row_t k_status[] = {
    {"E_SCHEMA", 400}, {"E_RESOURCE", 400}, {"E_RANGE", 400}, {"E_UNSTABLE", 400},
    {"E_PROTECT", 422}, {"E_PROTECT_LOCKED", 423}, {"E_UNPROVISIONED", 409}, {"E_BUSY", 409},
    {"E_AUTH", 401}, {"E_NOTOKEN", 401}, {"E_FAULT", 503}, {"E_TOO_LARGE", 413},
    {"E_MEDIA", 415}, {"E_EMPTY", 400}, {"E_NOMEM", 500}, {"E_IO", 500}, {"E_NONE", 404},
};

enum { HTTP_INTERNAL = 500 };

static bool path_equals(const char *uri, const char *path)
{
    size_t n = strlen(path);
    return strncmp(uri, path, n) == 0 && (uri[n] == '\0' || uri[n] == '?');
}

static xoweb_route_t lookup(const route_row_t *t, size_t n, xoweb_method_t m, const char *uri)
{
    for (size_t i = 0U; uri != NULL && i < n; i++) {
        if (t[i].method == m && path_equals(uri, t[i].path)) {
            return t[i].route;
        }
    }
    return XOWEB_ROUTE_UNKNOWN;
}

xoweb_route_t xoweb_route(xoweb_method_t m, const char *uri, bool admin_server)
{
    return admin_server ? lookup(k_admin, sizeof k_admin / sizeof k_admin[0], m, uri)
                        : lookup(k_main, sizeof k_main / sizeof k_main[0], m, uri);
}

xoweb_route_t xoweb_route_userap(xoweb_method_t m, const char *uri)
{
    return lookup(k_userap, sizeof k_userap / sizeof k_userap[0], m, uri);
}

xoweb_route_t xoweb_route_portal(xoweb_method_t m, const char *uri)
{
    return lookup(k_portal, sizeof k_portal / sizeof k_portal[0], m, uri);
}

bool xoweb_route_on_userap(xoweb_route_t r)
{
    for (size_t i = 0U; i < sizeof k_userap / sizeof k_userap[0]; i++) {
        if (k_userap[i].route == r) {
            return true;
        }
    }
    return false;
}

bool xoweb_route_needs_token(xoweb_route_t r)
{
    return r == XOWEB_ROUTE_CONFIG_PUT || r == XOWEB_ROUTE_CONFIG_COMMIT || r == XOWEB_ROUTE_ADMIN_CONFIG_PUT;
}

bool xoweb_route_has_body(xoweb_route_t r)
{
    return r == XOWEB_ROUTE_CONFIG_PUT || r == XOWEB_ROUTE_ADMIN_CONFIG_PUT || r == XOWEB_ROUTE_USER_PUT ||
           r == XOWEB_ROUTE_WIFI_PUT || r == XOWEB_ROUTE_PORTAL_SETUP;
}

static char lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c | ASCII_CASE_BIT) : c;
}

static bool media_is_json(const char *ct)
{
    if (ct == NULL) {
        return false;
    }
    size_t n = strlen(JSON_TYPE);
    for (size_t i = 0U; i < n; i++) {
        if (ct[i] == '\0' || lower(ct[i]) != JSON_TYPE[i]) {
            return false;
        }
    }
    return ct[n] == '\0' || ct[n] == ';';
}

xoweb_body_err_t xoweb_check_body(xoweb_route_t r, size_t content_len, const char *content_type)
{
    if (!xoweb_route_has_body(r)) {
        return content_len > 0U ? XOWEB_BODY_E_TOO_LARGE : XOWEB_BODY_OK;
    }
    if (content_len == 0U) {
        return XOWEB_BODY_E_EMPTY;
    }
    size_t cap = XOWEB_BODY_MAX;
    if (r == XOWEB_ROUTE_USER_PUT) {
        cap = XOWEB_USER_BODY_MAX;
    } else if (r == XOWEB_ROUTE_WIFI_PUT || r == XOWEB_ROUTE_PORTAL_SETUP) {
        cap = XOWEB_WIFI_PUT_MAX;
    }
    if (content_len > cap) {
        return XOWEB_BODY_E_TOO_LARGE;
    }
    return media_is_json(content_type) ? XOWEB_BODY_OK : XOWEB_BODY_E_MEDIA;
}

int xoweb_http_status(const char *err_name)
{
    if (err_name == NULL) {
        return HTTP_INTERNAL;
    }
    for (size_t i = 0U; i < sizeof k_status / sizeof k_status[0]; i++) {
        if (strcmp(err_name, k_status[i].name) == 0) {
            return k_status[i].status;
        }
    }
    return HTTP_INTERNAL;
}

size_t xoweb_err_body(const char *err_name, char *out, size_t cap)
{
    if (err_name == NULL || out == NULL) {
        return 0U;
    }
    size_t n = 0U;
    while (err_name[n] != '\0') {
        char c = err_name[n];
        if (!((c >= 'A' && c <= 'Z') || c == '_') || n >= ERR_NAME_MAX) {
            return 0U;
        }
        n++;
    }
    size_t pre = strlen(ERR_PREFIX);
    size_t suf = strlen(ERR_SUFFIX);
    size_t total = pre + n + suf;
    if (n == 0U || cap < total + 1U) {
        return 0U;
    }
    memcpy(out, ERR_PREFIX, pre);
    memcpy(out + pre, err_name, n);
    memcpy(out + pre + n, ERR_SUFFIX, suf + 1U);
    return total;
}

bool xoweb_request_on_sta(uint32_t local_ip, uint32_t sta_ip)
{
    return sta_ip != 0U && local_ip == sta_ip;
}

xoweb_table_t xoweb_pick_table(bool on_sta, bool from_ap, bool userap_up, bool portal_up)
{
    if (on_sta) {
        return XOWEB_TABLE_STA;
    }
    if (!from_ap) {
        return XOWEB_TABLE_NONE;
    }
    if (portal_up) {
        return XOWEB_TABLE_PORTAL;
    }
    return userap_up ? XOWEB_TABLE_USERAP : XOWEB_TABLE_NONE;
}

bool xoweb_query_id(const char *uri, char *id, size_t cap)
{
    static const char key[] = "?id=";
    if (uri == NULL || id == NULL || cap == 0U) {
        return false;
    }
    const char *q = strchr(uri, '?');
    if (q == NULL || strncmp(q, key, sizeof key - 1U) != 0) {
        return false;
    }
    const char *v = q + sizeof key - 1U;
    size_t n = 0U;
    while (v[n] != '\0') {
        char c = v[n];
        bool good = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!good || n >= ID_MAX) {
            return false;
        }
        n++;
    }
    if (n == 0U || cap < n + 1U) {
        return false;
    }
    memcpy(id, v, n);
    id[n] = '\0';
    return true;
}

#define ADMIN_ADDR_MAX 64U

static bool admin_text_ok(const char *got, const char *prefix, const char *ip, uint16_t port, bool port_required)
{
    char want[ADMIN_ADDR_MAX];
    const int n = snprintf(want, sizeof want, "%s%s:%u", prefix, ip, (unsigned)port);
    if (n <= 0 || (size_t)n >= sizeof want) {
        return false;
    }
    if (strcmp(got, want) == 0) {
        return true;
    }
    if (port_required) {
        return false;
    }
    const int m = snprintf(want, sizeof want, "%s%s", prefix, ip);
    return m > 0 && (size_t)m < sizeof want && strcmp(got, want) == 0;
}

bool xoweb_admin_host_ok(const char *host, bool origin_present, const char *origin, const char *ap_ip, uint16_t port)
{
    if (host == NULL || ap_ip == NULL || !admin_text_ok(host, "", ap_ip, port, false)) {
        return false;
    }
    return !origin_present || (origin != NULL && admin_text_ok(origin, "http://", ap_ip, port, true));
}

xoweb_admin_gate_t xoweb_admin_gate(bool visible, bool auth_allowed, const char *host, bool origin_present,
                                    const char *origin, const char *ap_ip, uint16_t port)
{
    if (!visible) {
        return XOWEB_ADMIN_UNKNOWN;
    }
    if (!auth_allowed) {
        return XOWEB_ADMIN_BUSY;
    }
    return xoweb_admin_host_ok(host, origin_present, origin, ap_ip, port) ? XOWEB_ADMIN_PROCEED
                                                                          : XOWEB_ADMIN_FORBIDDEN;
}

bool xoweb_admin_counts_as_auth_fail(const char *err_name)
{
    return err_name != NULL && (strcmp(err_name, "E_AUTH") == 0 || strcmp(err_name, "E_NOTOKEN") == 0);
}
