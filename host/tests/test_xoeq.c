/* V2-07d host test: listener EQ styles, the `eq` object of /api/user and the NVS record (ADR 0038). */
#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "xoeq.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

static xoeq_err_t parse_text(const char *text, xoeq_patch_t *p)
{
    cJSON *root = cJSON_Parse(text);
    if (root == NULL) {
        return XOEQ_E_SCHEMA;
    }
    const xoeq_err_t rc = xoeq_parse(root, p);
    cJSON_Delete(root);
    return rc;
}

/* Applies one text patch to *e; returns the parse result. */
static xoeq_err_t put(xoeq_t *e, const char *text)
{
    xoeq_patch_t p;
    const xoeq_err_t rc = parse_text(text, &p);
    if (rc == XOEQ_OK) {
        xoeq_t next;
        xoeq_apply(e, &p, &next);
        *e = next;
    }
    return rc;
}

/* docs/requirements.md "Styles": each preset moves the characters it names, in the stated direction. */
static int test_styles(void)
{
    int8_t st[USEREQ_N_CHARS];
    int8_t sub = 0;
    CHECK(xoeq_style_steps(XOEQ_FLAT, st, &sub));
    for (uint32_t c = 0U; c < USEREQ_N_CHARS; c++) {
        CHECK(st[c] == 0);
    }
    CHECK(sub == 0);
    CHECK(xoeq_style_steps(XOEQ_WARM, st, &sub));
    CHECK(st[USEREQ_BODY] > 0 && st[USEREQ_PUNCH] > 0 && st[USEREQ_AIR] < 0);
    CHECK(xoeq_style_steps(XOEQ_VOICE, st, &sub));
    CHECK(st[USEREQ_PRESENCE] > 0 && st[USEREQ_BODY] < 0 && st[USEREQ_BOXINESS] < 0 && st[USEREQ_SIBILANCE] < 0);
    CHECK(xoeq_style_steps(XOEQ_BRIGHT, st, &sub));
    CHECK(st[USEREQ_AIR] > 0 && st[USEREQ_PRESENCE] > 0);
    CHECK(xoeq_style_steps(XOEQ_BASS, st, &sub));
    CHECK(st[USEREQ_RUMBLE] > 0 && st[USEREQ_PUNCH] > 0);
    CHECK(xoeq_style_steps(XOEQ_NIGHT, st, &sub));
    CHECK(sub < 0 && st[USEREQ_RUMBLE] < 0 && st[USEREQ_PRESENCE] > 0);
    CHECK(!xoeq_style_steps(XOEQ_CUSTOM, st, &sub));
    CHECK(!xoeq_style_steps(XOEQ_N_STYLES, st, &sub));
    /* every preset is in range and designs */
    static usereq_work_t w;
    usereq_work_init(&w);
    for (uint32_t s = 0U; s < (uint32_t)XOEQ_CUSTOM; s++) {
        xoeq_t e;
        xoeq_default(&e);
        CHECK(put(&e, "{}") == XOEQ_OK);
        char text[48];
        (void)snprintf(text, sizeof text, "{\"style\":\"%s\"}", xoeq_style_name((xoeq_style_t)s));
        CHECK(put(&e, text) == XOEQ_OK);
        CHECK(e.style == (xoeq_style_t)s && xoeq_valid(&e));
        dspengine_eq_t eq;
        usereq_info_t info;
        CHECK(usereq_design(&e.s, 1U, &w, &eq, &info) == USEREQ_OK);
        CHECK(info.peak_db <= USEREQ_PEAK_MAX_DB + USEREQ_PEAK_TOL_DB && info.prevol_db <= 0.0);
    }
    return 0;
}

static int test_apply_rules(void)
{
    xoeq_t e;
    xoeq_default(&e);
    CHECK(e.style == XOEQ_FLAT && e.s.eq_on && xoeq_valid(&e));
    CHECK(put(&e, "{\"style\":\"warm\"}") == XOEQ_OK);
    CHECK(e.style == XOEQ_WARM && e.s.step[USEREQ_BODY] == 1);
    /* moving a character makes it Custom, and the other steps stay */
    CHECK(put(&e, "{\"air\":2}") == XOEQ_OK);
    CHECK(e.style == XOEQ_CUSTOM && e.s.step[USEREQ_AIR] == 2 && e.s.step[USEREQ_BODY] == 1);
    /* setting a step to the preset value it already has keeps the preset */
    CHECK(put(&e, "{\"style\":\"bright\",\"air\":2}") == XOEQ_OK);
    CHECK(e.style == XOEQ_BRIGHT);
    /* a style and a differing step in one body: the step wins, Custom */
    CHECK(put(&e, "{\"style\":\"bass\",\"rumble\":0}") == XOEQ_OK);
    CHECK(e.style == XOEQ_CUSTOM && e.s.step[USEREQ_RUMBLE] == 0 && e.s.step[USEREQ_PUNCH] == 1);
    /* "custom" keeps the current steps */
    const int8_t punch = e.s.step[USEREQ_PUNCH];
    CHECK(put(&e, "{\"style\":\"custom\"}") == XOEQ_OK);
    CHECK(e.style == XOEQ_CUSTOM && e.s.step[USEREQ_PUNCH] == punch);
    /* Sub level Off and back */
    CHECK(put(&e, "{\"style\":\"flat\",\"sub\":-3}") == XOEQ_OK);
    CHECK(e.style == XOEQ_CUSTOM && e.s.sub_step == USEREQ_SUB_OFF);
    CHECK(put(&e, "{\"sub\":0}") == XOEQ_OK);
    CHECK(e.style == XOEQ_CUSTOM);                    /* Custom stays until a style is picked */
    CHECK(put(&e, "{\"style\":\"flat\"}") == XOEQ_OK);
    CHECK(e.style == XOEQ_FLAT);
    /* EQ off and the bands do not change the style */
    CHECK(put(&e, "{\"on\":false,\"peq\":[{\"on\":true,\"f\":120,\"q\":2.5,\"g\":-4.5},"
                  "{\"on\":false,\"f\":1000,\"q\":1,\"g\":0},{\"on\":false,\"f\":20000,\"q\":0.5,\"g\":3}]}") == XOEQ_OK);
    CHECK(e.style == XOEQ_FLAT && !e.s.eq_on && e.s.peq[0].on && e.s.peq[0].f_hz == 120.0 &&
          e.s.peq[0].q == 2.5 && e.s.peq[0].gain_db == -4.5 && e.s.peq[2].f_hz == 20000.0);
    return 0;
}

static int test_parse_rejects(void)
{
    xoeq_patch_t p;
    const char *schema[] = {
        "[]", "{\"on\":1}", "{\"style\":3}", "{\"air\":\"1\"}", "{\"air\":1,\"air\":0}", "{\"sub\":true}",
        "{\"peq\":{}}", "{\"peq\":[]}",
        "{\"peq\":[{\"on\":true,\"f\":100,\"q\":1,\"g\":0},{\"on\":true,\"f\":100,\"q\":1,\"g\":0}]}",
        "{\"peq\":[{\"on\":true,\"f\":100,\"q\":1},{\"on\":true,\"f\":100,\"q\":1,\"g\":0},"
        "{\"on\":true,\"f\":100,\"q\":1,\"g\":0}]}",
        "{\"peq\":[{\"on\":true,\"f\":100,\"q\":1,\"g\":0,\"g\":0},{\"on\":true,\"f\":100,\"q\":1,\"g\":0},"
        "{\"on\":true,\"f\":100,\"q\":1,\"g\":0}]}",
        "{\"peq\":[{\"on\":true,\"f\":100,\"q\":1,\"g\":0},{\"on\":true,\"f\":100,\"q\":1,\"g\":0},"
        "{\"on\":true,\"f\":100,\"q\":1,\"g\":0},{\"on\":true,\"f\":100,\"q\":1,\"g\":0}]}",
    };
    for (size_t i = 0U; i < sizeof schema / sizeof schema[0]; i++) {
        if (parse_text(schema[i], &p) != XOEQ_E_SCHEMA) {
            fprintf(stderr, "expected E_SCHEMA: %s\n", schema[i]);
            return 1;
        }
    }
    const char *range[] = {
        "{\"treble\":0}", "{\"style\":\"loud\"}", "{\"air\":3}", "{\"air\":-3}", "{\"air\":0.5}", "{\"sub\":-4}",
        "{\"sub\":3}", "{\"rumble\":1e300}",
        "{\"peq\":[{\"on\":true,\"f\":19,\"q\":1,\"g\":0},{\"on\":true,\"f\":100,\"q\":1,\"g\":0},"
        "{\"on\":true,\"f\":100,\"q\":1,\"g\":0}]}",
        "{\"peq\":[{\"on\":true,\"f\":100.5,\"q\":1,\"g\":0},{\"on\":true,\"f\":100,\"q\":1,\"g\":0},"
        "{\"on\":true,\"f\":100,\"q\":1,\"g\":0}]}",
        "{\"peq\":[{\"on\":true,\"f\":100,\"q\":4.01,\"g\":0},{\"on\":true,\"f\":100,\"q\":1,\"g\":0},"
        "{\"on\":true,\"f\":100,\"q\":1,\"g\":0}]}",
        "{\"peq\":[{\"on\":true,\"f\":100,\"q\":1.005,\"g\":0},{\"on\":true,\"f\":100,\"q\":1,\"g\":0},"
        "{\"on\":true,\"f\":100,\"q\":1,\"g\":0}]}",
        "{\"peq\":[{\"on\":true,\"f\":100,\"q\":1,\"g\":3.5},{\"on\":true,\"f\":100,\"q\":1,\"g\":0},"
        "{\"on\":true,\"f\":100,\"q\":1,\"g\":0}]}",
        "{\"peq\":[{\"on\":true,\"f\":100,\"q\":1,\"g\":-1.25},{\"on\":true,\"f\":100,\"q\":1,\"g\":0},"
        "{\"on\":true,\"f\":100,\"q\":1,\"g\":0}]}",
        "{\"peq\":[{\"on\":true,\"f\":100,\"q\":1,\"g\":0,\"x\":1},{\"on\":true,\"f\":100,\"q\":1,\"g\":0},"
        "{\"on\":true,\"f\":100,\"q\":1,\"g\":0}]}",
    };
    for (size_t i = 0U; i < sizeof range / sizeof range[0]; i++) {
        if (parse_text(range[i], &p) != XOEQ_E_RANGE) {
            fprintf(stderr, "expected E_RANGE: %s\n", range[i]);
            return 1;
        }
    }
    CHECK(xoeq_parse(NULL, &p) == XOEQ_E_PARAM);
    /* a rejected patch leaves *out untouched */
    (void)memset(&p, 0x5A, sizeof p);
    CHECK(parse_text("{\"air\":9}", &p) == XOEQ_E_RANGE);
    CHECK(((const uint8_t *)&p)[0] == 0x5AU);
    return 0;
}

static int test_json(void)
{
    xoeq_t e;
    xoeq_default(&e);
    char out[XOEQ_JSON_MAX + 1U];
    const size_t n = xoeq_json(&e, out, sizeof out);
    const char *flat = "\"eq\":{\"on\":true,\"style\":\"flat\",\"rumble\":0,\"punch\":0,\"body\":0,\"boxiness\":0,"
                       "\"mids\":0,\"presence\":0,\"sibilance\":0,\"air\":0,\"sub\":0,\"peq\":["
                       "{\"on\":false,\"f\":1000,\"q\":1.00,\"g\":0},{\"on\":false,\"f\":1000,\"q\":1.00,\"g\":0},"
                       "{\"on\":false,\"f\":1000,\"q\":1.00,\"g\":0}]}";
    CHECK(n == strlen(flat) && strcmp(out, flat) == 0);
    CHECK(xoeq_json(&e, out, n) == 0U && out[0] == '\0');   /* no room for the NUL */
    /* the longest text fits XOEQ_JSON_MAX, and GET text parses back to the same settings */
    CHECK(put(&e, "{\"on\":false,\"rumble\":-2,\"punch\":-2,\"body\":-2,\"boxiness\":-2,\"mids\":-2,\"presence\":-2,"
                  "\"sibilance\":-2,\"air\":-2,\"sub\":-3,\"peq\":[{\"on\":false,\"f\":19999,\"q\":3.99,\"g\":-5.5},"
                  "{\"on\":false,\"f\":19999,\"q\":3.99,\"g\":-5.5},{\"on\":false,\"f\":19999,\"q\":3.99,\"g\":-5.5}]}")
          == XOEQ_OK);
    CHECK(put(&e, "{\"style\":\"custom\"}") == XOEQ_OK);
    const size_t m = xoeq_json(&e, out, sizeof out);
    CHECK(m > 0U && m <= XOEQ_JSON_MAX);
    char wrapped[XOEQ_JSON_MAX + 3U];
    (void)snprintf(wrapped, sizeof wrapped, "{%s}", out);
    cJSON *root = cJSON_Parse(wrapped);
    CHECK(root != NULL);
    xoeq_patch_t p;
    const xoeq_err_t rc = xoeq_parse(cJSON_GetObjectItemCaseSensitive(root, "eq"), &p);
    cJSON_Delete(root);
    CHECK(rc == XOEQ_OK);
    xoeq_t back;
    xoeq_default(&back);
    xoeq_apply(&back, &p, &back);
    CHECK(back.style == XOEQ_CUSTOM && back.s.sub_step == USEREQ_SUB_OFF && !back.s.eq_on &&
          back.s.peq[1].q == 3.99 && back.s.peq[2].gain_db == -5.5 && back.s.step[USEREQ_AIR] == -2);
    /* an invalid setting writes nothing */
    e.s.step[0] = 5;
    CHECK(xoeq_json(&e, out, sizeof out) == 0U);
    return 0;
}

static int test_record(void)
{
    xoeq_t e;
    xoeq_default(&e);
    CHECK(put(&e, "{\"style\":\"night\",\"on\":false,\"peq\":[{\"on\":true,\"f\":63,\"q\":0.71,\"g\":-6},"
                  "{\"on\":false,\"f\":20,\"q\":4,\"g\":3},{\"on\":true,\"f\":20000,\"q\":0.5,\"g\":-0.5}]}") == XOEQ_OK);
    uint8_t blob[XOEQ_BLOB_LEN];
    xoeq_pack(&e, blob);
    xoeq_t back;
    CHECK(xoeq_unpack(blob, &back));
    CHECK(back.style == XOEQ_NIGHT && !back.s.eq_on && back.s.sub_step == e.s.sub_step &&
          memcmp(back.s.step, e.s.step, sizeof e.s.step) == 0);
    for (uint32_t i = 0U; i < USEREQ_N_PEQ; i++) {
        CHECK(back.s.peq[i].on == e.s.peq[i].on && back.s.peq[i].f_hz == e.s.peq[i].f_hz &&
              back.s.peq[i].q == e.s.peq[i].q && back.s.peq[i].gain_db == e.s.peq[i].gain_db);
    }
    /* every single-byte change is rejected (checksum), and so is a valid checksum over bad values */
    for (uint32_t i = 0U; i < XOEQ_BLOB_LEN; i++) {
        uint8_t bad[XOEQ_BLOB_LEN];
        (void)memcpy(bad, blob, sizeof bad);
        bad[i] ^= 0x01U;
        xoeq_t x = back;
        CHECK(!xoeq_unpack(bad, &x));
        CHECK(x.style == back.style);   /* untouched */
    }
    uint8_t zero[XOEQ_BLOB_LEN] = {0};
    CHECK(!xoeq_unpack(zero, &back));
    xoeq_t wrong = e;
    wrong.style = XOEQ_WARM;              /* label does not match the steps */
    xoeq_pack(&wrong, blob);
    CHECK(!xoeq_unpack(blob, &back));
    wrong = e;
    wrong.s.step[3] = 3;                  /* out of range, checksum valid */
    xoeq_pack(&wrong, blob);
    CHECK(!xoeq_unpack(blob, &back));
    return 0;
}

/* ADR 0038: an output low-passed at or below 200 Hz is a sub; a high-pass alone or a higher low-pass is not. */
static int test_sub_mask(void)
{
    static dspchain_cfg_t c;
    (void)memset(&c, 0, sizeof c);
    c.n_outputs = 4U;
    c.out[0].slot = 0U;   /* full range: no filters */
    c.out[1].slot = 4U;   /* sub: HP 20 Hz + LP2 80 Hz */
    c.out[1].n_filters = 2U;
    c.out[1].filters[0].type = DSPCHAIN_F_HP2;
    c.out[1].filters[0].f_hz = 20.0;
    c.out[1].filters[1].type = DSPCHAIN_F_LP2;
    c.out[1].filters[1].f_hz = 80.0;
    c.out[2].slot = 2U;   /* tweeter: HP 2 kHz */
    c.out[2].n_filters = 1U;
    c.out[2].filters[0].type = DSPCHAIN_F_HP2;
    c.out[2].filters[0].f_hz = 2000.0;
    c.out[3].slot = 5U;   /* LP1 exactly at the limit, and a woofer LP2 at 2 kHz on slot 3 below */
    c.out[3].n_filters = 1U;
    c.out[3].filters[0].type = DSPCHAIN_F_LP1;
    c.out[3].filters[0].f_hz = XOEQ_SUB_LP_MAX_HZ;
    CHECK(xoeq_sub_mask(&c) == ((1U << 4) | (1U << 5)));
    c.out[3].filters[0].f_hz = XOEQ_SUB_LP_MAX_HZ + 1.0;
    CHECK(xoeq_sub_mask(&c) == (1U << 4));
    CHECK(xoeq_sub_mask(NULL) == 0U);
    return 0;
}

int main(void)
{
    if (test_sub_mask() || test_styles() || test_apply_rules() || test_parse_rejects() || test_json() || test_record()) {
        return 1;
    }
    printf("PASS: test_xoeq\n");
    return 0;
}
