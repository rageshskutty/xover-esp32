/* V2-12 WIFI-WEB host test: the request check behind PUT /api/wifi (ADR 0033). A body that breaks any
 * rule is rejected before anything is stored (S6): unknown or missing keys, wrong types, lengths out of
 * range, a wrong setup code, and too many wrong codes. */
#include <stdio.h>
#include <string.h>
#include "xoweb_wifi.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

#define CODE "ABCDEFGH23"

static int test_valid_body(void)
{
    xoweb_wifi_req_t r;
    CHECK(xoweb_wifi_parse("{\"ssid\":\"Home Net\",\"pass\":\"secret123\",\"code\":\"" CODE "\"}", &r) == XOWEB_WIFI_OK);
    CHECK(strcmp(r.ssid, "Home Net") == 0);
    CHECK(strcmp(r.pass, "secret123") == 0);
    CHECK(strcmp(r.code, CODE) == 0);
    /* key order is free; an open network has an empty password */
    CHECK(xoweb_wifi_parse("{\"code\":\"" CODE "\",\"pass\":\"\",\"ssid\":\"Cafe\"}", &r) == XOWEB_WIFI_OK);
    CHECK(r.pass[0] == '\0');
    /* JSON escapes are decoded before the length checks */
    CHECK(xoweb_wifi_parse("{\"ssid\":\"a\\\"b\",\"pass\":\"\",\"code\":\"" CODE "\"}", &r) == XOWEB_WIFI_OK);
    CHECK(strcmp(r.ssid, "a\"b") == 0);
    xoweb_wifi_req_wipe(&r);
    CHECK(r.pass[0] == '\0' && r.ssid[0] == '\0' && r.code[0] == '\0');
    return 0;
}

static int test_lengths(void)
{
    xoweb_wifi_req_t r;
    char body[XOWEB_WIFI_BODY_MAX * 2U];
    char s[80];
    /* ssid 32 ok, 33 rejected, empty rejected */
    (void)memset(s, 'x', sizeof s);
    s[32] = '\0';
    (void)snprintf(body, sizeof body, "{\"ssid\":\"%s\",\"pass\":\"\",\"code\":\"" CODE "\"}", s);
    CHECK(xoweb_wifi_parse(body, &r) == XOWEB_WIFI_OK);
    s[32] = 'x';
    s[33] = '\0';
    (void)snprintf(body, sizeof body, "{\"ssid\":\"%s\",\"pass\":\"\",\"code\":\"" CODE "\"}", s);
    CHECK(xoweb_wifi_parse(body, &r) == XOWEB_WIFI_E_SCHEMA);
    CHECK(xoweb_wifi_parse("{\"ssid\":\"\",\"pass\":\"\",\"code\":\"" CODE "\"}", &r) == XOWEB_WIFI_E_SCHEMA);
    /* password: empty or 8..64 */
    CHECK(xoweb_wifi_parse("{\"ssid\":\"a\",\"pass\":\"1234567\",\"code\":\"" CODE "\"}", &r) == XOWEB_WIFI_E_SCHEMA);
    CHECK(xoweb_wifi_parse("{\"ssid\":\"a\",\"pass\":\"12345678\",\"code\":\"" CODE "\"}", &r) == XOWEB_WIFI_OK);
    (void)memset(s, 'p', sizeof s);
    s[64] = '\0';
    (void)snprintf(body, sizeof body, "{\"ssid\":\"a\",\"pass\":\"%s\",\"code\":\"" CODE "\"}", s);
    CHECK(xoweb_wifi_parse(body, &r) == XOWEB_WIFI_OK);
    s[64] = 'p';
    s[65] = '\0';
    (void)snprintf(body, sizeof body, "{\"ssid\":\"a\",\"pass\":\"%s\",\"code\":\"" CODE "\"}", s);
    CHECK(xoweb_wifi_parse(body, &r) == XOWEB_WIFI_E_SCHEMA);
    /* code: exactly 10 characters */
    CHECK(xoweb_wifi_parse("{\"ssid\":\"a\",\"pass\":\"\",\"code\":\"ABCDEFGH2\"}", &r) == XOWEB_WIFI_E_SCHEMA);
    CHECK(xoweb_wifi_parse("{\"ssid\":\"a\",\"pass\":\"\",\"code\":\"ABCDEFGH234\"}", &r) == XOWEB_WIFI_E_SCHEMA);
    /* an embedded NUL shortens the decoded string and is rejected */
    CHECK(xoweb_wifi_parse("{\"ssid\":\"a\\u0000b\",\"pass\":\"\",\"code\":\"" CODE "\"}", &r) == XOWEB_WIFI_E_SCHEMA);
    return 0;
}

static int test_shape(void)
{
    xoweb_wifi_req_t r;
    static const char *const bad[] = {
        NULL, "", "[]", "\"x\"", "{", "not json",
        "{\"ssid\":\"a\",\"pass\":\"\"}",                                                /* code missing */
        "{\"ssid\":\"a\",\"code\":\"" CODE "\"}",                                          /* pass missing */
        "{\"ssid\":\"a\",\"pass\":\"\",\"code\":\"" CODE "\",\"x\":1}",                    /* unknown key (X3) */
        "{\"ssid\":\"a\",\"ssid\":\"b\",\"code\":\"" CODE "\"}",                           /* duplicate key */
        "{\"ssid\":1,\"pass\":\"\",\"code\":\"" CODE "\"}",                                /* wrong type */
        "{\"ssid\":\"a\",\"pass\":null,\"code\":\"" CODE "\"}",
        "{\"ssid\":\"a\",\"pass\":\"\",\"code\":[\"" CODE "\"]}",
        "{\"Ssid\":\"a\",\"pass\":\"\",\"code\":\"" CODE "\"}",                            /* keys are case sensitive */
    };
    for (size_t i = 0U; i < sizeof bad / sizeof bad[0]; i++) {
        (void)memset(&r, 'z', sizeof r);
        CHECK(xoweb_wifi_parse(bad[i], &r) == XOWEB_WIFI_E_SCHEMA);
        /* nothing of a rejected body is left in the output */
        CHECK(r.ssid[0] == '\0' && r.pass[0] == '\0' && r.code[0] == '\0');
    }
    CHECK(xoweb_wifi_parse("{\"ssid\":\"a\",\"pass\":\"\",\"code\":\"" CODE "\"}", NULL) == XOWEB_WIFI_E_SCHEMA);
    return 0;
}

static int test_code_compare(void)
{
    CHECK(xoweb_wifi_code_eq(CODE, CODE));
    CHECK(!xoweb_wifi_code_eq("ABCDEFGH24", CODE));
    CHECK(!xoweb_wifi_code_eq("BBCDEFGH23", CODE));
    CHECK(!xoweb_wifi_code_eq("abcdefgh23", CODE));  /* exact match, no case folding */
    CHECK(!xoweb_wifi_code_eq("ABCDEFGH2", CODE));
    CHECK(!xoweb_wifi_code_eq("", CODE));
    CHECK(!xoweb_wifi_code_eq(NULL, CODE));
    CHECK(!xoweb_wifi_code_eq(CODE, NULL));
    CHECK(!xoweb_wifi_code_eq("ABCDEFGH2", "ABCDEFGH2"));  /* a short stored code never matches */
    return 0;
}

static int test_attempt_limit(void)
{
    /* the first XOWEB_WIFI_FAIL_MAX wrong codes are answered; after that every request is refused
     * until reboot, even one with the right code */
    CHECK(XOWEB_WIFI_FAIL_MAX == 5U);
    for (uint32_t f = 0U; f < XOWEB_WIFI_FAIL_MAX; f++) {
        CHECK(!xoweb_wifi_locked(f));
    }
    CHECK(xoweb_wifi_locked(XOWEB_WIFI_FAIL_MAX));
    CHECK(xoweb_wifi_locked(UINT32_MAX));
    return 0;
}

/* V2-13 (ADR 0034): the setup network body has exactly ssid and pass; a code or any other key is refused. */
static int test_setup_body(void)
{
    xoweb_wifi_req_t r;
    CHECK(xoweb_wifi_parse_setup("{\"ssid\":\"Home\",\"pass\":\"secret123\"}", &r) == XOWEB_WIFI_OK);
    CHECK(strcmp(r.ssid, "Home") == 0 && strcmp(r.pass, "secret123") == 0 && r.code[0] == '\0');
    CHECK(xoweb_wifi_parse_setup("{\"pass\":\"\",\"ssid\":\"Cafe\"}", &r) == XOWEB_WIFI_OK);
    static const char *const bad[] = {
        NULL, "", "{}", "[]",
        "{\"ssid\":\"a\",\"pass\":\"\",\"code\":\"" CODE "\"}",   /* the coded body is not this one */
        "{\"ssid\":\"a\"}",
        "{\"pass\":\"12345678\"}",
        "{\"ssid\":\"a\",\"ssid\":\"b\"}",
        "{\"ssid\":\"a\",\"pass\":\"1234567\"}",                      /* 7-character password */
        "{\"ssid\":\"\",\"pass\":\"\"}",
        "{\"ssid\":\"a\\u0000b\",\"pass\":\"\"}",
        "{\"ssid\":\"a\",\"pass\":12345678}",
        "{\"ssid\":\"a\",\"x\":\"\"}",
    };
    for (size_t i = 0U; i < sizeof bad / sizeof bad[0]; i++) {
        (void)memset(&r, 'z', sizeof r);
        CHECK(xoweb_wifi_parse_setup(bad[i], &r) == XOWEB_WIFI_E_SCHEMA);
        CHECK(r.ssid[0] == '\0' && r.pass[0] == '\0' && r.code[0] == '\0');
    }
    /* and the coded route still refuses a body without the code */
    CHECK(xoweb_wifi_parse("{\"ssid\":\"Home\",\"pass\":\"secret123\"}", &r) == XOWEB_WIFI_E_SCHEMA);
    return 0;
}

int main(void)
{
    int fails = 0;
    fails += test_valid_body();
    fails += test_lengths();
    fails += test_shape();
    fails += test_code_compare();
    fails += test_attempt_limit();
    fails += test_setup_body();
    if (fails == 0) {
        printf("test_xoweb_wifi: all passed\n");
    }
    return fails == 0 ? 0 : 1;
}
