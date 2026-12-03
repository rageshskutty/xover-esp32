#pragma once
/* Pure request helpers of the xoweb servers (ADR 0023 D8). No ESP-IDF include. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define XOWEB_BODY_MAX 32768U

typedef enum { XOWEB_M_GET = 0, XOWEB_M_PUT, XOWEB_M_POST, XOWEB_M_OTHER } xoweb_method_t;
typedef enum { XOWEB_ROUTE_UNKNOWN = 0, XOWEB_ROUTE_INDEX, XOWEB_ROUTE_STATUS, XOWEB_ROUTE_CONFIG_GET,
               XOWEB_ROUTE_CONFIG_PUT, XOWEB_ROUTE_CONFIG_COMMIT, XOWEB_ROUTE_RESPONSE,
               XOWEB_ROUTE_ADMIN_PAGE, XOWEB_ROUTE_ADMIN_CONFIG_PUT } xoweb_route_t;
typedef enum { XOWEB_BODY_OK = 0, XOWEB_BODY_E_TOO_LARGE, XOWEB_BODY_E_MEDIA, XOWEB_BODY_E_EMPTY } xoweb_body_err_t;

/* Path compare ignores everything from the first '?'. NULL uri -> UNKNOWN. */
xoweb_route_t xoweb_route(xoweb_method_t m, const char *uri, bool admin_server);
bool xoweb_route_needs_token(xoweb_route_t r); /* CONFIG_PUT, CONFIG_COMMIT, ADMIN_CONFIG_PUT */
bool xoweb_route_has_body(xoweb_route_t r);    /* CONFIG_PUT, ADMIN_CONFIG_PUT */
/* Body routes: content_len 0 -> E_EMPTY, > 32768 -> E_TOO_LARGE, content_type not
 * "application/json" (case-insensitive, optional ";..." suffix, NULL counts as wrong) -> E_MEDIA.
 * Non-body routes: content_len > 0 -> E_TOO_LARGE, type ignored. */
xoweb_body_err_t xoweb_check_body(xoweb_route_t r, size_t content_len, const char *content_type);
/* ADR 0023 D8 map; unknown names -> 500. "E_NONE" -> 404. */
int xoweb_http_status(const char *err_name);
/* Writes {"err":"<name>"} NUL terminated; returns length or 0 if cap too small / name not [A-Z_] 1..31. */
size_t xoweb_err_body(const char *err_name, char *out, size_t cap);
bool xoweb_request_on_sta(uint32_t local_ip, uint32_t sta_ip); /* sta_ip != 0 && local == sta */
/* "?id=<[A-Za-z0-9_-]{1,31}>" with no other parameter -> true and id copied (NUL). */
bool xoweb_query_id(const char *uri, char *id, size_t cap);
