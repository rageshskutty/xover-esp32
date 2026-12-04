#pragma once
/* Pure request helpers of the xoweb servers (ADR 0023 D8). No ESP-IDF include. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define XOWEB_BODY_MAX 32768U
#define XOWEB_USER_BODY_MAX 640U /* PUT /api/user (ADR 0028 decision 4, X3); a full EQ fits (ADR 0038) */
#define XOWEB_WIFI_PUT_MAX 512U  /* PUT /api/wifi (ADR 0033, X3); equals XOWEB_WIFI_BODY_MAX */

typedef enum { XOWEB_M_GET = 0, XOWEB_M_PUT, XOWEB_M_POST, XOWEB_M_OTHER } xoweb_method_t;
typedef enum { XOWEB_ROUTE_UNKNOWN = 0, XOWEB_ROUTE_INDEX, XOWEB_ROUTE_STATUS, XOWEB_ROUTE_CONFIG_GET,
               XOWEB_ROUTE_CONFIG_PUT, XOWEB_ROUTE_CONFIG_COMMIT, XOWEB_ROUTE_RESPONSE,
               XOWEB_ROUTE_ADMIN_PAGE, XOWEB_ROUTE_ADMIN_CONFIG_PUT, XOWEB_ROUTE_USER_GET,
               XOWEB_ROUTE_USER_PUT, XOWEB_ROUTE_MANIFEST, XOWEB_ROUTE_ICON,
               XOWEB_ROUTE_WIFI_GET, XOWEB_ROUTE_WIFI_PUT, XOWEB_ROUTE_PORTAL_PAGE, XOWEB_ROUTE_PORTAL_SCAN,
               XOWEB_ROUTE_PORTAL_SETUP } xoweb_route_t;
typedef enum { XOWEB_BODY_OK = 0, XOWEB_BODY_E_TOO_LARGE, XOWEB_BODY_E_MEDIA, XOWEB_BODY_E_EMPTY } xoweb_body_err_t;

/* Path compare ignores everything from the first '?'. NULL uri -> UNKNOWN. */
xoweb_route_t xoweb_route(xoweb_method_t m, const char *uri, bool admin_server);
/* User AP server table (V2-06): index, status, /api/user, the home-screen app files (V2-09b: manifest,
 * icon) and the Wi-Fi setup routes (V2-12: GET/PUT /api/wifi, user AP only). Admin and config routes are
 * never in it. */
xoweb_route_t xoweb_route_userap(xoweb_method_t m, const char *uri);
bool xoweb_route_on_userap(xoweb_route_t r); /* INDEX, STATUS, USER_GET, USER_PUT, MANIFEST, ICON, WIFI_GET, WIFI_PUT */
/* Setup network table (V2-13, ADR 0034): GET / (PORTAL_PAGE), GET /api/scan (PORTAL_SCAN), PUT /api/setup
 * (PORTAL_SETUP); anything else UNKNOWN (the glue answers a GET with a 302 to the page). No other route,
 * so a setup client never reaches the configuration, /api/user, /api/wifi or the admin routes. */
xoweb_route_t xoweb_route_portal(xoweb_method_t m, const char *uri);
bool xoweb_route_needs_token(xoweb_route_t r); /* CONFIG_PUT, CONFIG_COMMIT, ADMIN_CONFIG_PUT; the user routes need none */
bool xoweb_route_has_body(xoweb_route_t r);    /* CONFIG_PUT, ADMIN_CONFIG_PUT, USER_PUT, WIFI_PUT, PORTAL_SETUP */
/* Body routes: content_len 0 -> E_EMPTY, > 32768 (USER_PUT: > 256, WIFI_PUT and PORTAL_SETUP: > 512) -> E_TOO_LARGE, content_type not
 * "application/json" (case-insensitive, optional ";..." suffix, NULL counts as wrong) -> E_MEDIA.
 * Non-body routes: content_len > 0 -> E_TOO_LARGE, type ignored. */
xoweb_body_err_t xoweb_check_body(xoweb_route_t r, size_t content_len, const char *content_type);
/* ADR 0023 D8 map; unknown names -> 500. "E_NONE" -> 404. */
int xoweb_http_status(const char *err_name);
/* Writes {"err":"<name>"} NUL terminated; returns length or 0 if cap too small / name not [A-Z_] 1..31. */
size_t xoweb_err_body(const char *err_name, char *out, size_t cap);
bool xoweb_request_on_sta(uint32_t local_ip, uint32_t sta_ip); /* sta_ip != 0 && local == sta */
/* Port 80 serves both interfaces (ADR 0028 amendment): which route table a request may use. */
typedef enum { XOWEB_TABLE_NONE = 0, XOWEB_TABLE_STA, XOWEB_TABLE_USERAP, XOWEB_TABLE_PORTAL } xoweb_table_t;
/* on_sta -> STA; else a soft-AP client while the setup network is up -> PORTAL (ADR 0034), while the
 * user AP is up -> USERAP; else NONE (admin AP clients too). */
xoweb_table_t xoweb_pick_table(bool on_sta, bool from_ap, bool userap_up, bool portal_up);
/* "?id=<[A-Za-z0-9_-]{1,31}>" with no other parameter -> true and id copied (NUL). */
bool xoweb_query_id(const char *uri, char *id, size_t cap);

/* Admin server gate (ADR 0014 P3, ADR 0023 D7), pure. host or origin NULL means the header was
 * missing, unreadable or truncated. ap_ip is the dotted text of the AP address. */
typedef enum { XOWEB_ADMIN_PROCEED = 0, XOWEB_ADMIN_UNKNOWN, XOWEB_ADMIN_BUSY, XOWEB_ADMIN_FORBIDDEN } xoweb_admin_gate_t;
/* Host equals ap_ip or ap_ip:port; if origin_present, origin equals http://ap_ip:port exactly. */
bool xoweb_admin_host_ok(const char *host, bool origin_present, const char *origin, const char *ap_ip, uint16_t port);
/* Order: not visible (window closed, wrong interface) -> UNKNOWN (404); rate limit -> BUSY (409);
 * Host/Origin -> FORBIDDEN (403, E_AUTH); else PROCEED (token check next). */
xoweb_admin_gate_t xoweb_admin_gate(bool visible, bool auth_allowed, const char *host, bool origin_present,
                                    const char *origin, const char *ap_ip, uint16_t port);
/* True for a bad or missing token (E_AUTH, E_NOTOKEN): these count against the window. E_BUSY does not. */
bool xoweb_admin_counts_as_auth_fail(const char *err_name);
