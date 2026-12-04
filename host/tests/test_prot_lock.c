/*
 * PROT-STORE: ADR 0014 P1 lock (exact equality, E_PROTECT_LOCKED) and the
 * AGENTS S6 proof that violating configurations are still rejected on the
 * network path (outside an admin window).
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dspchain.h"
#include "dspchain_cfg.h"
#include "prot_block.h"
#include "prot_store.h"
#include "cfg_fixtures.h" /* generated: CFG_VALID[], CFG_INVALID[] */

static int g_fail;

#define CHECK(cond) do { if (!(cond)) { g_fail++; \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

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

static const char *find_fixture(const char *const *list, size_t n, const char *name)
{
    for (size_t i = 0U; i < n; i++) {
        const size_t ln = strlen(list[i]), nn = strlen(name);
        if (ln >= nn && strcmp(list[i] + ln - nn, name) == 0) {
            return list[i];
        }
    }
    return NULL;
}

/* Replaces the first occurrence of `from` with `to` (new heap string). */
static char *replace_once(const char *s, const char *from, const char *to)
{
    const char *p = strstr(s, from);
    if (p == NULL) return NULL;
    const size_t a = (size_t)(p - s), fl = strlen(from), tl = strlen(to), sl = strlen(s);
    char *r = malloc(sl - fl + tl + 1U);
    if (r == NULL) return NULL;
    memcpy(r, s, a);
    memcpy(r + a, to, tl);
    memcpy(r + a + tl, p + fl, sl - a - fl + 1U);
    return r;
}

/* The network path of ADR 0014 P1 outside a window: parse/validate, extract,
 * compare with the committed block. Returns a short verdict string. */
static dspchain_cfg_t g_cfg;
static const char *network_verdict(const prot_block_t *committed, const char *json, size_t len)
{
    if (dspchain_cfg_parse(json, len, &g_cfg) != DSPCHAIN_CFG_OK) {
        return "rejected_parse";
    }
    prot_block_t cand;
    const prot_err_t e = prot_block_from_json(json, len, &cand);
    if (e != PROT_OK) {
        return (e == PROT_E_ABSENT) ? "rejected_absent" : "rejected_extract";
    }
    return (prot_block_check_locked(committed, &cand) == PROT_OK) ? "accepted" : "rejected_locked";
}

static void test_extract_example(prot_block_t *committed)
{
    const char *path = find_fixture(CFG_VALID, sizeof(CFG_VALID) / sizeof(CFG_VALID[0]),
                                    "example_2way_sub.json");
    CHECK(path != NULL);
    if (path == NULL) return;
    size_t len = 0U;
    char *json = read_file(path, &len);
    CHECK(json != NULL);
    if (json == NULL) return;
    CHECK(dspchain_cfg_parse(json, len, &g_cfg) == DSPCHAIN_CFG_OK);
    CHECK(prot_block_from_json(json, len, committed) == PROT_OK);
    CHECK(committed->n_outputs == 3U);
    CHECK(strcmp(committed->out[0].id, "left_woofer") == 0);
    CHECK(strcmp(committed->out[2].id, "subwoofer") == 0);
    CHECK(committed->out[0].n_weighting == 0U);
    CHECK(committed->out[0].peak_threshold_dbfs == -6.0);
    CHECK(committed->out[0].release_ms == 150.0);
    CHECK(committed->out[0].ceiling_dbfs == -1.0);
    CHECK(committed->out[0].hold_ms == 20.0);
    CHECK(committed->out[0].n_thermal == 1U);
    CHECK(committed->out[0].thermal[0].rms_threshold_dbfs == -12.0);
    CHECK(committed->out[0].thermal[0].rms_tau_ms == 250.0);
    CHECK(committed->out[0].peak_gain_cap_db == PROT_PEAK_GAIN_CAP_DEFAULT_DB);

    /* Identical upload is accepted; any value change is locked. */
    CHECK(strcmp(network_verdict(committed, json, len), "accepted") == 0);
    static const struct { const char *from, *to; } edits[] = {
        { "\"ceiling_dbfs\": -1", "\"ceiling_dbfs\": -1.0000000001" },
        { "\"peak_threshold_dbfs\": -6", "\"peak_threshold_dbfs\": -7" },
        { "\"release_ms\": 150", "\"release_ms\": 151" },
        { "\"hold_ms\": 20", "\"hold_ms\": 21" },
        { "\"rms_threshold_dbfs\": -12", "\"rms_threshold_dbfs\": -11.5" },
        { "\"rms_tau_ms\": 250", "\"rms_tau_ms\": 300" },
        { "\"hold_ms\": 20", "\"hold_ms\": 20, \"peak_gain_cap_db\": 12" },
        { "\"filters\": []\n        },\n        \"peak_threshold_dbfs\"",
          "\"filters\": [{\"type\": \"hp2\", \"f_hz\": 30, \"q\": 0.7071, \"gain_db\": 0}]\n        },\n        \"peak_threshold_dbfs\"" },
    };
    for (size_t i = 0U; i < sizeof(edits) / sizeof(edits[0]); i++) {
        char *m = replace_once(json, edits[i].from, edits[i].to);
        CHECK(m != NULL);
        if (m == NULL) continue;
        const char *v = network_verdict(committed, m, strlen(m));
        if (strcmp(v, "rejected_locked") != 0) {
            printf("edit %zu: %s\n", i, v);
        }
        CHECK(strcmp(v, "rejected_locked") == 0);
        free(m);
    }
    /* Chain-only edits (P2) stay accepted: gain and filters of an output. */
    {
        char *m = replace_once(json, "\"gain_db\": -3", "\"gain_db\": -4");
        CHECK(m != NULL);
        if (m != NULL) {
            CHECK(strcmp(network_verdict(committed, m, strlen(m)), "accepted") == 0);
            free(m);
        }
        m = replace_once(json, "\"f_hz\": 80", "\"f_hz\": 90");
        CHECK(m != NULL);
        if (m != NULL) {
            CHECK(strcmp(network_verdict(committed, m, strlen(m)), "accepted") == 0);
            free(m);
        }
    }
    /* An explicit peak_gain_cap_db equal to the default is the same value. */
    {
        char *m = replace_once(json, "\"hold_ms\": 20", "\"hold_ms\": 20, \"peak_gain_cap_db\": 18");
        CHECK(m != NULL);
        if (m != NULL) {
            CHECK(strcmp(network_verdict(committed, m, strlen(m)), "accepted") == 0);
            free(m);
        }
    }
    /* An unprovisioned device rejects every upload (P1). */
    CHECK(strcmp(network_verdict(NULL, json, len), "rejected_locked") == 0);
    /* A committed block survives the record store bit-exactly. */
    {
        uint8_t rec[PROT_STORE_RECORD_MAX];
        prot_block_t back;
        const size_t n = prot_store_encode(committed, 1U, rec, sizeof(rec));
        CHECK(n > 0U);
        CHECK(prot_store_decode(rec, n, &back, NULL) == PROT_STORE_OK);
        CHECK(strcmp(network_verdict(&back, json, len), "accepted") == 0);
    }
    free(json);
}

static void test_compare_fields(const prot_block_t *base)
{
    prot_block_t a = *base, b;
    CHECK(prot_block_check_locked(&a, &a) == PROT_OK);
    CHECK(prot_block_check_locked(NULL, &a) == PROT_E_PROTECT_LOCKED);
    CHECK(prot_block_check_locked(&a, NULL) == PROT_E_PARAM);
    CHECK(!prot_block_equal(NULL, &a));

    /* Output order does not matter (per output id). */
    b = a;
    b.out[0] = a.out[2];
    b.out[2] = a.out[0];
    CHECK(prot_block_check_locked(&a, &b) == PROT_OK);

    /* Each field, one ulp away, is locked. */
    #define LOCKED_AFTER(stmt) do { b = a; stmt; \
        CHECK(prot_block_check_locked(&a, &b) == PROT_E_PROTECT_LOCKED); } while (0)
    LOCKED_AFTER(b.out[1].peak_threshold_dbfs = nextafter(b.out[1].peak_threshold_dbfs, 0.0));
    LOCKED_AFTER(b.out[1].hold_ms = nextafter(b.out[1].hold_ms, 0.0));
    LOCKED_AFTER(b.out[1].release_ms = nextafter(b.out[1].release_ms, 0.0));
    LOCKED_AFTER(b.out[1].ceiling_dbfs = nextafter(b.out[1].ceiling_dbfs, -2.0));
    LOCKED_AFTER(b.out[1].peak_gain_cap_db = 17.0);
    LOCKED_AFTER(b.out[1].thermal[0].rms_threshold_dbfs = -12.5);
    LOCKED_AFTER(b.out[1].thermal[0].rms_tau_ms = nextafter(250.0, 300.0));
    LOCKED_AFTER((b.out[1].n_thermal = 2U, b.out[1].thermal[1].rms_threshold_dbfs = -20.0,
                  b.out[1].thermal[1].rms_tau_ms = 5000.0));
    LOCKED_AFTER(memcpy(b.out[1].id, "right_woofeR", 13U));
    LOCKED_AFTER(b.n_outputs = 2U);
    {
        /* Weighting filters compared in order, every field. */
        a.out[0].n_weighting = 2U;
        a.out[0].weighting[0] = (dspchain_filter_t){ DSPCHAIN_F_HP2, 30.0, 0.7071, 0.0, 0.0, 0.0 };
        a.out[0].weighting[1] = (dspchain_filter_t){ DSPCHAIN_F_PEQ, 1000.0, 1.0, -6.0, 0.0, 0.0 };
        b = a;
        CHECK(prot_block_check_locked(&a, &b) == PROT_OK);
        LOCKED_AFTER(b.out[0].weighting[1].type = DSPCHAIN_F_NOTCH);
        LOCKED_AFTER(b.out[0].weighting[1].f_hz = nextafter(1000.0, 2000.0));
        LOCKED_AFTER(b.out[0].weighting[1].q = 1.5);
        LOCKED_AFTER(b.out[0].weighting[1].gain_db = -5.0);
        LOCKED_AFTER((b.out[0].weighting[0] = a.out[0].weighting[1],
                      b.out[0].weighting[1] = a.out[0].weighting[0]));
        LOCKED_AFTER(b.out[0].n_weighting = 1U);
    }
    /* Same count, one id swapped for an unknown one. */
    b = a;
    memcpy(b.out[2].id, "tweeter", 8U);
    CHECK(prot_block_check_locked(&a, &b) == PROT_E_PROTECT_LOCKED);
    CHECK(strcmp(prot_err_str(PROT_E_PROTECT_LOCKED), "E_PROTECT_LOCKED") == 0);
    #undef LOCKED_AFTER
}

static void test_extract_errors(void)
{
    prot_block_t b;
    memset(&b, 0x55, sizeof(b));
    CHECK(prot_block_from_json("{\"v\":1}", 7U, &b) == PROT_E_ABSENT);
    CHECK(b.n_outputs == 0U);
    CHECK(prot_block_from_json("{", 1U, &b) == PROT_E_SCHEMA);
    CHECK(prot_block_from_json("[]", 2U, &b) == PROT_E_SCHEMA);
    CHECK(prot_block_from_json(NULL, 2U, &b) == PROT_E_PARAM);
    CHECK(prot_block_from_json("{}", 2U, NULL) == PROT_E_PARAM);
    const char *dup = "{\"protection\":{\"outputs\":["
        "{\"id\":\"a\",\"weighting\":{\"filters\":[]},\"peak_threshold_dbfs\":-6,\"hold_ms\":20,"
        "\"thermal\":[{\"rms_threshold_dbfs\":-12,\"rms_tau_ms\":250}],\"release_ms\":150,\"ceiling_dbfs\":-1},"
        "{\"id\":\"a\",\"weighting\":{\"filters\":[]},\"peak_threshold_dbfs\":-6,\"hold_ms\":20,"
        "\"thermal\":[{\"rms_threshold_dbfs\":-12,\"rms_tau_ms\":250}],\"release_ms\":150,\"ceiling_dbfs\":-1}]}}";
    CHECK(prot_block_from_json(dup, strlen(dup), &b) == PROT_E_SCHEMA);
    const char *bad_type = "{\"protection\":{\"outputs\":["
        "{\"id\":\"a\",\"weighting\":{\"filters\":[{\"type\":\"lp9\",\"f_hz\":100,\"q\":1,\"gain_db\":0}]},"
        "\"peak_threshold_dbfs\":-6,\"hold_ms\":20,"
        "\"thermal\":[{\"rms_threshold_dbfs\":-12,\"rms_tau_ms\":250}],\"release_ms\":150,\"ceiling_dbfs\":-1}]}}";
    CHECK(prot_block_from_json(bad_type, strlen(bad_type), &b) == PROT_E_SCHEMA);
    const char *no_ceiling = "{\"protection\":{\"outputs\":["
        "{\"id\":\"a\",\"weighting\":{\"filters\":[]},\"peak_threshold_dbfs\":-6,\"hold_ms\":20,"
        "\"thermal\":[{\"rms_threshold_dbfs\":-12,\"rms_tau_ms\":250}],\"release_ms\":150}]}}";
    CHECK(prot_block_from_json(no_ceiling, strlen(no_ceiling), &b) == PROT_E_SCHEMA);
    CHECK(b.n_outputs == 0U);
}

/* AGENTS S6: every invalid fixture is still rejected on the network path. */
static void test_invalid_fixtures_rejected(const prot_block_t *committed)
{
    const size_t n = sizeof(CFG_INVALID) / sizeof(CFG_INVALID[0]);
    CHECK(n >= 30U);
    unsigned parse = 0U, absent = 0U, extract = 0U, locked = 0U, accepted = 0U;
    for (size_t i = 0U; i < n; i++) {
        size_t len = 0U;
        char *json = read_file(CFG_INVALID[i], &len);
        CHECK(json != NULL);
        if (json == NULL) continue;
        const char *v = network_verdict(committed, json, len);
        if (strcmp(v, "rejected_parse") == 0) parse++;
        else if (strcmp(v, "rejected_absent") == 0) absent++;
        else if (strcmp(v, "rejected_extract") == 0) extract++;
        else if (strcmp(v, "rejected_locked") == 0) locked++;
        else { accepted++; printf("ACCEPTED (must not): %s\n", CFG_INVALID[i]); }
        free(json);
    }
    printf("invalid fixtures: %zu; parse %u, absent %u, extract %u, locked %u, accepted %u\n",
           n, parse, absent, extract, locked, accepted);
    CHECK(accepted == 0U);
}

int main(void)
{
    prot_block_t committed;
    memset(&committed, 0, sizeof(committed));
    test_extract_example(&committed);
    test_compare_fields(&committed);
    test_extract_errors();
    test_invalid_fixtures_rejected(&committed);
    if (g_fail != 0) {
        printf("test_prot_lock: %d failure(s)\n", g_fail);
        return 1;
    }
    puts("PASS: protection lock (ADR 0014 P1) and S6 rejection");
    return 0;
}
