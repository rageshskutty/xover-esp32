/* V2-06 USER-AP host test: route table separation. The user AP server never gets an admin or
 * config route (S4); /api/user needs no token on the station and user AP servers, while config
 * upload and commit still need the token (S6, ADR 0028 decision 4). */
#include <stdio.h>
#include <string.h>
#include "xoweb_req.h"
#include "xouser.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

static int test_user_routes_on_both_servers(void)
{
    CHECK(xoweb_route(XOWEB_M_GET, "/api/user", false) == XOWEB_ROUTE_USER_GET);
    CHECK(xoweb_route(XOWEB_M_PUT, "/api/user", false) == XOWEB_ROUTE_USER_PUT);
    CHECK(xoweb_route_userap(XOWEB_M_GET, "/api/user") == XOWEB_ROUTE_USER_GET);
    CHECK(xoweb_route_userap(XOWEB_M_PUT, "/api/user") == XOWEB_ROUTE_USER_PUT);
    CHECK(xoweb_route_userap(XOWEB_M_GET, "/api/user?x=1") == XOWEB_ROUTE_USER_GET);
    CHECK(xoweb_route_userap(XOWEB_M_GET, "/") == XOWEB_ROUTE_INDEX);
    CHECK(xoweb_route_userap(XOWEB_M_GET, "/api/status") == XOWEB_ROUTE_STATUS);
    /* admin server: no user routes */
    CHECK(xoweb_route(XOWEB_M_GET, "/api/user", true) == XOWEB_ROUTE_UNKNOWN);
    CHECK(xoweb_route(XOWEB_M_PUT, "/api/user", true) == XOWEB_ROUTE_UNKNOWN);
    return 0;
}

static int test_no_token_for_user_routes(void)
{
    CHECK(!xoweb_route_needs_token(XOWEB_ROUTE_USER_GET));
    CHECK(!xoweb_route_needs_token(XOWEB_ROUTE_USER_PUT));
    /* S6: the token routes stay token routes */
    CHECK(xoweb_route_needs_token(XOWEB_ROUTE_CONFIG_PUT));
    CHECK(xoweb_route_needs_token(XOWEB_ROUTE_CONFIG_COMMIT));
    CHECK(xoweb_route_needs_token(XOWEB_ROUTE_ADMIN_CONFIG_PUT));
    return 0;
}

static int test_admin_routes_never_on_user_ap(void)
{
    static const char *const paths[] = {
        "/admin", "/admin/", "/admin/config", "/api/config", "/api/config/commit", "/api/response",
        "/api/response?id=left", "/api/admin", "/config", "/api/user/", "/api/users", "/api", "//", "" };
    static const xoweb_method_t methods[] = { XOWEB_M_GET, XOWEB_M_PUT, XOWEB_M_POST, XOWEB_M_OTHER };
    for (size_t p = 0U; p < sizeof paths / sizeof paths[0]; p++) {
        for (size_t m = 0U; m < sizeof methods / sizeof methods[0]; m++) {
            CHECK(xoweb_route_userap(methods[m], paths[p]) == XOWEB_ROUTE_UNKNOWN);
        }
    }
    CHECK(xoweb_route_userap(XOWEB_M_POST, "/api/user") == XOWEB_ROUTE_UNKNOWN);
    CHECK(xoweb_route_userap(XOWEB_M_PUT, "/") == XOWEB_ROUTE_UNKNOWN);
    CHECK(xoweb_route_userap(XOWEB_M_PUT, "/api/status") == XOWEB_ROUTE_UNKNOWN);
    CHECK(xoweb_route_userap(XOWEB_M_GET, NULL) == XOWEB_ROUTE_UNKNOWN);
    /* the admin and main servers keep their own tables (no user AP route leaks into them) */
    CHECK(xoweb_route(XOWEB_M_GET, "/admin", false) == XOWEB_ROUTE_UNKNOWN);
    CHECK(xoweb_route(XOWEB_M_PUT, "/admin/config", false) == XOWEB_ROUTE_UNKNOWN);
    return 0;
}

static int test_allowed_on_user_ap_predicate(void)
{
    /* every route id: only index, status and the two user routes may be served on the user AP */
    for (int r = (int)XOWEB_ROUTE_UNKNOWN; r <= (int)XOWEB_ROUTE_PORTAL_SETUP; r++) {
        const xoweb_route_t id = (xoweb_route_t)r;
        const bool want = id == XOWEB_ROUTE_INDEX || id == XOWEB_ROUTE_STATUS || id == XOWEB_ROUTE_USER_GET ||
                          id == XOWEB_ROUTE_USER_PUT || id == XOWEB_ROUTE_MANIFEST || id == XOWEB_ROUTE_ICON ||
                          id == XOWEB_ROUTE_WIFI_GET || id == XOWEB_ROUTE_WIFI_PUT;
        CHECK(xoweb_route_on_userap(id) == want);
    }
    CHECK(!xoweb_route_on_userap(XOWEB_ROUTE_ADMIN_PAGE));
    CHECK(!xoweb_route_on_userap(XOWEB_ROUTE_ADMIN_CONFIG_PUT));
    CHECK(!xoweb_route_on_userap(XOWEB_ROUTE_CONFIG_PUT));
    CHECK(!xoweb_route_on_userap(XOWEB_ROUTE_CONFIG_COMMIT));
    CHECK(!xoweb_route_on_userap(XOWEB_ROUTE_CONFIG_GET));
    return 0;
}

/* V2-09b: the app manifest and icon are GET-only page assets on the station and user AP servers. */
static int test_app_assets(void)
{
    CHECK(xoweb_route(XOWEB_M_GET, "/manifest.json", false) == XOWEB_ROUTE_MANIFEST);
    CHECK(xoweb_route(XOWEB_M_GET, "/icon.png", false) == XOWEB_ROUTE_ICON);
    CHECK(xoweb_route_userap(XOWEB_M_GET, "/manifest.json") == XOWEB_ROUTE_MANIFEST);
    CHECK(xoweb_route_userap(XOWEB_M_GET, "/icon.png") == XOWEB_ROUTE_ICON);
    CHECK(!xoweb_route_needs_token(XOWEB_ROUTE_MANIFEST) && !xoweb_route_needs_token(XOWEB_ROUTE_ICON));
    CHECK(!xoweb_route_has_body(XOWEB_ROUTE_MANIFEST) && !xoweb_route_has_body(XOWEB_ROUTE_ICON));
    CHECK(xoweb_route_userap(XOWEB_M_PUT, "/manifest.json") == XOWEB_ROUTE_UNKNOWN);
    CHECK(xoweb_route_userap(XOWEB_M_POST, "/icon.png") == XOWEB_ROUTE_UNKNOWN);
    CHECK(xoweb_route(XOWEB_M_PUT, "/icon.png", false) == XOWEB_ROUTE_UNKNOWN);
    CHECK(xoweb_route_userap(XOWEB_M_GET, "/icon.png/../api/config") == XOWEB_ROUTE_UNKNOWN);
    /* the admin server keeps its own table */
    CHECK(xoweb_route(XOWEB_M_GET, "/manifest.json", true) == XOWEB_ROUTE_UNKNOWN);
    CHECK(xoweb_route(XOWEB_M_GET, "/icon.png", true) == XOWEB_ROUTE_UNKNOWN);
    return 0;
}

static int test_user_put_body_bounds(void)
{
    const xoweb_route_t p = XOWEB_ROUTE_USER_PUT;
    CHECK(xoweb_route_has_body(p) && !xoweb_route_has_body(XOWEB_ROUTE_USER_GET));
    CHECK(xoweb_check_body(p, 1U, "application/json") == XOWEB_BODY_OK);
    CHECK(xoweb_check_body(p, 640U, "application/json") == XOWEB_BODY_OK);
    CHECK(xoweb_check_body(p, 641U, "application/json") == XOWEB_BODY_E_TOO_LARGE);   /* S6: still bounded */
    CHECK(XOWEB_USER_BODY_MAX == XOUSER_BODY_MAX);   /* the route cap and the parser cap agree */
    CHECK(xoweb_check_body(p, 0U, "application/json") == XOWEB_BODY_E_EMPTY);
    CHECK(xoweb_check_body(p, 10U, "text/plain") == XOWEB_BODY_E_MEDIA);
    CHECK(xoweb_check_body(XOWEB_ROUTE_USER_GET, 1U, NULL) == XOWEB_BODY_E_TOO_LARGE);
    CHECK(xoweb_check_body(XOWEB_ROUTE_USER_GET, 0U, NULL) == XOWEB_BODY_OK);
    /* the config document limit is unchanged */
    CHECK(xoweb_check_body(XOWEB_ROUTE_CONFIG_PUT, 32768U, "application/json") == XOWEB_BODY_OK);
    return 0;
}

/* V2-12 (ADR 0033): Wi-Fi setup is on the user AP table only. The station and admin tables never serve it,
 * it needs no upload token (the setup code is checked instead) and its body is capped at 512 bytes. */
static int test_wifi_routes(void)
{
    CHECK(xoweb_route_userap(XOWEB_M_GET, "/api/wifi") == XOWEB_ROUTE_WIFI_GET);
    CHECK(xoweb_route_userap(XOWEB_M_PUT, "/api/wifi") == XOWEB_ROUTE_WIFI_PUT);
    CHECK(xoweb_route_userap(XOWEB_M_POST, "/api/wifi") == XOWEB_ROUTE_UNKNOWN);
    CHECK(xoweb_route_userap(XOWEB_M_PUT, "/api/wifi/") == XOWEB_ROUTE_UNKNOWN);
    CHECK(xoweb_route(XOWEB_M_GET, "/api/wifi", false) == XOWEB_ROUTE_UNKNOWN);
    CHECK(xoweb_route(XOWEB_M_PUT, "/api/wifi", false) == XOWEB_ROUTE_UNKNOWN);
    CHECK(xoweb_route(XOWEB_M_PUT, "/api/wifi", true) == XOWEB_ROUTE_UNKNOWN);
    CHECK(!xoweb_route_needs_token(XOWEB_ROUTE_WIFI_PUT));
    CHECK(xoweb_route_has_body(XOWEB_ROUTE_WIFI_PUT) && !xoweb_route_has_body(XOWEB_ROUTE_WIFI_GET));
    CHECK(xoweb_check_body(XOWEB_ROUTE_WIFI_PUT, 512U, "application/json") == XOWEB_BODY_OK);
    CHECK(xoweb_check_body(XOWEB_ROUTE_WIFI_PUT, 513U, "application/json") == XOWEB_BODY_E_TOO_LARGE);
    CHECK(xoweb_check_body(XOWEB_ROUTE_WIFI_PUT, 0U, "application/json") == XOWEB_BODY_E_EMPTY);
    CHECK(xoweb_check_body(XOWEB_ROUTE_WIFI_PUT, 10U, "text/plain") == XOWEB_BODY_E_MEDIA);
    CHECK(xoweb_check_body(XOWEB_ROUTE_WIFI_GET, 1U, NULL) == XOWEB_BODY_E_TOO_LARGE);
    return 0;
}

/* One server on port 80 (ADR 0028 amendment): the station table only for the station interface, the
 * user AP table only for clients of the soft-AP while the user AP is up. While the admin window owns
 * the soft-AP (user AP down), its clients get nothing on port 80. */
static int test_port80_table_choice(void)
{
    CHECK(xoweb_pick_table(true, false, false, false) == XOWEB_TABLE_STA);
    CHECK(xoweb_pick_table(true, false, true, false) == XOWEB_TABLE_STA);
    CHECK(xoweb_pick_table(false, true, true, false) == XOWEB_TABLE_USERAP);
    CHECK(xoweb_pick_table(false, true, false, false) == XOWEB_TABLE_NONE);  /* admin AP clients */
    CHECK(xoweb_pick_table(false, false, true, false) == XOWEB_TABLE_NONE);
    CHECK(xoweb_pick_table(false, false, false, false) == XOWEB_TABLE_NONE);
    /* ADR 0034: setup clients get the setup table only; the station keeps its own table */
    CHECK(xoweb_pick_table(false, true, false, true) == XOWEB_TABLE_PORTAL);
    CHECK(xoweb_pick_table(false, true, true, true) == XOWEB_TABLE_PORTAL);
    CHECK(xoweb_pick_table(true, false, false, true) == XOWEB_TABLE_STA);
    CHECK(xoweb_pick_table(false, false, false, true) == XOWEB_TABLE_NONE);
    return 0;
}

/* V2-13 (ADR 0034): the open setup network serves its page, the scan list and the save route, nothing
 * else. No configuration, user, Wi-Fi (code-protected) or admin route is reachable from it, and the
 * setup routes are on no other table. */
static int test_portal_routes(void)
{
    CHECK(xoweb_route_portal(XOWEB_M_GET, "/") == XOWEB_ROUTE_PORTAL_PAGE);
    CHECK(xoweb_route_portal(XOWEB_M_GET, "/?x=1") == XOWEB_ROUTE_PORTAL_PAGE);
    CHECK(xoweb_route_portal(XOWEB_M_GET, "/api/scan") == XOWEB_ROUTE_PORTAL_SCAN);
    CHECK(xoweb_route_portal(XOWEB_M_PUT, "/api/setup") == XOWEB_ROUTE_PORTAL_SETUP);
    static const char *const others[] = {"/api/config", "/api/config/commit", "/api/user", "/api/wifi",
                                         "/api/status", "/api/response", "/admin", "/admin/config",
                                         "/generate_204", "/hotspot-detect.html", "/api/setup/", "/api/scanx"};
    static const xoweb_method_t methods[] = {XOWEB_M_GET, XOWEB_M_PUT, XOWEB_M_POST, XOWEB_M_OTHER};
    for (size_t p = 0U; p < sizeof others / sizeof others[0]; p++) {
        for (size_t m = 0U; m < sizeof methods / sizeof methods[0]; m++) {
            CHECK(xoweb_route_portal(methods[m], others[p]) == XOWEB_ROUTE_UNKNOWN);
        }
    }
    CHECK(xoweb_route_portal(XOWEB_M_POST, "/api/setup") == XOWEB_ROUTE_UNKNOWN);
    CHECK(xoweb_route_portal(XOWEB_M_GET, "/api/setup") == XOWEB_ROUTE_UNKNOWN);
    CHECK(xoweb_route_portal(XOWEB_M_PUT, "/") == XOWEB_ROUTE_UNKNOWN);
    CHECK(xoweb_route_portal(XOWEB_M_GET, NULL) == XOWEB_ROUTE_UNKNOWN);
    /* not on the station, admin or user AP tables */
    CHECK(xoweb_route(XOWEB_M_PUT, "/api/setup", false) == XOWEB_ROUTE_UNKNOWN);
    CHECK(xoweb_route(XOWEB_M_PUT, "/api/setup", true) == XOWEB_ROUTE_UNKNOWN);
    CHECK(xoweb_route_userap(XOWEB_M_PUT, "/api/setup") == XOWEB_ROUTE_UNKNOWN);
    CHECK(xoweb_route_userap(XOWEB_M_GET, "/api/scan") == XOWEB_ROUTE_UNKNOWN);
    CHECK(!xoweb_route_on_userap(XOWEB_ROUTE_PORTAL_SETUP));
    /* no token, 512-byte JSON body */
    CHECK(!xoweb_route_needs_token(XOWEB_ROUTE_PORTAL_SETUP));
    CHECK(xoweb_route_has_body(XOWEB_ROUTE_PORTAL_SETUP) && !xoweb_route_has_body(XOWEB_ROUTE_PORTAL_SCAN));
    CHECK(xoweb_check_body(XOWEB_ROUTE_PORTAL_SETUP, 512U, "application/json") == XOWEB_BODY_OK);
    CHECK(xoweb_check_body(XOWEB_ROUTE_PORTAL_SETUP, 513U, "application/json") == XOWEB_BODY_E_TOO_LARGE);
    CHECK(xoweb_check_body(XOWEB_ROUTE_PORTAL_SETUP, 0U, "application/json") == XOWEB_BODY_E_EMPTY);
    CHECK(xoweb_check_body(XOWEB_ROUTE_PORTAL_SETUP, 10U, "text/plain") == XOWEB_BODY_E_MEDIA);
    CHECK(xoweb_check_body(XOWEB_ROUTE_PORTAL_SCAN, 1U, NULL) == XOWEB_BODY_E_TOO_LARGE);
    return 0;
}

int main(void)
{
    if (test_user_routes_on_both_servers() || test_no_token_for_user_routes() ||
        test_admin_routes_never_on_user_ap() || test_allowed_on_user_ap_predicate() ||
        test_user_put_body_bounds() || test_port80_table_choice() || test_app_assets() || test_wifi_routes() ||
        test_portal_routes()) {
        return 1;
    }
    printf("PASS: test_route_userap\n");
    return 0;
}
