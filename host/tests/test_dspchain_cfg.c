/* CFG-PARSE: dspchain_cfg_parse against configs/ fixtures and edge cases. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "dspchain.h"
#include "dspchain_cfg.h"
#include "cfg_fixtures.h" /* generated: CFG_VALID[], CFG_INVALID[] */

static int g_fail;

#define CHECK(cond, ...) do { \
    if (!(cond)) { g_fail++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
                   printf(__VA_ARGS__); printf("\n"); } } while (0)

static char *read_file(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (f == NULL) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { (void)fclose(f); return NULL; }
    const long n = ftell(f);
    if (n < 0 || fseek(f, 0, SEEK_SET) != 0) { (void)fclose(f); return NULL; }
    char *buf = malloc((size_t)n + 1U);
    if (buf == NULL) { (void)fclose(f); return NULL; }
    const size_t got = fread(buf, 1, (size_t)n, f);
    (void)fclose(f);
    buf[got] = '\0';
    *len = got;
    return buf;
}

static dspchain_cfg_err_t parse_str(const char *s, dspchain_cfg_t *cfg)
{
    return dspchain_cfg_parse(s, strlen(s), cfg);
}

/* Every valid example parses, builds with dspchain_build, and round-trips. */
static void test_valid_fixtures(void)
{
    static dspchain_cfg_t cfg;
    static uint64_t arena[8192];
    for (size_t i = 0; i < sizeof CFG_VALID / sizeof CFG_VALID[0]; i++) {
        size_t len = 0;
        char *body = read_file(CFG_VALID[i], &len);
        CHECK(body != NULL, "cannot read %s", CFG_VALID[i]);
        if (body == NULL) continue;
        const dspchain_cfg_err_t rc = dspchain_cfg_parse(body, len, &cfg);
        CHECK(rc == DSPCHAIN_CFG_OK, "%s: got %s", CFG_VALID[i], dspchain_cfg_err_str(rc));
        dspchain_t *chain = NULL;
        size_t used = 0;
        const dspchain_err_t brc = dspchain_build(&cfg, arena, sizeof arena, &chain, &used);
        CHECK(brc == DSPCHAIN_OK, "%s: dspchain_build %d", CFG_VALID[i], (int)brc);
        if (strstr(CFG_VALID[i], "example_2way_sub.json") != NULL) {
            CHECK(cfg.n_inputs == 2 && cfg.inputs[0] == 0 && cfg.inputs[1] == 1, "2way inputs");
            CHECK(cfg.n_pre == 0, "2way pre");
            CHECK(cfg.n_outputs == 3, "2way outputs");
            CHECK(cfg.out[0].slot == 0 && cfg.out[0].gain_db == -3.0, "2way out0");
            CHECK(cfg.out[0].n_filters == 2 && cfg.out[0].filters[0].type == DSPCHAIN_F_HP2 &&
                  cfg.out[0].filters[0].f_hz == 20.0 && cfg.out[0].filters[0].q == 0.7071 &&
                  cfg.out[0].filters[1].type == DSPCHAIN_F_LP2 &&
                  cfg.out[0].filters[1].f_hz == 80.0, "2way out0 filters");
            CHECK(cfg.out[2].slot == 2 && cfg.out[2].n_in == 2 &&
                  cfg.out[2].in[0].channel == 0 && cfg.out[2].in[0].weight == 0.5 &&
                  cfg.out[2].in[1].channel == 1 && cfg.out[2].in[1].weight == 0.5, "2way sub mix");
            CHECK(cfg.out[2].polarity == 1 && cfg.out[2].delay_samples == 0, "2way sub pol/delay");
            CHECK(dspchain_slot_mask(chain) == 0x07U, "2way slot mask");
        }
        if (strstr(CFG_VALID[i], "example_weight_boundaries.json") != NULL) {
            CHECK(cfg.out[0].in[0].weight == 4.0 && cfg.out[1].in[0].weight == -4.0, "weights");
        }
        free(body);
    }
}

/* Remove "_expect" (a fixture annotation, not part of the schema) via cJSON. */
static char *strip_expect(const char *body, size_t len)
{
    cJSON *root = cJSON_ParseWithLength(body, len);
    if (root == NULL) return NULL;
    cJSON_DeleteItemFromObjectCaseSensitive(root, "_expect");
    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return out;
}

static void test_invalid_fixtures(void)
{
    static dspchain_cfg_t cfg;
    for (size_t i = 0; i < sizeof CFG_INVALID / sizeof CFG_INVALID[0]; i++) {
        size_t len = 0;
        char *body = read_file(CFG_INVALID[i], &len);
        CHECK(body != NULL, "cannot read %s", CFG_INVALID[i]);
        if (body == NULL) continue;
        char expect[16] = { 0 };
        const char *e = strstr(body, "\"_expect\"");
        CHECK(e != NULL, "%s: no _expect", CFG_INVALID[i]);
        if (e != NULL) {
            e = strstr(e + 9, "\"E_");
            if (e != NULL) (void)sscanf(e + 1, "%15[A-Z_]", expect);
        }
        char *clean = strip_expect(body, len);
        /* A body cJSON cannot parse (NaN) is fed raw: it must fail on syntax. */
        const dspchain_cfg_err_t rc = (clean != NULL)
            ? parse_str(clean, &cfg) : dspchain_cfg_parse(body, len, &cfg);
        const char *got = dspchain_cfg_err_str(rc);
        if (strcmp(expect, "E_SCHEMA") == 0 || strcmp(expect, "E_RESOURCE") == 0) {
            CHECK(strcmp(got, expect) == 0, "%s: expected %s, got %s", CFG_INVALID[i], expect, got);
        } else {
            /* E_PROTECT / E_LIMIT: protection semantics are PROT-STATIC's;
             * the chain part is valid, so the parser must accept it. */
            CHECK(rc == DSPCHAIN_CFG_OK, "%s (%s, deferred to PROT-STATIC): got %s",
                  CFG_INVALID[i], expect, got);
            printf("  skip %s: %s deferred to PROT-STATIC\n", CFG_INVALID[i], expect);
        }
        cJSON_free(clean);
        free(body);
    }
}

#define MIN_OUT "{\"id\":\"a\",\"slot\":%s,\"in\":[{\"channel\":\"L\",\"weight\":%s}]," \
                "\"filters\":[],\"gain_db\":0,\"polarity\":1,\"delay_samples\":%s}"

static dspchain_cfg_err_t parse_min(const char *slot, const char *weight,
                                    const char *delay, const char *extra)
{
    static dspchain_cfg_t cfg;
    char out[512];
    char body[1024];
    (void)snprintf(out, sizeof out, MIN_OUT, slot, weight, delay);
    (void)snprintf(body, sizeof body,
                   "{\"v\":1,\"fs\":48000,\"inputs\":[\"L\"],\"outputs\":[%s]%s}", out, extra);
    return parse_str(body, &cfg);
}

static void test_edges(void)
{
    static dspchain_cfg_t cfg;
    CHECK(parse_min("0", "1", "0", "") == DSPCHAIN_CFG_OK, "minimal config");
    CHECK(dspchain_cfg_parse(NULL, 1, &cfg) == DSPCHAIN_CFG_E_PARAM, "NULL json");
    CHECK(dspchain_cfg_parse("{}", 2, NULL) == DSPCHAIN_CFG_E_PARAM, "NULL out");
    CHECK(dspchain_cfg_parse("{}", 0, &cfg) == DSPCHAIN_CFG_E_SCHEMA, "empty body");
    CHECK(parse_str("   ", &cfg) == DSPCHAIN_CFG_E_SCHEMA, "whitespace body");

    /* body size limit: 32768 bytes of padding after a valid object */
    char *big = malloc(DSPCHAIN_CFG_MAX_BODY + 2U);
    CHECK(big != NULL, "alloc");
    if (big != NULL) {
        const char *base = "{\"v\":1,\"fs\":48000,\"inputs\":[\"L\"],\"outputs\":[" \
            "{\"id\":\"a\",\"slot\":0,\"in\":[{\"channel\":\"L\",\"weight\":1}]," \
            "\"filters\":[],\"gain_db\":0,\"polarity\":1,\"delay_samples\":0}]}";
        const size_t bl = strlen(base);
        memset(big, ' ', DSPCHAIN_CFG_MAX_BODY + 1U);
        memcpy(big, base, bl);
        CHECK(dspchain_cfg_parse(big, DSPCHAIN_CFG_MAX_BODY, &cfg) == DSPCHAIN_CFG_OK,
              "body of exactly 32768 bytes accepted");
        CHECK(dspchain_cfg_parse(big, DSPCHAIN_CFG_MAX_BODY + 1U, &cfg) == DSPCHAIN_CFG_E_SCHEMA,
              "body of 32769 bytes rejected");
        free(big);
    }

    /* nesting: depth 8 is lexically allowed, depth 9 is not */
    CHECK(parse_min("0", "1", "0", ",\"links\":[[[[[[[1]]]]]]]") == DSPCHAIN_CFG_E_SCHEMA,
          "depth 9 rejected");
    CHECK(parse_str("[[[[[[[[1]]]]]]]]", &cfg) == DSPCHAIN_CFG_E_SCHEMA, "depth 8 array not object");

    /* grammar */
    CHECK(parse_str("{\"v\":1", &cfg) == DSPCHAIN_CFG_E_SCHEMA, "truncated");
    CHECK(parse_min("0", "1", "0", "} {") == DSPCHAIN_CFG_E_SCHEMA, "trailing data");
    CHECK(parse_min("0", "1", "0", "}\n\t \r") != DSPCHAIN_CFG_OK, "extra brace rejected");
    CHECK(parse_min("00", "1", "0", "") == DSPCHAIN_CFG_E_SCHEMA, "leading zero");
    CHECK(parse_min("+1", "1", "0", "") == DSPCHAIN_CFG_E_SCHEMA, "leading plus");
    CHECK(parse_min("1.", "1", "0", "") == DSPCHAIN_CFG_E_SCHEMA, "bare decimal point");
    CHECK(parse_min("0", "1e999", "0", "") == DSPCHAIN_CFG_E_SCHEMA, "overflow to inf");
    CHECK(parse_min("0", "NaN", "0", "") == DSPCHAIN_CFG_E_SCHEMA, "NaN literal");
    CHECK(parse_min("0", "1", "0", ",\"v\":1") == DSPCHAIN_CFG_E_SCHEMA, "duplicate key");
    CHECK(parse_min("0", "1", "0", ",\"extra\":1") == DSPCHAIN_CFG_E_SCHEMA, "unknown top-level key");

    /* numbers per schema */
    CHECK(parse_min("3.0", "1", "0", "") == DSPCHAIN_CFG_OK, "integer-valued 3.0 is an integer");
    CHECK(parse_min("1.5", "1", "0", "") == DSPCHAIN_CFG_E_SCHEMA, "fractional slot");
    CHECK(parse_min("0", "-0.0", "0", "") == DSPCHAIN_CFG_E_SCHEMA, "weight -0.0 equals 0");
    CHECK(parse_min("0", "4.0000001", "0", "") == DSPCHAIN_CFG_E_SCHEMA, "weight above 4");
    CHECK(parse_min("0", "1", "960", "") == DSPCHAIN_CFG_OK, "delay 960");
    CHECK(parse_min("0", "1", "961", "") == DSPCHAIN_CFG_E_SCHEMA, "delay 961");
    CHECK(parse_min("0", "true", "0", "") == DSPCHAIN_CFG_E_SCHEMA, "bool is not a number");
    CHECK(parse_min("0", "1", "0", ",\"peak_gain_limit_db\":24") == DSPCHAIN_CFG_OK, "peak limit 24");
    CHECK(parse_min("0", "1", "0", ",\"peak_gain_limit_db\":24.5") == DSPCHAIN_CFG_E_SCHEMA, "peak limit 24.5");

    /* hardware resources: six DAC slots */
    CHECK(parse_min("5", "1", "0", "") == DSPCHAIN_CFG_OK, "slot 5");
    CHECK(parse_min("6", "1", "0", "") == DSPCHAIN_CFG_E_RESOURCE, "slot 6 is not a DAC slot");
    CHECK(parse_min("31", "1", "0", "") == DSPCHAIN_CFG_E_RESOURCE, "slot 31 schema-valid, no DAC");
    CHECK(parse_min("32", "1", "0", "") == DSPCHAIN_CFG_E_SCHEMA, "slot 32 outside schema");

    /* a failed parse leaves *out zeroed */
    static const dspchain_cfg_t zero;
    memset(&cfg, 0xA5, sizeof cfg);
    CHECK(parse_str("{\"v\":2}", &cfg) == DSPCHAIN_CFG_E_SCHEMA, "v 2");
    CHECK(memcmp(&cfg, &zero, sizeof cfg) == 0, "out zeroed after failure");

    /* filter fields */
    const char *f_ok = "{\"v\":1,\"fs\":48000,\"inputs\":[\"L\",\"R\"],\"pre\":[{\"channel\":\"R\","
        "\"filters\":[{\"type\":\"peq\",\"f_hz\":21599.9,\"q\":0.1,\"gain_db\":-24}]}],"
        "\"outputs\":[{\"id\":\"x-Y_9\",\"slot\":4,\"in\":[{\"channel\":\"R\",\"weight\":-0.25}],"
        "\"filters\":[{\"type\":\"notch\",\"f_hz\":20,\"q\":20,\"gain_db\":0}],"
        "\"gain_db\":-60,\"polarity\":-1,\"delay_samples\":10}]}";
    CHECK(parse_str(f_ok, &cfg) == DSPCHAIN_CFG_OK, "pre and filter bounds");
    CHECK(cfg.n_pre == 1 && cfg.pre[0].channel == 1 && cfg.pre[0].n == 1 &&
          cfg.pre[0].f[0].type == DSPCHAIN_F_PEQ && cfg.pre[0].f[0].gain_db == -24.0, "pre values");
    CHECK(cfg.out[0].slot == 4 && cfg.out[0].polarity == -1 && cfg.out[0].delay_samples == 10 &&
          cfg.out[0].gain_db == -60.0 && cfg.out[0].filters[0].type == DSPCHAIN_F_NOTCH, "out values");
    /* V2-15 (ADR 0036): lt carries fp_hz and qp; nothing else may. */
    const char *lt_fmt = "{\"v\":1,\"fs\":48000,\"inputs\":[\"L\"],\"outputs\":[{\"id\":\"s\",\"slot\":0,"
        "\"in\":[{\"channel\":\"L\",\"weight\":1}],\"filters\":[%s],"
        "\"gain_db\":0,\"polarity\":1,\"delay_samples\":0}]}";
    static const struct { const char *filt; dspchain_cfg_err_t want; const char *what; } lt_cases[] = {
        { "{\"type\":\"lt\",\"f_hz\":45,\"q\":0.9,\"gain_db\":0,\"fp_hz\":30,\"qp\":0.6}",
          DSPCHAIN_CFG_OK, "lt accepted" },
        { "{\"type\":\"lt\",\"f_hz\":45,\"q\":0.9,\"gain_db\":0,\"fp_hz\":30}",
          DSPCHAIN_CFG_E_SCHEMA, "lt without qp" },
        { "{\"type\":\"lt\",\"f_hz\":45,\"q\":0.9,\"gain_db\":0,\"qp\":0.6}",
          DSPCHAIN_CFG_E_SCHEMA, "lt without fp_hz" },
        { "{\"type\":\"lt\",\"f_hz\":45,\"q\":0.9,\"gain_db\":0,\"fp_hz\":19.99,\"qp\":0.6}",
          DSPCHAIN_CFG_E_SCHEMA, "lt fp_hz below 20" },
        { "{\"type\":\"lt\",\"f_hz\":45,\"q\":0.9,\"gain_db\":0,\"fp_hz\":21600,\"qp\":0.6}",
          DSPCHAIN_CFG_E_SCHEMA, "lt fp_hz at 21600" },
        { "{\"type\":\"lt\",\"f_hz\":45,\"q\":0.9,\"gain_db\":0,\"fp_hz\":30,\"qp\":20.5}",
          DSPCHAIN_CFG_E_SCHEMA, "lt qp above 20" },
        { "{\"type\":\"lt\",\"f_hz\":45,\"q\":0.9,\"gain_db\":0,\"fp_hz\":30,\"qp\":0.6,\"fp_hz\":31}",
          DSPCHAIN_CFG_E_SCHEMA, "lt duplicate fp_hz" },
        { "{\"type\":\"peq\",\"f_hz\":45,\"q\":0.9,\"gain_db\":-3,\"fp_hz\":30,\"qp\":0.6}",
          DSPCHAIN_CFG_E_SCHEMA, "target fields on peq" },
        { "{\"type\":\"hp2\",\"f_hz\":45,\"q\":0.9,\"gain_db\":0,\"qp\":0.6}",
          DSPCHAIN_CFG_E_SCHEMA, "qp on hp2" },
    };
    for (size_t i = 0; i < sizeof lt_cases / sizeof lt_cases[0]; i++) {
        char body[512];
        (void)snprintf(body, sizeof body, lt_fmt, lt_cases[i].filt);
        CHECK(parse_str(body, &cfg) == lt_cases[i].want, "%s", lt_cases[i].what);
    }
    {
        char body[512];
        (void)snprintf(body, sizeof body, lt_fmt, lt_cases[0].filt);
        CHECK(parse_str(body, &cfg) == DSPCHAIN_CFG_OK &&
              cfg.out[0].filters[0].type == DSPCHAIN_F_LT &&
              cfg.out[0].filters[0].f_hz == 45.0 && cfg.out[0].filters[0].q == 0.9 &&
              cfg.out[0].filters[0].fp_hz == 30.0 && cfg.out[0].filters[0].qp == 0.6, "lt values");
        (void)snprintf(body, sizeof body, lt_fmt,
                       "{\"type\":\"hp2\",\"f_hz\":45,\"q\":0.9,\"gain_db\":0}");
        CHECK(parse_str(body, &cfg) == DSPCHAIN_CFG_OK &&
              cfg.out[0].filters[0].fp_hz == 0.0 && cfg.out[0].filters[0].qp == 0.0,
              "target fields zero on other types");
    }
    CHECK(strcmp(dspchain_cfg_err_str(DSPCHAIN_CFG_E_RESOURCE), "E_RESOURCE") == 0, "err str");
    CHECK(strcmp(dspchain_cfg_err_str((dspchain_cfg_err_t)99), "E_UNKNOWN") == 0, "err str unknown");
}

/* Six outputs of 16 filters = 96 biquads; pre_n pre filters on L and
 * w_n weighting filters on output o0 are added on top. */
static dspchain_cfg_err_t parse_budget(size_t pre_n, size_t w_n)
{
    static dspchain_cfg_t cfg;
    static char body[24576];
    const char *flt = "{\"type\":\"peq\",\"f_hz\":1000,\"q\":1,\"gain_db\":-1}";
    size_t p = 0;
    p += (size_t)snprintf(body + p, sizeof body - p,
                          "{\"v\":1,\"fs\":48000,\"inputs\":[\"L\"],\"pre\":[{\"channel\":\"L\",\"filters\":[");
    for (size_t i = 0; i < pre_n; i++) {
        p += (size_t)snprintf(body + p, sizeof body - p, "%s%s", i ? "," : "", flt);
    }
    p += (size_t)snprintf(body + p, sizeof body - p, "]}],\"outputs\":[");
    for (size_t o = 0; o < DSPCHAIN_MAX_OUTPUTS; o++) {
        p += (size_t)snprintf(body + p, sizeof body - p,
                              "%s{\"id\":\"o%zu\",\"slot\":%zu,\"in\":[{\"channel\":\"L\",\"weight\":1}],\"filters\":[",
                              o ? "," : "", o, o);
        for (size_t i = 0; i < DSPCHAIN_MAX_FILTERS; i++) {
            p += (size_t)snprintf(body + p, sizeof body - p, "%s%s", i ? "," : "", flt);
        }
        p += (size_t)snprintf(body + p, sizeof body - p,
                              "],\"gain_db\":0,\"polarity\":1,\"delay_samples\":0}");
    }
    p += (size_t)snprintf(body + p, sizeof body - p, "]");
    if (w_n > 0U) {
        p += (size_t)snprintf(body + p, sizeof body - p,
                              ",\"protection\":{\"outputs\":[{\"id\":\"o0\",\"weighting\":{\"filters\":[");
        for (size_t i = 0; i < w_n; i++) {
            p += (size_t)snprintf(body + p, sizeof body - p, "%s%s", i ? "," : "", flt);
        }
        p += (size_t)snprintf(body + p, sizeof body - p,
                              "]},\"peak_threshold_dbfs\":-6,\"hold_ms\":20,\"thermal\":"
                              "[{\"rms_threshold_dbfs\":-12,\"rms_tau_ms\":250}],"
                              "\"release_ms\":150,\"ceiling_dbfs\":-1}]}");
    }
    p += (size_t)snprintf(body + p, sizeof body - p, "}");
    CHECK(p < sizeof body, "budget body fits");
    return parse_str(body, &cfg);
}

static void test_budget(void)
{
    CHECK(parse_budget(0, 0) == DSPCHAIN_CFG_OK, "96 output biquads accepted");
    CHECK(parse_budget(1, 0) == DSPCHAIN_CFG_E_RESOURCE, "96 + 1 pre biquad rejected");
    CHECK(parse_budget(0, 1) == DSPCHAIN_CFG_E_RESOURCE, "96 + 1 weighting biquad rejected");
    CHECK(parse_budget(0, 5) == DSPCHAIN_CFG_E_SCHEMA, "5 weighting filters violate the schema");
}

int main(void)
{
    test_valid_fixtures();
    test_invalid_fixtures();
    test_edges();
    test_budget();
    if (g_fail != 0) {
        printf("%d failure(s)\n", g_fail);
        return 1;
    }
    printf("test_dspchain_cfg: all passed\n");
    return 0;
}
