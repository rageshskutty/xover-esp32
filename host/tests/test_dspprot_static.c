/*
 * V1-01 PROT-STATIC host test: peak-gain cap and static bound (ADR 0017),
 * vectors of tools/protection_oracle_vectors.json key peak_gain.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dspchain_cfg.h"
#include "dspprot_static.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

static void make_cfg(dspchain_cfg_t *c, const dspchain_filter_t *f, size_t nf, double gain_db)
{
    memset(c, 0, sizeof(*c));
    c->n_inputs = 1U;
    c->inputs[0] = 0U;
    c->n_outputs = 1U;
    c->out[0].slot = 0U;
    c->out[0].n_in = 1U;
    c->out[0].in[0].channel = 0U;
    c->out[0].in[0].weight = 1.0;
    c->out[0].n_filters = (uint8_t)nf;
    for (size_t i = 0U; i < nf; i++) {
        c->out[0].filters[i] = f[i];
    }
    c->out[0].gain_db = gain_db;
    c->out[0].polarity = 1;
}

static dspchain_filter_t peq(double f, double g)
{
    dspchain_filter_t x;
    memset(&x, 0, sizeof(x));
    x.type = DSPCHAIN_F_PEQ;
    x.f_hz = f;
    x.q = 1.0;
    x.gain_db = g;
    return x;
}

static int run_vec(const dspchain_filter_t *f, size_t nf, double gain, double cap, double lim,
                   dspprot_static_err_t want, double want_db, int check_db)
{
    dspchain_cfg_t c;
    dspprot_static_limits_t l;
    double mx[DSPCHAIN_MAX_OUTPUTS];
    make_cfg(&c, f, nf, gain);
    for (size_t i = 0U; i < DSPCHAIN_NUM_SLOTS; i++) {
        l.cap_db[i] = cap;
    }
    l.limit_db = lim;
    l.limit_given = true;
    CHECK(dspprot_static_check(&c, &l, mx) == want);
    if (check_db) {
        CHECK(fabs(mx[0] - want_db) <= 0.02);
    }
    return 0;
}

static int test_vectors(void)
{
    const dspchain_filter_t a3[3] = { peq(1000.0, 12.0), peq(1000.0, 12.0), peq(1000.0, 12.0) };
    const dspchain_filter_t b3[3] = { peq(50.0, 12.0), peq(1000.0, 12.0), peq(10000.0, 12.0) };
    const dspchain_filter_t s1[1] = { peq(1000.0, 12.0) };
    const dspchain_filter_t s10[1] = { peq(1000.0, 10.0) };
    CHECK(run_vec(a3, 3U, 0.0, 18.0, 18.0, DSPPROT_STATIC_E_PROTECT, 35.9996, 1) == 0);
    CHECK(run_vec(b3, 3U, 0.0, 18.0, 18.0, DSPPROT_STATIC_OK, 12.1586, 1) == 0);
    CHECK(run_vec(s1, 1U, 0.0, 18.0, 18.0, DSPPROT_STATIC_OK, 11.9999, 1) == 0);
    CHECK(run_vec(s1, 1U, 12.0, 18.0, 18.0, DSPPROT_STATIC_E_PROTECT, 23.9999, 1) == 0);
    CHECK(run_vec(s1, 1U, 3.0, 18.0, 12.0, DSPPROT_STATIC_E_PROTECT, 14.9999, 1) == 0);
    CHECK(run_vec(s10, 1U, 0.0, 18.0, 12.0, DSPPROT_STATIC_OK, 9.9999, 1) == 0);
    CHECK(run_vec(NULL, 0U, 0.0, 12.0, 15.0, DSPPROT_STATIC_E_PROTECT, 0.0, 0) == 0);
    return 0;
}

/* V2-15 S6: a Linkwitz transform is a boost like any other; the static cap still rejects
 * it. A 100 Hz box pushed to 20 Hz peaks near +22 dB on the cap grid (oracle 21.94). */
static int test_lt_cap(void)
{
    dspchain_filter_t lt;
    memset(&lt, 0, sizeof(lt));
    lt.type = DSPCHAIN_F_LT;
    lt.f_hz = 100.0;
    lt.q = 0.7071;
    lt.fp_hz = 20.0;
    lt.qp = 0.5;
    dspchain_cfg_t c;
    dspprot_static_limits_t l;
    double mx[DSPCHAIN_MAX_OUTPUTS];
    make_cfg(&c, &lt, 1U, 0.0);
    for (size_t i = 0U; i < DSPCHAIN_NUM_SLOTS; i++) {
        l.cap_db[i] = 18.0;
    }
    l.limit_db = 18.0;
    l.limit_given = true;
    CHECK(dspprot_static_check(&c, &l, mx) == DSPPROT_STATIC_E_PROTECT);
    CHECK(fabs(mx[0] - 21.94) <= 0.05);
    printf("lt 100 Hz -> 20 Hz peak static gain %.2f dB: rejected\n", mx[0]);
    /* A mild transform (45 Hz Q 0.9 -> 30 Hz Q 0.6: +7 dB at DC, oracle 4.64 dB at the grid) passes. */
    lt.f_hz = 45.0;
    lt.q = 0.9;
    lt.fp_hz = 30.0;
    lt.qp = 0.6;
    make_cfg(&c, &lt, 1U, 0.0);
    CHECK(dspprot_static_check(&c, &l, mx) == DSPPROT_STATIC_OK);
    CHECK(fabs(mx[0] - 4.64) <= 0.05);
    return 0;
}

static int test_grid(void)
{
    double f[DSPPROT_STATIC_GRID_POINTS];
    dspprot_static_grid(f);
    CHECK(f[0] == 20.0);
    CHECK(fabs(f[981] - 20.0 * pow(2.0, 981.0 / 96.0)) <= 1e-9 * f[981]);
    CHECK(f[982] == 24000.0);
    for (size_t k = 1U; k < DSPPROT_STATIC_GRID_POINTS; k++) {
        CHECK(f[k] > f[k - 1U]);
    }
    return 0;
}

static int load_example(const char *name, dspchain_cfg_t *out)
{
    static char buf[40000];
    char path[512];
    (void)snprintf(path, sizeof(path), "%s/%s", CONFIGS_DIR, name);
    FILE *fp = fopen(path, "rb");
    if (fp == NULL) {
        return 1;
    }
    const size_t n = fread(buf, 1U, sizeof(buf) - 1U, fp);
    (void)fclose(fp);
    buf[n] = '\0';
    return dspchain_cfg_parse(buf, n, out) == DSPCHAIN_CFG_OK ? 0 : 1;
}

static int check_example(const char *name, const double *want, size_t n)
{
    dspchain_cfg_t c;
    dspprot_static_limits_t l;
    double mx[DSPCHAIN_MAX_OUTPUTS];
    CHECK(load_example(name, &c) == 0);
    CHECK(c.n_outputs == n);
    for (size_t i = 0U; i < DSPCHAIN_NUM_SLOTS; i++) {
        l.cap_db[i] = 18.0;
    }
    l.limit_db = 18.0;
    l.limit_given = true;
    CHECK(dspprot_static_check(&c, &l, mx) == DSPPROT_STATIC_OK);
    for (size_t i = 0U; i < n; i++) {
        CHECK(fabs(mx[i] - want[i]) <= 0.05);
    }
    return 0;
}

static int test_examples(void)
{
    const double a[3] = { -3.5266, -0.5266, -0.5266 };
    const double b[1] = { 6.0206 };
    const double c[2] = { 12.0412, 12.0412 };
    const double d[1] = { -0.0139 };
    CHECK(check_example("example_2way_sub.json", a, 3U) == 0);
    CHECK(check_example("example_lr_difference.json", b, 1U) == 0);
    CHECK(check_example("example_weight_boundaries.json", c, 2U) == 0);
    CHECK(check_example("example_lr4_lowpass.json", d, 1U) == 0);
    return 0;
}

static int test_limits(void)
{
    dspchain_cfg_t c;
    dspprot_static_limits_t l;
    double mx[DSPCHAIN_MAX_OUTPUTS];
    const double f[1] = { 1000.0 };
    double db[1];
    make_cfg(&c, NULL, 0U, 0.0);
    for (size_t i = 0U; i < DSPCHAIN_NUM_SLOTS; i++) {
        l.cap_db[i] = 18.0;
    }
    l.limit_db = NAN;
    l.limit_given = true;
    CHECK(dspprot_static_check(&c, &l, mx) == DSPPROT_STATIC_E_PROTECT);
    l.limit_db = 18.0001;
    l.limit_given = true;
    CHECK(dspprot_static_check(&c, &l, mx) == DSPPROT_STATIC_E_PROTECT);
    l.limit_db = 18.0;
    l.limit_given = true;
    CHECK(dspprot_static_check(&c, &l, mx) == DSPPROT_STATIC_OK);
    CHECK(dspprot_static_check(NULL, &l, mx) == DSPPROT_STATIC_E_PARAM);
    CHECK(dspprot_static_bound_db(NULL, 0U, f, 1U, db) == DSPPROT_STATIC_E_PARAM);
    CHECK(dspprot_static_bound_db(&c, c.n_outputs, f, 1U, db) == DSPPROT_STATIC_E_PARAM);
    CHECK(dspprot_static_bound_db(&c, 0U, f, 0U, db) == DSPPROT_STATIC_E_PARAM);
    CHECK(dspprot_static_bound_db(&c, 0U, f, 1U, db) == DSPPROT_STATIC_OK);
    CHECK(fabs(db[0]) < 1e-9);
    CHECK(strcmp(dspprot_static_err_str(DSPPROT_STATIC_OK), "OK") == 0);
    CHECK(strcmp(dspprot_static_err_str(DSPPROT_STATIC_E_PARAM), "E_PARAM") == 0);
    CHECK(strcmp(dspprot_static_err_str(DSPPROT_STATIC_E_RANGE), "E_RANGE") == 0);
    CHECK(strcmp(dspprot_static_err_str(DSPPROT_STATIC_E_PROTECT), "E_PROTECT") == 0);
    return 0;
}

static dspchain_filter_t gd_filter(dspchain_ftype_t t, double f, double q, double g)
{
    dspchain_filter_t x;
    memset(&x, 0, sizeof(x));
    x.type = t;
    x.f_hz = f;
    x.q = q;
    x.gain_db = g;
    return x;
}

static int gd_case(const dspchain_filter_t *f, size_t n, double want, int pass)
{
    double gd = 99.0;
    dspprot_cfg_t p;
    CHECK(dspprot_static_group_delay_ms(f, n, DSPPROT_GD_F_HZ, &gd) == DSPPROT_STATIC_OK);
    CHECK(fabs(gd - want) <= 0.02);
    memset(&p, 0, sizeof(p));
    p.n_outputs = 1U;
    p.out[0].n_weighting = (uint8_t)n;
    for (size_t i = 0U; i < n; i++) {
        p.out[0].weighting[i] = f[i];
    }
    CHECK((dspprot_static_check_gd(&p) == DSPPROT_STATIC_OK) == (pass != 0));
    if (!pass) {
        CHECK(dspprot_static_check_gd(&p) == DSPPROT_STATIC_E_PROTECT);
    }
    return 0;
}

static int test_group_delay(void)
{
    const double q = 0.7071;
    dspchain_filter_t f[2];
    double gd = 0.0;
    CHECK(fabs(DSPPROT_GD_MAX_MS - 10.0) < 1e-12);
    CHECK(gd_case(NULL, 0U, 0.0, 1) == 0);
    f[0] = gd_filter(DSPCHAIN_F_LP2, 30.0, q, 0.0);
    CHECK(gd_case(f, 1U, 9.0495, 1) == 0);
    f[0] = gd_filter(DSPCHAIN_F_LP2, 50.0, q, 0.0);
    CHECK(gd_case(f, 1U, 5.0915, 1) == 0);
    f[0] = gd_filter(DSPCHAIN_F_LP2, 80.0, q, 0.0);
    CHECK(gd_case(f, 1U, 2.9777, 1) == 0);
    f[0] = gd_filter(DSPCHAIN_F_LP2, 25.0, q, 0.0);
    CHECK(gd_case(f, 1U, 10.4747, 0) == 0);
    f[0] = gd_filter(DSPCHAIN_F_LP2, 20.0, q, 0.0);
    CHECK(gd_case(f, 1U, 11.2539, 0) == 0);
    f[0] = gd_filter(DSPCHAIN_F_LP2, 30.0, q, 0.0);
    f[1] = f[0];
    CHECK(gd_case(f, 2U, 18.0991, 0) == 0);
    f[0] = gd_filter(DSPCHAIN_F_LP1, 20.0, q, 0.0);
    CHECK(gd_case(f, 1U, 3.9789, 1) == 0);
    f[0] = gd_filter(DSPCHAIN_F_PEQ, 1000.0, 1.0, 6.0);
    CHECK(gd_case(f, 1U, -0.1120, 1) == 0);
    CHECK(dspprot_static_group_delay_ms(NULL, 1U, 20.0, &gd) == DSPPROT_STATIC_E_PARAM);
    CHECK(dspprot_static_group_delay_ms(f, 1U, 20.0, NULL) == DSPPROT_STATIC_E_PARAM);
    CHECK(dspprot_static_check_gd(NULL) == DSPPROT_STATIC_E_PARAM);
    f[0] = gd_filter(DSPCHAIN_F_LP2, 5.0, q, 0.0);
    CHECK(dspprot_static_group_delay_ms(f, 1U, 20.0, &gd) == DSPPROT_STATIC_E_RANGE);
    return 0;
}

/* V2-08d: the chunked walk gives bit-identical grid points and the same maximum as one whole-grid
 * evaluation, including a peak placed at a chunk boundary (k = 64). */
static int test_chunks(void)
{
    static double g[DSPPROT_STATIC_GRID_POINTS];
    static double b[DSPPROT_STATIC_GRID_POINTS];
    dspprot_static_grid(g);
    for (uint32_t k = 0U; k < DSPPROT_STATIC_GRID_POINTS; k++) {
        const double h = dspprot_static_grid_hz(k);
        CHECK(memcmp(&h, &g[k], sizeof h) == 0);
    }
    CHECK(dspprot_static_grid_hz(DSPPROT_STATIC_GRID_POINTS) == 0.0);
    const dspchain_filter_t f[1] = { peq(g[DSPPROT_STATIC_CHUNK], 6.0) };
    dspchain_cfg_t c;
    make_cfg(&c, f, 1U, -1.0);
    CHECK(dspprot_static_bound_db(&c, 0U, g, DSPPROT_STATIC_GRID_POINTS, b) == DSPPROT_STATIC_OK);
    double whole = -400.0;
    for (size_t k = 0U; k < DSPPROT_STATIC_GRID_POINTS; k++) {
        whole = (b[k] > whole) ? b[k] : whole;
    }
    dspprot_static_limits_t l;
    for (size_t i = 0U; i < DSPCHAIN_NUM_SLOTS; i++) {
        l.cap_db[i] = 18.0;
    }
    l.limit_db = 18.0;
    l.limit_given = true;
    double mx[DSPCHAIN_MAX_OUTPUTS];
    CHECK(dspprot_static_check(&c, &l, mx) == DSPPROT_STATIC_OK);
    CHECK(memcmp(&mx[0], &whole, sizeof whole) == 0);
    l.limit_db = whole - 0.001;
    l.limit_given = true;
    CHECK(dspprot_static_check(&c, &l, mx) == DSPPROT_STATIC_E_PROTECT); /* S6: still rejected */
    return 0;
}

/* ADR 0017 (amended 2026-12-04): caps up to +24 dB; without a config limit each output keeps its
 * own cap; S6: above the cap, and caps or limits above +24 dB, are still rejected. */
static int test_cap24(void)
{
    dspchain_filter_t lt;
    memset(&lt, 0, sizeof(lt));
    lt.type = DSPCHAIN_F_LT;
    lt.f_hz = 100.0;
    lt.q = 0.7071;
    lt.fp_hz = 20.0;
    lt.qp = 0.5;
    dspchain_cfg_t c;
    dspprot_static_limits_t l;
    double mx[DSPCHAIN_MAX_OUTPUTS];
    make_cfg(&c, &lt, 1U, 0.0);
    for (size_t i = 0U; i < DSPCHAIN_NUM_SLOTS; i++) {
        l.cap_db[i] = 24.0;
    }
    l.limit_db = 0.0;
    l.limit_given = false;
    CHECK(dspprot_static_check(&c, &l, mx) == DSPPROT_STATIC_OK);
    CHECK(mx[0] > DSPPROT_STATIC_WARN_DB);
    printf("lt 100 Hz -> 20 Hz peak %.2f dB under a 24 dB cap: accepted, above the 18 dB warning\n", mx[0]);
    l.cap_db[0] = 18.0; /* default record cap still rejects it */
    CHECK(dspprot_static_check(&c, &l, mx) == DSPPROT_STATIC_E_PROTECT);
    l.cap_db[0] = 24.5;
    CHECK(dspprot_static_check(&c, &l, mx) == DSPPROT_STATIC_E_PROTECT);
    l.cap_db[0] = 24.0;
    l.limit_given = true;
    l.limit_db = 24.5;
    CHECK(dspprot_static_check(&c, &l, mx) == DSPPROT_STATIC_E_PROTECT);
    l.limit_db = 20.0;
    CHECK(dspprot_static_check(&c, &l, mx) == DSPPROT_STATIC_E_PROTECT);
    /* Two +12 dB boosts at one frequency plus +3 dB gain (27 dB) fail even a 24 dB cap. */
    const dspchain_filter_t b2[2] = { peq(1000.0, 12.0), peq(1000.0, 12.0) };
    CHECK(run_vec(b2, 2U, 3.0, 24.0, 24.0, DSPPROT_STATIC_E_PROTECT, 26.9996, 1) == 0);
    /* A lower cap on one slot no longer needs a config limit: slot 0 cap 6, others 24. */
    make_cfg(&c, NULL, 0U, 0.0);
    l.limit_given = false;
    l.cap_db[0] = 6.0;
    CHECK(dspprot_static_check(&c, &l, mx) == DSPPROT_STATIC_OK);
    c.out[0].gain_db = 7.0;
    CHECK(dspprot_static_check(&c, &l, mx) == DSPPROT_STATIC_E_PROTECT);
    return 0;
}

int main(void)
{
    if (test_vectors() != 0 || test_grid() != 0 || test_examples() != 0 || test_limits() != 0 ||
        test_group_delay() != 0 || test_chunks() != 0 || test_lt_cap() != 0 ||
        test_cap24() != 0) {
        return 1;
    }
    puts("PASS: test_dspprot_static");
    return 0;
}
