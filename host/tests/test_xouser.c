/* V2-06 USER-AP host test: /api/user body parse and bounds, GET body, 4 per second rate limit
 * (ADR 0028 decision 4). */
#include <stdio.h>
#include <string.h>
#include "xosrc.h"
#include "xouser.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

static xouser_err_t parse(const char *s, xouser_req_t *r)
{
    (void)memset(r, 0x5A, sizeof *r);
    return xouser_parse(s, strlen(s), r);
}

static int test_parse_ok(void)
{
    xouser_req_t r;
    CHECK(parse("{\"src\":\"aux\"}", &r) == XOUSER_OK && r.has_src && strcmp(r.src, "aux") == 0);
    CHECK(parse("{}", &r) == XOUSER_OK && !r.has_src);   /* partial update: any subset, including none */
    CHECK(parse(" { \"src\" : \"wifi\" } ", &r) == XOUSER_OK && r.has_src && strcmp(r.src, "wifi") == 0);
    CHECK(parse("{\"vol_db\":-20}", &r) == XOUSER_OK && r.has_vol && !r.has_src && r.vol_db == -20);
    CHECK(parse("{\"vol_db\":0}", &r) == XOUSER_OK && r.has_vol && r.vol_db == 0);
    CHECK(parse("{\"vol_db\":-60}", &r) == XOUSER_OK && r.has_vol && r.vol_db == XOUSER_VOL_MIN_DB);
    CHECK(parse("{\"vol_db\":-3.0}", &r) == XOUSER_OK && r.vol_db == -3);
    CHECK(parse("{\"src\":\"aux\",\"vol_db\":-7}", &r) == XOUSER_OK && r.has_src && r.has_vol && r.vol_db == -7);
    CHECK(parse("{}", &r) == XOUSER_OK && !r.has_vol);
    return 0;
}

static int test_parse_unknown_and_range(void)
{
    xouser_req_t r;
    char text[80];
    CHECK(parse("{\"foo\":1}", &r) == XOUSER_E_RANGE);
    CHECK(parse("{\"src\":\"aux\",\"foo\":1}", &r) == XOUSER_E_RANGE);
    /* eq (V2-07d): an unknown key inside it is out of range too, and the whole body is rejected */
    CHECK(parse("{\"eq\":{\"treble\":0}}", &r) == XOUSER_E_RANGE);
    CHECK(parse("{\"vol_db\":-20,\"eq\":{\"rumble\":3}}", &r) == XOUSER_E_RANGE);
    /* vol_db (V2-07v): an integer in [XOUSER_VOL_MIN_DB, XOUSER_VOL_MAX_DB]; never above 0 dB */
    CHECK(parse("{\"vol_db\":1}", &r) == XOUSER_E_RANGE);
    CHECK(parse("{\"vol_db\":0.5}", &r) == XOUSER_E_RANGE);
    CHECK(parse("{\"vol_db\":-61}", &r) == XOUSER_E_RANGE);
    CHECK(parse("{\"vol_db\":-20.5}", &r) == XOUSER_E_RANGE);
    CHECK(parse("{\"vol_db\":1e9}", &r) == XOUSER_E_RANGE);
    CHECK(parse("{\"vol_db\":-1e400}", &r) == XOUSER_E_RANGE);
    CHECK(parse("{\"SRC\":\"aux\"}", &r) == XOUSER_E_RANGE);
    (void)snprintf(text, sizeof text, "{\"src\":\"%.32s\"}", "abcdefghijklmnopqrstuvwxyzabcdefgh");
    CHECK(parse(text, &r) == XOUSER_OK && strlen(r.src) == 32U);   /* 32 chars is allowed */
    (void)snprintf(text, sizeof text, "{\"src\":\"%.33s\"}", "abcdefghijklmnopqrstuvwxyzabcdefgh");
    CHECK(parse(text, &r) == XOUSER_E_RANGE);                      /* 33 chars is not (X3) */
    return 0;
}

static int test_parse_schema(void)
{
    xouser_req_t r;
    CHECK(parse("", &r) == XOUSER_E_SCHEMA);
    CHECK(parse("[]", &r) == XOUSER_E_SCHEMA);
    CHECK(parse("\"aux\"", &r) == XOUSER_E_SCHEMA);
    CHECK(parse("{\"src\":", &r) == XOUSER_E_SCHEMA);
    CHECK(parse("{\"src\":5}", &r) == XOUSER_E_SCHEMA);
    CHECK(parse("{\"src\":null}", &r) == XOUSER_E_SCHEMA);
    CHECK(parse("{\"src\":\"aux\",\"src\":\"aux\"}", &r) == XOUSER_E_SCHEMA);
    CHECK(parse("{\"vol_db\":\"-20\"}", &r) == XOUSER_E_SCHEMA);
    CHECK(parse("{\"vol_db\":null}", &r) == XOUSER_E_SCHEMA);
    CHECK(parse("{\"vol_db\":true}", &r) == XOUSER_E_SCHEMA);
    CHECK(parse("{\"vol_db\":-1,\"vol_db\":-2}", &r) == XOUSER_E_SCHEMA);
    CHECK(xouser_parse(NULL, 2U, &r) == XOUSER_E_PARAM);
    CHECK(xouser_parse("{}", 2U, NULL) == XOUSER_E_PARAM);
    return 0;
}

static int test_parse_x3_bounds(void)
{
    xouser_req_t r;
    char big[XOUSER_BODY_MAX + 16U];
    char many[XOUSER_BODY_MAX];
    size_t n = 0U;
    /* body limit: 256 bytes pass the size check, 257 do not. */
    (void)memset(big, ' ', sizeof big);
    (void)memcpy(big, "{}", 2U);
    CHECK(xouser_parse(big, XOUSER_BODY_MAX, &r) == XOUSER_OK);
    CHECK(xouser_parse(big, XOUSER_BODY_MAX + 1U, &r) == XOUSER_E_SCHEMA);
    CHECK(xouser_parse(big, 0U, &r) == XOUSER_E_SCHEMA);
    /* depth <= 8 counting the top object: 8 passes the depth check (then "a" is an unknown key),
     * 9 is refused before any value is looked at. */
    CHECK(parse("{\"a\":[[[[[[[1]]]]]]]}", &r) == XOUSER_E_RANGE);
    CHECK(parse("{\"a\":[[[[[[[[1]]]]]]]]}", &r) == XOUSER_E_SCHEMA);
    /* nodes <= 64: 65 members in 256 bytes is not possible, so the bound is exercised with 1-char keys */
    many[n++] = '{';
    for (unsigned i = 0U; i < 65U && n + 8U < sizeof many; i++) {
        n += (size_t)snprintf(many + n, sizeof many - n, "%s\"%c\":0", (i != 0U) ? "," : "",
                              (char)('A' + (i % 26U)));
    }
    many[n++] = '}';
    many[n] = '\0';
    CHECK(xouser_parse(many, n, &r) != XOUSER_OK);
    return 0;
}

static bool a0(void) { return true; }
static bool a1(void) { return false; }
static bool a2(void) { return true; }
static const xosrc_entry_t TBL[] = { { 0U, "aux", a0 }, { 1U, "wifi", a1 }, { 2U, "usb", a2 } };
static bool h_load(void *c, uint8_t *id) { (void)c; (void)id; return false; }
static bool h_ok(void *c, uint8_t id) { (void)c; (void)id; return true; }

static int test_get_json(void)
{
    xosrc_t s;
    const xosrc_hooks_t h = { h_load, h_ok, h_ok, NULL };
    char out[96];
    size_t n = 0U;
    const xosrc_entry_t *d = xosrc_default_table(&n);
    CHECK(xosrc_init(&s, d, n, &h) == XOSRC_OK && xosrc_restore(&s) == XOSRC_OK);
    CHECK(xouser_get_json(&s, -20, NULL, out, sizeof out) == strlen("{\"src\":\"aux\",\"list\":[\"aux\"],\"vol_db\":-20}"));
    CHECK(strcmp(out, "{\"src\":\"aux\",\"list\":[\"aux\"],\"vol_db\":-20}") == 0);
    CHECK(xosrc_init(&s, TBL, 3U, &h) == XOSRC_OK && xosrc_restore(&s) == XOSRC_OK);
    CHECK(xosrc_select(&s, 2U) == XOSRC_OK);
    CHECK(xouser_get_json(&s, 0, NULL, out, sizeof out) > 0U);
    CHECK(strcmp(out, "{\"src\":\"usb\",\"list\":[\"aux\",\"usb\"],\"vol_db\":0}") == 0);   /* unavailable wifi skipped */
    CHECK(xouser_get_json(&s, -60, NULL, out, 10U) == 0U);
    CHECK(xouser_get_json(&s, 1, NULL, out, sizeof out) == 0U);                     /* above 0 dB */
    CHECK(xouser_get_json(&s, -61, NULL, out, sizeof out) == 0U);                                /* too small */
    CHECK(xouser_get_json(NULL, -20, NULL, out, sizeof out) == 0U);
    /* V2-07d: with the EQ, the GET body is still one object and parses */
    char big[XOUSER_BODY_MAX];
    xoeq_t eq;
    xoeq_default(&eq);
    const size_t m = xouser_get_json(&s, -20, &eq, big, sizeof big);
    CHECK(m > 0U && big[m - 1U] == '}' && strstr(big, ",\"eq\":{\"on\":true,\"style\":\"flat\"") != NULL);
    CHECK(strncmp(big, "{\"src\":\"usb\",\"list\":[\"aux\",\"usb\"],\"vol_db\":-20,\"eq\":", 49U) == 0);
    xouser_req_t r;
    CHECK(xouser_parse(big, m, &r) == XOUSER_E_RANGE);          /* `list` is not a PUT key */
    CHECK(xouser_get_json(&s, -20, &eq, big, m) == 0U);          /* no room for the NUL */
    eq.s.step[0] = 9;
    CHECK(xouser_get_json(&s, -20, &eq, big, sizeof big) == 0U); /* invalid EQ */
    return 0;
}

static int test_parse_eq(void)
{
    xouser_req_t r;
    const char *ok = "{\"vol_db\":-30,\"eq\":{\"style\":\"warm\",\"air\":1}}";
    CHECK(xouser_parse(ok, strlen(ok), &r) == XOUSER_OK);
    CHECK(r.has_vol && r.has_eq && r.eq.has_style && r.eq.style == XOEQ_WARM && r.eq.has_step[USEREQ_AIR] &&
          r.eq.step[USEREQ_AIR] == 1 && !r.eq.has_sub);
    const char *range = "{\"eq\":{\"air\":5}}";
    CHECK(xouser_parse(range, strlen(range), &r) == XOUSER_E_RANGE);
    const char *schema = "{\"eq\":[1]}";
    CHECK(xouser_parse(schema, strlen(schema), &r) == XOUSER_E_SCHEMA);
    const char *dup = "{\"eq\":{},\"eq\":{}}";
    CHECK(xouser_parse(dup, strlen(dup), &r) == XOUSER_E_SCHEMA);
    /* a whole EQ with all three bands fits the body limit */
    const char *full = "{\"src\":\"aux\",\"vol_db\":-60,\"eq\":{\"on\":false,\"style\":\"custom\",\"rumble\":-2,"
                       "\"punch\":-2,\"body\":-2,\"boxiness\":-2,\"mids\":-2,\"presence\":-2,\"sibilance\":-2,"
                       "\"air\":-2,\"sub\":-3,\"peq\":[{\"on\":false,\"f\":19999,\"q\":3.99,\"g\":-5.5},"
                       "{\"on\":false,\"f\":19999,\"q\":3.99,\"g\":-5.5},{\"on\":false,\"f\":19999,\"q\":3.99,\"g\":-5.5}]}}";
    CHECK(strlen(full) <= XOUSER_BODY_MAX);
    CHECK(xouser_parse(full, strlen(full), &r) == XOUSER_OK && r.has_src && r.eq.has_peq);
    return 0;
}

static int test_rate_limit(void)
{
    xorate_t r;
    xorate_init(&r);
    CHECK(xorate_allow(&r, 0U) && xorate_allow(&r, 100U) && xorate_allow(&r, 200U) && xorate_allow(&r, 300U));
    CHECK(!xorate_allow(&r, 400U));        /* fifth within one second */
    CHECK(!xorate_allow(&r, 999U));
    CHECK(xorate_allow(&r, 1000U));        /* the first one is a second old */
    CHECK(!xorate_allow(&r, 1001U));       /* denied attempts use no slot; the oldest is now 100 ms */
    CHECK(xorate_allow(&r, 1100U));
    CHECK(xorate_allow(&r, 1200U));
    CHECK(xorate_allow(&r, 1300U));
    CHECK(!xorate_allow(&r, 1400U));
    /* a quiet second resets the window */
    CHECK(xorate_allow(&r, 5000U) && xorate_allow(&r, 5000U) && xorate_allow(&r, 5000U) && xorate_allow(&r, 5000U));
    CHECK(!xorate_allow(&r, 5000U));
    /* millisecond counter wrap */
    xorate_init(&r);
    CHECK(xorate_allow(&r, 0xFFFFFF00U) && xorate_allow(&r, 0xFFFFFF10U) &&
          xorate_allow(&r, 0xFFFFFF20U) && xorate_allow(&r, 0xFFFFFF30U));
    CHECK(!xorate_allow(&r, 0x00000040U));        /* 0x140 ms after the first: inside the window */
    CHECK(xorate_allow(&r, 0xFFFFFF00U + 1000U)); /* wraps past 0 */
    CHECK(XOUSER_RATE_PER_S == 4U);
    return 0;
}

int main(void)
{
    if (test_parse_ok() || test_parse_unknown_and_range() || test_parse_schema() || test_parse_x3_bounds() ||
        test_get_json() || test_parse_eq() || test_rate_limit()) {
        return 1;
    }
    printf("PASS: test_xouser\n");
    return 0;
}
