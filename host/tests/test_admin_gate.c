#include "xoweb_req.h"

#include <stdio.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

#define IP "192.168.4.1"
#define PORT 8080U

static xoweb_admin_gate_t gate(bool vis, bool allowed, const char *host, bool op, const char *origin)
{
    return xoweb_admin_gate(vis, allowed, host, op, origin, IP, PORT);
}

int main(void)
{
    /* Host: the AP address, with or without the admin port. */
    CHECK(xoweb_admin_host_ok(IP, false, NULL, IP, PORT));
    CHECK(xoweb_admin_host_ok(IP ":8080", false, NULL, IP, PORT));
    CHECK(!xoweb_admin_host_ok("evil.example", false, NULL, IP, PORT));
    CHECK(!xoweb_admin_host_ok("192.168.4.2", false, NULL, IP, PORT));
    CHECK(!xoweb_admin_host_ok(IP ":80", false, NULL, IP, PORT));
    CHECK(!xoweb_admin_host_ok(IP ".evil.example", false, NULL, IP, PORT));
    CHECK(!xoweb_admin_host_ok("", false, NULL, IP, PORT));
    /* Truncated or missing Host header arrives as NULL. */
    CHECK(!xoweb_admin_host_ok(NULL, false, NULL, IP, PORT));
    CHECK(!xoweb_admin_host_ok("192.168.4", false, NULL, IP, PORT));
    /* Origin: absent is fine; present must be exactly http://<ip>:<port>. */
    CHECK(xoweb_admin_host_ok(IP, true, "http://" IP ":8080", IP, PORT));
    CHECK(!xoweb_admin_host_ok(IP, true, "http://evil.example", IP, PORT));
    CHECK(!xoweb_admin_host_ok(IP, true, "https://" IP ":8080", IP, PORT));
    CHECK(!xoweb_admin_host_ok(IP, true, "http://" IP, IP, PORT));
    CHECK(!xoweb_admin_host_ok(IP, true, "null", IP, PORT));
    CHECK(!xoweb_admin_host_ok(IP, true, NULL, IP, PORT)); /* truncated Origin */
    CHECK(!xoweb_admin_host_ok(IP, false, NULL, NULL, PORT));

    /* Gate order: hidden, then rate limit, then Host/Origin. */
    CHECK(gate(true, true, IP, false, NULL) == XOWEB_ADMIN_PROCEED);
    CHECK(gate(false, true, IP, false, NULL) == XOWEB_ADMIN_UNKNOWN);
    CHECK(gate(false, false, "evil", false, NULL) == XOWEB_ADMIN_UNKNOWN);
    CHECK(gate(true, false, IP, false, NULL) == XOWEB_ADMIN_BUSY);
    CHECK(gate(true, false, "evil", false, NULL) == XOWEB_ADMIN_BUSY);
    CHECK(gate(true, true, "evil.example", false, NULL) == XOWEB_ADMIN_FORBIDDEN);
    CHECK(gate(true, true, IP, true, "http://evil.example") == XOWEB_ADMIN_FORBIDDEN);
    CHECK(gate(true, true, NULL, false, NULL) == XOWEB_ADMIN_FORBIDDEN);
    CHECK(gate(true, true, IP, true, NULL) == XOWEB_ADMIN_FORBIDDEN);

    /* Token outcome accounting: only a bad or missing token is an authentication failure. */
    CHECK(xoweb_admin_counts_as_auth_fail("E_AUTH"));
    CHECK(xoweb_admin_counts_as_auth_fail("E_NOTOKEN"));
    CHECK(!xoweb_admin_counts_as_auth_fail("E_BUSY"));
    CHECK(!xoweb_admin_counts_as_auth_fail("E_PROTECT"));
    CHECK(!xoweb_admin_counts_as_auth_fail("OK"));
    CHECK(!xoweb_admin_counts_as_auth_fail(NULL));

    printf("PASS: test_admin_gate\n");
    return 0;
}
