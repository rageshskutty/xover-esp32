#include "xocons_parse.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

static const xocons_req_t k_zero_req;

/* Builds prefix + n copies of fill + suffix into dst. Returns the length, or 0 if it does not fit. */
static size_t make_line(char *dst, size_t cap, const char *prefix, char fill, size_t n, const char *suffix)
{
    size_t p = strlen(prefix);
    size_t s = strlen(suffix);
    size_t total = p + n + s;
    if (total + 1U > cap) {
        return 0U;
    }
    memcpy(dst, prefix, p);
    memset(dst + p, fill, n);
    memcpy(dst + p + n, suffix, s);
    dst[total] = '\0';
    return total;
}

static bool parse_ok(const char *line, size_t len, xocons_req_t *r)
{
    memset(r, 0xA5, sizeof *r);
    return xocons_parse_line(line, len, r) == XOCONS_OK;
}

static bool expect_err(const char *line, size_t len, xocons_err_t want)
{
    xocons_req_t r;
    memset(&r, 0xA5, sizeof r);
    if (xocons_parse_line(line, len, &r) != want) {
        return false;
    }
    return memcmp(&r, &k_zero_req, sizeof r) == 0;
}

int main(void)
{
    char buf[256];
    xocons_req_t r;
    size_t n;

    CHECK(parse_ok("", 0U, &r));
    CHECK(r.cmd == XOCONS_CMD_NONE);

    CHECK(parse_ok("help\r\n", strlen("help\r\n"), &r));
    CHECK(r.cmd == XOCONS_CMD_HELP);

    CHECK(parse_ok("  status", strlen("  status"), &r));
    CHECK(r.cmd == XOCONS_CMD_STATUS);

    CHECK(parse_ok("wifi set home secret123", strlen("wifi set home secret123"), &r));
    CHECK(r.cmd == XOCONS_CMD_WIFI_SET);
    CHECK(strcmp(r.ssid, "home") == 0);
    CHECK(strcmp(r.pass, "secret123") == 0);

    CHECK(parse_ok("wifi set home", strlen("wifi set home"), &r));
    CHECK(r.cmd == XOCONS_CMD_WIFI_SET);
    CHECK(strcmp(r.ssid, "home") == 0);
    CHECK(strcmp(r.pass, "") == 0);

    n = make_line(buf, sizeof buf, "wifi set ", 'a', 32U, " pw");
    CHECK(n != 0U);
    CHECK(parse_ok(buf, n, &r));
    CHECK(strlen(r.ssid) == 32U);

    n = make_line(buf, sizeof buf, "wifi set ", 'a', 33U, " pw");
    CHECK(n != 0U);
    CHECK(expect_err(buf, n, XOCONS_E_ARGS));

    n = make_line(buf, sizeof buf, "wifi set home ", 'p', 64U, "");
    CHECK(n != 0U);
    CHECK(parse_ok(buf, n, &r));
    CHECK(strlen(r.pass) == 64U);

    n = make_line(buf, sizeof buf, "wifi set home ", 'p', 65U, "");
    CHECK(n != 0U);
    CHECK(expect_err(buf, n, XOCONS_E_ARGS));

    CHECK(expect_err("wifi set a b c", strlen("wifi set a b c"), XOCONS_E_ARGS));
    CHECK(expect_err("wifi set", strlen("wifi set"), XOCONS_E_ARGS));
    CHECK(expect_err("wifi", strlen("wifi"), XOCONS_E_ARGS));
    CHECK(expect_err("wifi foo", strlen("wifi foo"), XOCONS_E_UNKNOWN));

    CHECK(parse_ok("wifi clear", strlen("wifi clear"), &r));
    CHECK(r.cmd == XOCONS_CMD_WIFI_CLEAR);

    n = make_line(buf, sizeof buf, "token set ", 'a', 64U, "");
    CHECK(n != 0U);
    CHECK(parse_ok(buf, n, &r));
    CHECK(r.cmd == XOCONS_CMD_TOKEN_SET);
    CHECK(strlen(r.token_hex) == 64U);

    n = make_line(buf, sizeof buf, "token set ", 'a', 63U, "");
    CHECK(n != 0U);
    CHECK(expect_err(buf, n, XOCONS_E_ARGS));

    n = make_line(buf, sizeof buf, "token set ", 'a', 63U, "g");
    CHECK(n != 0U);
    CHECK(expect_err(buf, n, XOCONS_E_ARGS));

    CHECK(parse_ok("token gen", strlen("token gen"), &r));
    CHECK(r.cmd == XOCONS_CMD_TOKEN_GEN);
    CHECK(parse_ok("token clear", strlen("token clear"), &r));
    CHECK(r.cmd == XOCONS_CMD_TOKEN_CLEAR);

    CHECK(parse_ok("admin arm", strlen("admin arm"), &r));
    CHECK(r.cmd == XOCONS_CMD_ADMIN_ARM);
    CHECK(expect_err("admin", strlen("admin"), XOCONS_E_ARGS));
    CHECK(expect_err("Admin arm", strlen("Admin arm"), XOCONS_E_UNKNOWN));
    CHECK(expect_err("format", strlen("format"), XOCONS_E_UNKNOWN));

    CHECK(parse_ok("prov start", strlen("prov start"), &r));
    CHECK(r.cmd == XOCONS_CMD_PROV_START);
    CHECK(parse_ok("prov pop", strlen("prov pop"), &r));
    CHECK(r.cmd == XOCONS_CMD_PROV_POP);
    CHECK(expect_err("prov", strlen("prov"), XOCONS_E_ARGS));
    CHECK(expect_err("prov start now", strlen("prov start now"), XOCONS_E_ARGS));
    CHECK(expect_err("prov pop x", strlen("prov pop x"), XOCONS_E_ARGS));
    CHECK(expect_err("prov foo", strlen("prov foo"), XOCONS_E_UNKNOWN));
    CHECK(strstr(xocons_help_text(), "prov start") != NULL);
    CHECK(strstr(xocons_help_text(), "prov pop") != NULL);

    CHECK(parse_ok("reboot", strlen("reboot"), &r));
    CHECK(r.cmd == XOCONS_CMD_REBOOT);
    CHECK(expect_err("help x", strlen("help x"), XOCONS_E_ARGS));

    memset(buf, 'a', 161U);
    CHECK(expect_err(buf, 161U, XOCONS_E_TOO_LONG));

    n = make_line(buf, sizeof buf, "help", ' ', 156U, "");
    CHECK(n == 160U);
    CHECK(parse_ok(buf, n, &r));
    CHECK(r.cmd == XOCONS_CMD_HELP);

    CHECK(expect_err("wifi set ho\x07me", strlen("wifi set ho\x07me"), XOCONS_E_ARGS));

    /* V2-06: userap set|show|off|on; the passphrase is 8..63 characters (WPA2-PSK) */
    CHECK(parse_ok("userap set hunter2hunter2", strlen("userap set hunter2hunter2"), &r));
    CHECK(r.cmd == XOCONS_CMD_USERAP_SET && strcmp(r.pass, "hunter2hunter2") == 0);
    CHECK(parse_ok("userap show", strlen("userap show"), &r) && r.cmd == XOCONS_CMD_USERAP_SHOW);
    CHECK(parse_ok("userap off", strlen("userap off"), &r) && r.cmd == XOCONS_CMD_USERAP_OFF);
    CHECK(parse_ok("userap on", strlen("userap on"), &r) && r.cmd == XOCONS_CMD_USERAP_ON);
    /* V2-13: userap setup opens the setup network (ADR 0034); no argument */
    CHECK(parse_ok("userap setup", strlen("userap setup"), &r) && r.cmd == XOCONS_CMD_USERAP_SETUP);
    CHECK(expect_err("userap setup now", strlen("userap setup now"), XOCONS_E_ARGS));
    CHECK(expect_err("userap set short", strlen("userap set short"), XOCONS_E_ARGS));
    CHECK(expect_err("userap set", strlen("userap set"), XOCONS_E_ARGS));
    CHECK(expect_err("userap set a b", strlen("userap set a b"), XOCONS_E_ARGS));
    CHECK(expect_err("userap show now", strlen("userap show now"), XOCONS_E_ARGS));
    CHECK(expect_err("userap", strlen("userap"), XOCONS_E_ARGS));
    CHECK(expect_err("userap foo", strlen("userap foo"), XOCONS_E_UNKNOWN));
    n = make_line(buf, sizeof buf, "userap set ", 'p', 63U, "");
    CHECK(parse_ok(buf, n, &r) && r.cmd == XOCONS_CMD_USERAP_SET && strlen(r.pass) == 63U);
    n = make_line(buf, sizeof buf, "userap set ", 'p', 64U, "");
    CHECK(expect_err(buf, n, XOCONS_E_ARGS));
    n = make_line(buf, sizeof buf, "userap set ", 'p', 7U, "");
    CHECK(expect_err(buf, n, XOCONS_E_ARGS));
    CHECK(strstr(xocons_help_text(), "userap set <pass>") != NULL);
    CHECK(strstr(xocons_help_text(), "userap show") != NULL);

    CHECK(xocons_parse_line(NULL, 0U, &r) == XOCONS_E_PARAM);
    CHECK(xocons_parse_line("help", 4U, NULL) == XOCONS_E_PARAM);

    CHECK(strstr(xocons_help_text(), "wifi set <ssid> [<pass>]") != NULL);
    CHECK(strstr(xocons_help_text(), "admin arm") != NULL);

    printf("PASS: test_xocons_parse\n");
    return 0;
}
