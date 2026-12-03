#include "xoweb_req.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

static int routes(void)
{
    CHECK(xoweb_route(XOWEB_M_GET, "/", false) == XOWEB_ROUTE_INDEX);
    CHECK(xoweb_route(XOWEB_M_GET, "/api/status", false) == XOWEB_ROUTE_STATUS);
    CHECK(xoweb_route(XOWEB_M_GET, "/api/config", false) == XOWEB_ROUTE_CONFIG_GET);
    CHECK(xoweb_route(XOWEB_M_PUT, "/api/config", false) == XOWEB_ROUTE_CONFIG_PUT);
    CHECK(xoweb_route(XOWEB_M_POST, "/api/config/commit", false) == XOWEB_ROUTE_CONFIG_COMMIT);
    CHECK(xoweb_route(XOWEB_M_GET, "/api/response", false) == XOWEB_ROUTE_RESPONSE);
    CHECK(xoweb_route(XOWEB_M_GET, "/api/response?id=left", false) == XOWEB_ROUTE_RESPONSE);
    CHECK(xoweb_route(XOWEB_M_GET, "/", true) == XOWEB_ROUTE_ADMIN_PAGE);
    CHECK(xoweb_route(XOWEB_M_GET, "/admin", true) == XOWEB_ROUTE_ADMIN_PAGE);
    CHECK(xoweb_route(XOWEB_M_PUT, "/admin/config", true) == XOWEB_ROUTE_ADMIN_CONFIG_PUT);
    CHECK(xoweb_route(XOWEB_M_GET, "/api/config?x=1", false) == XOWEB_ROUTE_CONFIG_GET);
    CHECK(xoweb_route(XOWEB_M_GET, "/api/config/", false) == XOWEB_ROUTE_UNKNOWN);
    CHECK(xoweb_route(XOWEB_M_OTHER, "/api/config", false) == XOWEB_ROUTE_UNKNOWN);
    CHECK(xoweb_route(XOWEB_M_GET, NULL, false) == XOWEB_ROUTE_UNKNOWN);
    CHECK(xoweb_route(XOWEB_M_POST, "/api/config", false) == XOWEB_ROUTE_UNKNOWN);
    CHECK(xoweb_route(XOWEB_M_GET, "/admin", false) == XOWEB_ROUTE_UNKNOWN);
    CHECK(xoweb_route(XOWEB_M_PUT, "/admin/config", false) == XOWEB_ROUTE_UNKNOWN);
    CHECK(xoweb_route(XOWEB_M_GET, "/api/status", true) == XOWEB_ROUTE_UNKNOWN);
    CHECK(xoweb_route(XOWEB_M_PUT, "/api/config", true) == XOWEB_ROUTE_UNKNOWN);
    CHECK(xoweb_route_needs_token(XOWEB_ROUTE_CONFIG_PUT));
    CHECK(xoweb_route_needs_token(XOWEB_ROUTE_CONFIG_COMMIT));
    CHECK(xoweb_route_needs_token(XOWEB_ROUTE_ADMIN_CONFIG_PUT));
    CHECK(!xoweb_route_needs_token(XOWEB_ROUTE_CONFIG_GET));
    CHECK(xoweb_route_has_body(XOWEB_ROUTE_CONFIG_PUT));
    CHECK(xoweb_route_has_body(XOWEB_ROUTE_ADMIN_CONFIG_PUT));
    CHECK(!xoweb_route_has_body(XOWEB_ROUTE_CONFIG_COMMIT));
    return 0;
}

static int bodies(void)
{
    const xoweb_route_t p = XOWEB_ROUTE_CONFIG_PUT;
    CHECK(xoweb_check_body(p, 1U, "application/json") == XOWEB_BODY_OK);
    CHECK(xoweb_check_body(p, 1U, "Application/JSON; charset=utf-8") == XOWEB_BODY_OK);
    CHECK(xoweb_check_body(p, 1U, "text/plain") == XOWEB_BODY_E_MEDIA);
    CHECK(xoweb_check_body(p, 1U, "application/jsonx") == XOWEB_BODY_E_MEDIA);
    CHECK(xoweb_check_body(p, 1U, NULL) == XOWEB_BODY_E_MEDIA);
    CHECK(xoweb_check_body(p, 0U, "application/json") == XOWEB_BODY_E_EMPTY);
    CHECK(xoweb_check_body(p, 32768U, "application/json") == XOWEB_BODY_OK);
    CHECK(xoweb_check_body(p, 32769U, "application/json") == XOWEB_BODY_E_TOO_LARGE);
    CHECK(xoweb_check_body(p, SIZE_MAX, "application/json") == XOWEB_BODY_E_TOO_LARGE);
    CHECK(xoweb_check_body(XOWEB_ROUTE_ADMIN_CONFIG_PUT, 32769U, "application/json") == XOWEB_BODY_E_TOO_LARGE);
    CHECK(xoweb_check_body(XOWEB_ROUTE_CONFIG_COMMIT, 1U, "x") == XOWEB_BODY_E_TOO_LARGE);
    CHECK(xoweb_check_body(XOWEB_ROUTE_CONFIG_COMMIT, 0U, NULL) == XOWEB_BODY_OK);
    return 0;
}

static int statuses(void)
{
    static const struct { const char *n; int s; } t[] = {
        {"E_SCHEMA", 400}, {"E_RESOURCE", 400}, {"E_RANGE", 400}, {"E_UNSTABLE", 400},
        {"E_PROTECT", 422}, {"E_PROTECT_LOCKED", 423}, {"E_UNPROVISIONED", 409}, {"E_BUSY", 409},
        {"E_AUTH", 401}, {"E_NOTOKEN", 401}, {"E_FAULT", 503}, {"E_TOO_LARGE", 413},
        {"E_MEDIA", 415}, {"E_EMPTY", 400}, {"E_NOMEM", 500}, {"E_IO", 500}, {"E_NONE", 404},
        {"E_WHAT", 500}, {"", 500},
    };
    for (size_t i = 0U; i < sizeof t / sizeof t[0]; i++) {
        CHECK(xoweb_http_status(t[i].n) == t[i].s);
    }
    CHECK(xoweb_http_status(NULL) == 500);
    return 0;
}

static int err_bodies(void)
{
    char b[64];
    CHECK(xoweb_err_body("E_AUTH", b, sizeof b) == 15U);
    CHECK(strcmp(b, "{\"err\":\"E_AUTH\"}") == 0);
    CHECK(xoweb_err_body("e_auth", b, sizeof b) == 0U);
    CHECK(xoweb_err_body("", b, sizeof b) == 0U);
    CHECK(xoweb_err_body("E_AUTH", b, 15U) == 0U);
    CHECK(xoweb_err_body("E_AUTH", b, 16U) == 15U);
    CHECK(xoweb_err_body(NULL, b, sizeof b) == 0U);
    return 0;
}

static int misc(void)
{
    char id[32];
    CHECK(xoweb_request_on_sta(0x0A000002U, 0x0A000002U));
    CHECK(!xoweb_request_on_sta(0x0A000002U, 0U));
    CHECK(!xoweb_request_on_sta(0U, 0U));
    CHECK(!xoweb_request_on_sta(0x0A000003U, 0x0A000002U));
    CHECK(xoweb_query_id("/api/response?id=left_woofer", id, sizeof id));
    CHECK(strcmp(id, "left_woofer") == 0);
    CHECK(!xoweb_query_id("/api/response?id=", id, sizeof id));
    CHECK(!xoweb_query_id("/api/response?id=a&b=1", id, sizeof id));
    CHECK(!xoweb_query_id("/api/response", id, sizeof id));
    CHECK(!xoweb_query_id("/api/response?id=aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", id, sizeof id));
    CHECK(xoweb_query_id("/api/response?id=aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", id, sizeof id));
    CHECK(!xoweb_query_id("/api/response?id=a.b", id, sizeof id));
    CHECK(!xoweb_query_id("/api/response?id=abc", id, 3U));
    return 0;
}

int main(void)
{
    if (routes() != 0 || bodies() != 0 || statuses() != 0 || err_bodies() != 0 || misc() != 0) {
        return 1;
    }
    puts("PASS: request bounds");
    return 0;
}
