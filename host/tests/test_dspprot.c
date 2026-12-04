/*
 * PROT-DSP host test: dspprot (ADR 0021, ADR 0014 section 3).
 * Golden vectors: tools/protection_dsp_vectors.json written by
 * tools/protection_dsp_ref.py; analytic cases derive every expectation from
 * the constants in dspprot.h.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "dspchain.h"
#include "dspprot.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

#define FS 48000.0
#define PI_D 3.141592653589793
#define L_SAMPLES ((size_t)XOVER_LIMITER_LOOKAHEAD_SAMPLES)
#define A_SAMPLES ((size_t)XOVER_LIMITER_ATTACK_SAMPLES)
#define MAX_N 96000U
#define ARENA_WORDS 16384U /* 128 KB */
#define FLOAT_TOL 1e-5     /* analytic cases, full scale 1.0 */

static uint64_t g_arena[ARENA_WORDS];
static float g_x[DSPCHAIN_NUM_SLOTS][MAX_N];
static float g_y[DSPCHAIN_NUM_SLOTS][MAX_N];
static float g_y2[DSPCHAIN_NUM_SLOTS][MAX_N];

static double db_lin(double db)
{
    return pow(10.0, db / 20.0);
}

static void default_out(dspprot_out_cfg_t *o, uint8_t slot)
{
    memset(o, 0, sizeof(*o));
    o->slot = slot;
    o->n_weighting = 0U;
    o->peak_threshold_dbfs = 0.0;
    o->hold_ms = 10.0;
    o->n_thermal = 1U;
    o->thermal[0].rms_threshold_dbfs = 0.0;
    o->thermal[0].rms_tau_ms = 1000.0;
    o->release_ms = 100.0;
    o->ceiling_dbfs = 0.0;
}

static void one_output(dspprot_cfg_t *c, uint8_t slot)
{
    memset(c, 0, sizeof(*c));
    c->n_outputs = 1U;
    default_out(&c->out[0], slot);
}

static dspprot_t *build(const dspprot_cfg_t *c)
{
    dspprot_t *p = NULL;
    size_t used = 0U;
    if (dspprot_build(c, g_arena, sizeof(g_arena), &p, &used) != DSPPROT_OK) {
        return NULL;
    }
    return p;
}

/* Runs n samples through the hook in blocks of `block` frames. */
static void run(dspprot_t *p, float x[DSPCHAIN_NUM_SLOTS][MAX_N],
                float y[DSPCHAIN_NUM_SLOTS][MAX_N], size_t n, size_t block,
                uint32_t slot_mask)
{
    float buf[DSPCHAIN_NUM_SLOTS][DSPCHAIN_BLOCK_FRAMES];
    float *const bp[DSPCHAIN_NUM_SLOTS] = { buf[0], buf[1], buf[2], buf[3], buf[4], buf[5] };

    for (size_t pos = 0U; pos < n; pos += block) {
        const size_t m = (n - pos < block) ? (n - pos) : block;
        for (size_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
            memcpy(buf[s], &x[s][pos], m * sizeof(float));
        }
        dspprot_process(p, bp, slot_mask, m);
        for (size_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
            memcpy(&y[s][pos], buf[s], m * sizeof(float));
        }
    }
}

static void clear_x(void)
{
    memset(g_x, 0, sizeof(g_x));
}

static void fill_dc(float *x, size_t n, float v)
{
    for (size_t i = 0U; i < n; ++i) {
        x[i] = v;
    }
}

/* Same formula and evaluation order as make_signal() in the reference. */
static void add_sine(double *acc, size_t start, size_t len, double amp, double f_hz)
{
    for (size_t k = start; k < start + len; ++k) {
        acc[k] += amp * sin(2.0 * PI_D * f_hz * (double)(k - start) / FS);
    }
}

static void sine_signal(float *x, size_t n, size_t start, size_t len, double amp, double f_hz)
{
    static double acc[MAX_N];
    memset(acc, 0, sizeof(acc));
    add_sine(acc, start, len, amp, f_hz);
    for (size_t i = 0U; i < n; ++i) {
        x[i] = (float)acc[i];
    }
}

/* ---------- build and validation ---------- */

static int expect_build(const dspprot_cfg_t *c, dspprot_err_t want)
{
    dspprot_t *p = NULL;
    size_t used = 0U;
    memset(g_arena, 0xA5, sizeof(g_arena));
    const dspprot_err_t rc = dspprot_build(c, g_arena, sizeof(g_arena), &p, &used);
    if (rc != want) {
        fprintf(stderr, "  build rc %d, want %d\n", (int)rc, (int)want);
        return 0;
    }
    if (want != DSPPROT_OK) {
        const uint8_t *b = (const uint8_t *)g_arena;
        for (size_t i = 0U; i < sizeof(g_arena); ++i) {
            if (b[i] != 0xA5U) {
                fprintf(stderr, "  arena byte %u changed on failure\n", (unsigned)i);
                return 0;
            }
        }
    }
    return 1;
}

static int test_constants(void)
{
    CHECK(XOVER_LIMITER_LOOKAHEAD_SAMPLES == 12U * 48U);
    CHECK(XOVER_LIMITER_ATTACK_SAMPLES == 2U * 48U);
    CHECK(DSPPROT_HOLD_MIN_SAMPLES == 481U);
    CHECK(DSPCHAIN_BLOCK_FRAMES <= DSPPROT_RMS_DECIM);
    return 0;
}

static int test_build_rejects(void)
{
    dspprot_cfg_t c;
    dspprot_t *p = NULL;
    size_t used = 0U;
    size_t bytes = 0U;

    one_output(&c, 0U);
    CHECK(expect_build(&c, DSPPROT_OK));
    CHECK(dspprot_build(NULL, g_arena, sizeof(g_arena), &p, &used) == DSPPROT_E_PARAM);
    CHECK(dspprot_build(&c, NULL, sizeof(g_arena), &p, &used) == DSPPROT_E_PARAM);
    CHECK(dspprot_build(&c, g_arena, sizeof(g_arena), NULL, &used) == DSPPROT_E_PARAM);
    CHECK(dspprot_build(&c, g_arena, sizeof(g_arena), &p, NULL) == DSPPROT_E_PARAM);
    CHECK(dspprot_size(NULL, &bytes) == DSPPROT_E_PARAM);
    CHECK(dspprot_size(&c, NULL) == DSPPROT_E_PARAM);

#define REJECT(stmt, code) do { one_output(&c, 0U); stmt; CHECK(expect_build(&c, code)); } while (0)
    REJECT(c.n_outputs = 0U, DSPPROT_E_PARAM);
    REJECT(c.n_outputs = 7U, DSPPROT_E_PARAM);
    REJECT(c.out[0].slot = 6U, DSPPROT_E_PARAM);
    REJECT((c.n_outputs = 2U, default_out(&c.out[1], 0U)), DSPPROT_E_PARAM);
    REJECT(c.out[0].n_weighting = 5U, DSPPROT_E_PARAM);
    REJECT(c.out[0].n_thermal = 0U, DSPPROT_E_PARAM);
    REJECT(c.out[0].n_thermal = 3U, DSPPROT_E_PARAM);
    REJECT(c.out[0].peak_threshold_dbfs = 0.01, DSPPROT_E_RANGE);
    REJECT(c.out[0].peak_threshold_dbfs = -120.01, DSPPROT_E_RANGE);
    REJECT(c.out[0].peak_threshold_dbfs = NAN, DSPPROT_E_RANGE);
    REJECT(c.out[0].hold_ms = -0.01, DSPPROT_E_RANGE);
    REJECT(c.out[0].hold_ms = 100.01, DSPPROT_E_RANGE);
    REJECT(c.out[0].release_ms = 19.99, DSPPROT_E_RANGE);
    REJECT(c.out[0].release_ms = 5000.01, DSPPROT_E_RANGE);
    REJECT(c.out[0].release_ms = INFINITY, DSPPROT_E_RANGE);
    REJECT(c.out[0].ceiling_dbfs = 0.01, DSPPROT_E_RANGE);
    REJECT(c.out[0].ceiling_dbfs = -120.01, DSPPROT_E_RANGE);
    REJECT(c.out[0].thermal[0].rms_threshold_dbfs = 0.01, DSPPROT_E_RANGE);
    REJECT(c.out[0].thermal[0].rms_tau_ms = 99.99, DSPPROT_E_RANGE);
    REJECT(c.out[0].thermal[0].rms_tau_ms = 60000.01, DSPPROT_E_RANGE);
    REJECT((c.out[0].n_thermal = 2U, c.out[0].thermal[1] = c.out[0].thermal[0]), DSPPROT_E_RANGE);
    REJECT((c.out[0].n_thermal = 2U, c.out[0].thermal[1].rms_tau_ms = 500.0,
            c.out[0].thermal[1].rms_threshold_dbfs = -3.0), DSPPROT_E_RANGE);
    REJECT((c.out[0].n_weighting = 1U,
            c.out[0].weighting[0] = (dspchain_filter_t){ DSPCHAIN_F_LP2, 19.0, 0.7, 0.0, 0.0, 0.0 }),
           DSPPROT_E_RANGE);
    REJECT((c.out[0].n_weighting = 1U,
            c.out[0].weighting[0] = (dspchain_filter_t){ DSPCHAIN_F_LP2, 50.0, 0.7, 1.0, 0.0, 0.0 }),
           DSPPROT_E_RANGE);
    /* links */
    REJECT((c.n_outputs = 2U, default_out(&c.out[1], 3U), c.n_links = 1U,
            c.links[0].n = 1U, c.links[0].slots[0] = 0U), DSPPROT_E_PARAM);
    REJECT((c.n_outputs = 2U, default_out(&c.out[1], 3U), c.n_links = 1U,
            c.links[0].n = 2U, c.links[0].slots[0] = 0U, c.links[0].slots[1] = 4U),
           DSPPROT_E_PARAM);
    REJECT((c.n_outputs = 2U, default_out(&c.out[1], 3U), c.n_links = 1U,
            c.links[0].n = 2U, c.links[0].slots[0] = 0U, c.links[0].slots[1] = 0U),
           DSPPROT_E_PARAM);
    REJECT((c.n_outputs = 3U, default_out(&c.out[1], 3U), default_out(&c.out[2], 4U),
            c.n_links = 2U, c.links[0].n = 2U, c.links[0].slots[0] = 0U, c.links[0].slots[1] = 3U,
            c.links[1].n = 2U, c.links[1].slots[0] = 4U, c.links[1].slots[1] = 3U),
           DSPPROT_E_PARAM);
    REJECT(c.n_links = 5U, DSPPROT_E_PARAM);
    REJECT((c.n_outputs = 2U, default_out(&c.out[1], 3U), c.n_links = 1U,
            c.links[0].n = 7U), DSPPROT_E_PARAM);
#undef REJECT

    /* arena: misaligned, one byte short; size equals used */
    one_output(&c, 0U);
    CHECK(dspprot_size(&c, &bytes) == DSPPROT_OK);
    CHECK(dspprot_build(&c, (uint8_t *)g_arena + 1, bytes, &p, &used) == DSPPROT_E_PARAM);
    memset(g_arena, 0xA5, sizeof(g_arena));
    CHECK(dspprot_build(&c, g_arena, bytes - 1U, &p, &used) == DSPPROT_E_NOMEM);
    CHECK(((const uint8_t *)g_arena)[0] == 0xA5U);
    CHECK(dspprot_build(&c, g_arena, bytes, &p, &used) == DSPPROT_OK);
    CHECK(used == bytes);
    CHECK(dspprot_slot_mask(p) == 0x01U);
    return 0;
}

static int test_size_and_ceilings(void)
{
    dspprot_cfg_t c;
    size_t bytes = 0U;
    float ceil_lin[DSPCHAIN_NUM_SLOTS];

    memset(&c, 0, sizeof(c));
    c.n_outputs = (uint8_t)DSPCHAIN_MAX_OUTPUTS;
    for (uint8_t s = 0U; s < DSPCHAIN_MAX_OUTPUTS; ++s) {
        default_out(&c.out[s], s);
        c.out[s].n_weighting = (uint8_t)DSPPROT_MAX_WEIGHTING;
        for (uint8_t k = 0U; k < DSPPROT_MAX_WEIGHTING; ++k) {
            c.out[s].weighting[k] = (dspchain_filter_t){ DSPCHAIN_F_PEQ, 100.0 * (k + 1U), 1.0, -3.0, 0.0, 0.0 };
        }
        c.out[s].n_thermal = 2U;
        c.out[s].thermal[1].rms_threshold_dbfs = -6.0;
        c.out[s].thermal[1].rms_tau_ms = 20000.0;
    }
    c.out[2].ceiling_dbfs = -6.0;
    CHECK(dspprot_size(&c, &bytes) == DSPPROT_OK);
    CHECK(bytes == dspprot_size_max());
    printf("  worst-case arena (6 slots): %u bytes\n", (unsigned)bytes);
    CHECK(bytes <= 64U * 1024U);
    CHECK(bytes <= sizeof(g_arena));

    dspprot_t *p = build(&c);
    CHECK(p != NULL);
    CHECK(dspprot_slot_mask(p) == 0x3FU);
    CHECK(dspprot_ceilings(p, ceil_lin) == DSPPROT_OK);
    CHECK(fabs((double)ceil_lin[2] - db_lin(-6.0)) < 1e-7);
    CHECK(ceil_lin[0] == 1.0f);
    CHECK(dspprot_ceilings(NULL, ceil_lin) == DSPPROT_E_PARAM);

    one_output(&c, 4U);
    c.out[0].ceiling_dbfs = -3.0;
    p = build(&c);
    CHECK(p != NULL);
    CHECK(dspprot_slot_mask(p) == 0x10U);
    CHECK(dspprot_ceilings(p, ceil_lin) == DSPPROT_OK);
    CHECK(ceil_lin[0] == 1.0f && ceil_lin[3] == 1.0f && ceil_lin[5] == 1.0f);
    CHECK(fabs((double)ceil_lin[4] - db_lin(-3.0)) < 1e-7);
    return 0;
}

/* ---------- analytic cases ---------- */

static int test_below_threshold_exact_delay(void)
{
    dspprot_cfg_t c;
    const size_t n = 4800U;
    one_output(&c, 1U);
    c.out[0].peak_threshold_dbfs = -3.0;
    for (size_t block = 64U; block >= 37U; block -= 27U) {
        dspprot_t *p = build(&c);
        CHECK(p != NULL);
        clear_x();
        sine_signal(g_x[1], n, 0U, n, 0.5, 1000.0);
        run(p, g_x, g_y, n, block, 0x3FU);
        for (size_t i = 0U; i < n; ++i) {
            const float want = (i < L_SAMPLES) ? 0.0f : g_x[1][i - L_SAMPLES];
            CHECK(g_y[1][i] == want);
        }
    }
    return 0;
}

static int test_flat_never_exceeds_threshold(void)
{
    static const double holds[3] = { 0.0, 1.0, 17.0 };
    static const double freqs[3] = { 40.0, 200.0, 3000.0 };
    const size_t n = 14400U;
    dspprot_cfg_t c;
    const double thr = db_lin(-6.0);
    double worst = 0.0;

    for (size_t h = 0U; h < 3U; ++h) {
        for (size_t f = 0U; f < 3U; ++f) {
            one_output(&c, 0U);
            c.out[0].peak_threshold_dbfs = -6.0;
            c.out[0].hold_ms = holds[h];
            c.out[0].release_ms = 20.0;
            dspprot_t *p = build(&c);
            CHECK(p != NULL);
            clear_x();
            sine_signal(g_x[0], n, 1000U, 9000U, 0.9, freqs[f]);
            run(p, g_x, g_y, n, 64U, 0x01U);
            for (size_t i = 0U; i < n; ++i) {
                const double a = fabs((double)g_y[0][i]);
                worst = (a > worst) ? a : worst;
            }
        }
    }
    printf("  flat weighting: max |y| %.9f, threshold %.9f\n", worst, thr);
    CHECK(worst <= thr * (1.0 + FLOAT_TOL));
    return 0;
}

static int test_never_exceeds_ceiling(void)
{
    dspprot_cfg_t c;
    const size_t n = 9600U;
    one_output(&c, 5U);
    c.out[0].ceiling_dbfs = -6.0;
    /* thermal and peak at 0 dBFS; input +12 dB over full scale */
    dspprot_t *p = build(&c);
    CHECK(p != NULL);
    float ceil_lin[DSPCHAIN_NUM_SLOTS];
    CHECK(dspprot_ceilings(p, ceil_lin) == DSPPROT_OK);
    clear_x();
    sine_signal(g_x[5], n, 0U, n, 4.0, 997.0);
    run(p, g_x, g_y, n, 64U, 0x20U);
    for (size_t i = 0U; i < n; ++i) {
        CHECK(g_y[5][i] <= ceil_lin[5] && g_y[5][i] >= -ceil_lin[5]);
    }
    return 0;
}

static int test_dc_steady_state(void)
{
    dspprot_cfg_t c;
    const size_t n = 4800U;
    one_output(&c, 2U);
    c.out[0].peak_threshold_dbfs = -12.0;
    c.out[0].hold_ms = 0.0;
    dspprot_t *p = build(&c);
    CHECK(p != NULL);
    clear_x();
    fill_dc(g_x[2], n, 0.5f);
    run(p, g_x, g_y, n, 37U, 0x3FU);
    CHECK(fabs((double)g_y[2][n - 1U] - db_lin(-12.0)) <= FLOAT_TOL);
    return 0;
}

static int test_thermal_steady_state(void)
{
    dspprot_cfg_t c;
    const size_t n = 96000U;
    const double amp = 0.5;
    one_output(&c, 3U);
    c.out[0].n_thermal = 2U;
    c.out[0].thermal[0].rms_threshold_dbfs = -12.0;
    c.out[0].thermal[0].rms_tau_ms = 100.0;
    c.out[0].thermal[1].rms_threshold_dbfs = -15.0;
    c.out[0].thermal[1].rms_tau_ms = 400.0;
    dspprot_t *p = build(&c);
    CHECK(p != NULL);
    clear_x();
    sine_signal(g_x[3], n, 0U, n, amp, 997.0);
    run(p, g_x, g_y, n, 64U, 0x08U);
    /* RMS of the last 0.1 s of output against the stage-2 threshold */
    double ss = 0.0;
    for (size_t i = n - 4800U; i < n; ++i) {
        ss += (double)g_y[3][i] * (double)g_y[3][i];
    }
    const double rms_db = 10.0 * log10(ss / 4800.0);
    printf("  thermal: output RMS %.4f dBFS, stage-2 threshold -15 dBFS\n", rms_db);
    CHECK(fabs(rms_db - (-15.0)) <= 0.1);
    return 0;
}

static int test_hold_and_release(void)
{
    static const double holds[2] = { 0.0, 20.0 };
    const size_t n = 48000U;
    const double full = db_lin(-20.0);
    dspprot_cfg_t c;

    for (size_t h = 0U; h < 2U; ++h) {
        one_output(&c, 0U);
        c.out[0].peak_threshold_dbfs = -20.0;
        c.out[0].hold_ms = holds[h];
        c.out[0].release_ms = 50.0;
        dspprot_t *p = build(&c);
        CHECK(p != NULL);
        clear_x();
        fill_dc(g_x[0], n, 0.01f);
        g_x[0][1000] = 1.0f;
        run(p, g_x, g_y, n, 64U, 0x01U);

        /* gain computed at detection time k is y[k] / x[k - L] (x = 0.01
         * except at 1000) */
        static double g[48000];
        for (size_t k = L_SAMPLES; k < n; ++k) {
            g[k] = (double)g_y[0][k] / (double)g_x[0][k - L_SAMPLES];
        }
        size_t hold = (size_t)floor(holds[h] * 48.0 + 0.5);
        hold = (hold > DSPPROT_HOLD_MIN_SAMPLES) ? hold : DSPPROT_HOLD_MIN_SAMPLES;
        CHECK(g[999] == 1.0);
        CHECK(g[1000] < 1.0);
        for (size_t k = 1000U + A_SAMPLES - 1U; k < 1000U + hold; ++k) {
            CHECK(fabs(g[k] - full) <= FLOAT_TOL);
        }
        /* release: once the attack windows are back at 1, 1 - g decays by
         * exp(-1) every release_ms */
        size_t rise = 1000U + A_SAMPLES;
        while (g[rise] <= full + 1e-6) {
            ++rise;
        }
        const size_t k0 = rise + 2U * A_SAMPLES;
        const size_t n_rel = 50U * 48U;
        const double ratio = (1.0 - g[k0 + n_rel]) / (1.0 - g[k0]);
        CHECK(k0 + n_rel < n);
        printf("  hold %.0f ms: reduced %u samples, release ratio %.6f (exp(-1) %.6f)\n",
               holds[h], (unsigned)(rise - 1000U), ratio, exp(-1.0));
        CHECK(rise - 1000U >= hold);
        CHECK(fabs(ratio - exp(-1.0)) <= 1e-3);
        CHECK(g_y[0][n - 1U] == g_x[0][n - 1U - L_SAMPLES]); /* back to exactly 1 */
    }
    return 0;
}

/* A 5 s release must still end at exactly unity gain in float32 (the
 * release runs on the attenuation depth; a one-pole on g would stall). */
static int test_long_release_reaches_unity(void)
{
    dspprot_cfg_t c;
    float buf[DSPCHAIN_NUM_SLOTS][DSPCHAIN_BLOCK_FRAMES];
    float *const bp[DSPCHAIN_NUM_SLOTS] = { buf[0], buf[1], buf[2], buf[3], buf[4], buf[5] };
    const size_t blocks = (size_t)(80.0 * FS) / DSPCHAIN_BLOCK_FRAMES; /* 16 release taus */

    one_output(&c, 0U);
    c.out[0].peak_threshold_dbfs = -20.0;
    c.out[0].release_ms = DSPPROT_RELEASE_MS_MAX;
    dspprot_t *p = build(&c);
    CHECK(p != NULL);
    for (size_t b = 0U; b < blocks; ++b) {
        fill_dc(buf[0], DSPCHAIN_BLOCK_FRAMES, 0.01f);
        if (b == 10U) {
            buf[0][5] = 1.0f;
        }
        dspprot_process(p, bp, 0x01U, DSPCHAIN_BLOCK_FRAMES);
    }
    for (size_t i = 0U; i < DSPCHAIN_BLOCK_FRAMES; ++i) {
        CHECK(buf[0][i] == 0.01f);
    }
    return 0;
}

static int test_link_dc(void)
{
    dspprot_cfg_t c;
    const size_t n = 4800U;
    memset(&c, 0, sizeof(c));
    c.n_outputs = 3U;
    default_out(&c.out[0], 0U);
    default_out(&c.out[1], 3U);
    default_out(&c.out[2], 4U);
    for (size_t i = 0U; i < 3U; ++i) {
        c.out[i].peak_threshold_dbfs = -6.0;
    }
    c.n_links = 1U;
    c.links[0].n = 2U;
    c.links[0].slots[0] = 3U;
    c.links[0].slots[1] = 0U;
    dspprot_t *p = build(&c);
    CHECK(p != NULL);
    clear_x();
    fill_dc(g_x[0], n, 0.8f);
    fill_dc(g_x[3], n, 0.1f);
    fill_dc(g_x[4], n, 0.1f);
    run(p, g_x, g_y, n, 64U, 0x3FU);
    const double gain = db_lin(-6.0) / 0.8;
    CHECK(fabs((double)g_y[0][n - 1U] - db_lin(-6.0)) <= FLOAT_TOL);
    CHECK(fabs((double)g_y[3][n - 1U] - 0.1 * gain) <= FLOAT_TOL);
    CHECK(g_y[4][n - 1U] == 0.1f); /* not linked, below threshold */
    return 0;
}

static int test_slot_mask_and_bad_calls(void)
{
    dspprot_cfg_t c;
    float buf[DSPCHAIN_NUM_SLOTS][DSPCHAIN_BLOCK_FRAMES + 1U];
    float *const bp[DSPCHAIN_NUM_SLOTS] = { buf[0], buf[1], buf[2], buf[3], buf[4], buf[5] };

    memset(&c, 0, sizeof(c));
    c.n_outputs = 2U;
    default_out(&c.out[0], 1U);
    default_out(&c.out[1], 2U);
    c.out[1].ceiling_dbfs = -6.0;
    dspprot_t *p = build(&c);
    CHECK(p != NULL);

    for (size_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
        fill_dc(buf[s], DSPCHAIN_BLOCK_FRAMES, 0.25f);
    }
    /* slot 2 covered but not in slot_mask; slots 0, 3..5 not covered */
    dspprot_process(p, bp, 0x3BU, DSPCHAIN_BLOCK_FRAMES);
    for (size_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
        for (size_t i = 0U; i < DSPCHAIN_BLOCK_FRAMES; ++i) {
            CHECK(buf[s][i] == ((s == 1U) ? 0.0f : 0.25f)); /* slot 1 still in its delay */
        }
    }
    /* bad frame counts zero the covered slots (fail closed) */
    for (size_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
        fill_dc(buf[s], DSPCHAIN_BLOCK_FRAMES + 1U, 0.25f);
    }
    dspprot_process(p, bp, 0x3FU, 0U);
    CHECK(buf[1][0] == 0.25f);
    dspprot_process(p, bp, 0x3FU, DSPCHAIN_BLOCK_FRAMES + 1U);
    CHECK(buf[1][0] == 0.0f && buf[2][DSPCHAIN_BLOCK_FRAMES] == 0.0f);
    CHECK(buf[0][0] == 0.25f && buf[5][0] == 0.25f);
    dspprot_process(NULL, bp, 0x3FU, DSPCHAIN_BLOCK_FRAMES);
    dspprot_process(p, NULL, 0x3FU, DSPCHAIN_BLOCK_FRAMES);
    CHECK(dspprot_reset(NULL) == DSPPROT_E_PARAM);
    CHECK(dspprot_slot_mask(NULL) == 0U);
    return 0;
}

static int test_nan_then_reset(void)
{
    dspprot_cfg_t c;
    const size_t n = 9600U;
    one_output(&c, 0U);
    c.out[0].peak_threshold_dbfs = -6.0;
    c.out[0].release_ms = 20.0;
    c.out[0].n_thermal = 2U;
    c.out[0].thermal[0].rms_threshold_dbfs = -6.0;
    c.out[0].thermal[0].rms_tau_ms = 100.0;
    c.out[0].thermal[1].rms_threshold_dbfs = -9.0;
    c.out[0].thermal[1].rms_tau_ms = 200.0;
    c.out[0].n_weighting = 1U;
    c.out[0].weighting[0] = (dspchain_filter_t){ DSPCHAIN_F_LP2, 200.0, 0.7071067811865476, 0.0, 0.0, 0.0 };
    dspprot_t *p = build(&c);
    CHECK(p != NULL);

    /* fresh reference run */
    clear_x();
    sine_signal(g_x[0], n, 0U, n, 0.3, 100.0);
    run(p, g_x, g_y2, n, 64U, 0x01U);

    /* poison: NaN and Inf in the detector and the delay line */
    CHECK(dspprot_reset(p) == DSPPROT_OK);
    clear_x();
    g_x[0][10] = NAN;
    g_x[0][20] = INFINITY;
    run(p, g_x, g_y, n, 64U, 0x01U);
    /* the poison leaves the delay line after L samples; output stays finite
     * afterwards (the engine faults on the non-finite samples themselves) */
    for (size_t i = L_SAMPLES + 21U; i < n; ++i) {
        CHECK(isfinite(g_y[0][i]));
    }
    /* reset restores the fresh state exactly */
    CHECK(dspprot_reset(p) == DSPPROT_OK);
    sine_signal(g_x[0], n, 0U, n, 0.3, 100.0);
    run(p, g_x, g_y, n, 64U, 0x01U);
    CHECK(memcmp(g_y[0], g_y2[0], n * sizeof(float)) == 0);
    return 0;
}

static int test_segmentation_invariant(void)
{
    dspprot_cfg_t c;
    const size_t n = 9600U;
    one_output(&c, 0U);
    c.out[0].peak_threshold_dbfs = -10.0;
    c.out[0].n_thermal = 2U;
    c.out[0].thermal[1].rms_threshold_dbfs = -12.0;
    c.out[0].thermal[1].rms_tau_ms = 2000.0;
    dspprot_t *p = build(&c);
    CHECK(p != NULL);
    clear_x();
    sine_signal(g_x[0], n, 100U, 8000U, 0.7, 450.0);
    run(p, g_x, g_y, n, 64U, 0x01U);
    for (size_t block = 1U; block <= 37U; block += 18U) {
        CHECK(dspprot_reset(p) == DSPPROT_OK);
        run(p, g_x, g_y2, n, block, 0x01U);
        CHECK(memcmp(g_y[0], g_y2[0], n * sizeof(float)) == 0);
    }
    return 0;
}

/* ---------- engine integration ---------- */

static int test_engine_hook(void)
{
    static uint64_t chain_arena[4096];
    dspchain_cfg_t cc;
    dspchain_t *ch = NULL;
    size_t used = 0U;
    dspengine_t e;
    dspprot_cfg_t c;
    float ceil_lin[DSPCHAIN_NUM_SLOTS];
    float inbuf[DSPCHAIN_BLOCK_FRAMES];
    float out[DSPCHAIN_NUM_SLOTS][DSPCHAIN_BLOCK_FRAMES];
    const float *in[DSPCHAIN_MAX_INPUTS] = { inbuf, NULL, NULL, NULL, NULL, NULL };
    float *const op[DSPCHAIN_NUM_SLOTS] = { out[0], out[1], out[2], out[3], out[4], out[5] };

    memset(&cc, 0, sizeof(cc));
    cc.n_inputs = 1U;
    cc.inputs[0] = 0U;
    cc.n_outputs = 1U;
    cc.out[0].slot = 3U;
    cc.out[0].n_in = 1U;
    cc.out[0].in[0].channel = 0U;
    cc.out[0].in[0].weight = 1.0;
    cc.out[0].polarity = 1;
    CHECK(dspchain_build(&cc, chain_arena, sizeof(chain_arena), &ch, &used) == DSPCHAIN_OK);

    one_output(&c, 3U);
    c.out[0].peak_threshold_dbfs = -12.0;
    dspprot_t *p = build(&c);
    CHECK(p != NULL);
    CHECK(dspprot_ceilings(p, ceil_lin) == DSPPROT_OK);

    dspengine_init(&e);
    CHECK(dspengine_set_protect(&e, dspprot_process, p, dspprot_slot_mask(p), ceil_lin,
                                XOVER_LIMITER_LOOKAHEAD_SAMPLES) == DSPCHAIN_OK);
    CHECK(dspengine_request_activate(&e, ch) == DSPCHAIN_OK);
    fill_dc(inbuf, DSPCHAIN_BLOCK_FRAMES, 0.5f);
    for (size_t b = 0U; b < 100U; ++b) {
        dspengine_process(&e, in, op, DSPCHAIN_BLOCK_FRAMES);
    }
    CHECK(dspengine_state(&e) == DSPENGINE_RUN);
    CHECK(fabs((double)out[3][DSPCHAIN_BLOCK_FRAMES - 1U] - db_lin(-12.0)) <= FLOAT_TOL);
    CHECK(out[0][0] == 0.0f);
    return 0;
}

/* ---------- golden vectors ---------- */

static char *read_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        return NULL;
    }
    if (fseek(f, 0L, SEEK_END) != 0) {
        (void)fclose(f);
        return NULL;
    }
    const long len = ftell(f);
    if (len <= 0L || fseek(f, 0L, SEEK_SET) != 0) {
        (void)fclose(f);
        return NULL;
    }
    char *buf = malloc((size_t)len + 1U);
    if (buf != NULL) {
        const size_t got = fread(buf, 1U, (size_t)len, f);
        buf[got] = '\0';
    }
    (void)fclose(f);
    return buf;
}

static double num(const cJSON *o, const char *key)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    return cJSON_IsNumber(v) ? v->valuedouble : NAN;
}

static int ftype(const char *s, dspchain_ftype_t *t)
{
    static const char *const names[] = { "lp1", "hp1", "lp2", "hp2", "peq",
                                         "lshelf", "hshelf", "ap1", "ap2", "notch" };
    for (size_t i = 0U; i < sizeof(names) / sizeof(names[0]); ++i) {
        if (strcmp(s, names[i]) == 0) {
            *t = (dspchain_ftype_t)i;
            return 1;
        }
    }
    return 0;
}

static int load_output(const cJSON *jo, dspprot_out_cfg_t *o, size_t n)
{
    static double acc[MAX_N];
    const cJSON *it;
    memset(o, 0, sizeof(*o));
    o->slot = (uint8_t)num(jo, "slot");
    o->peak_threshold_dbfs = num(jo, "peak_threshold_dbfs");
    o->hold_ms = num(jo, "hold_ms");
    o->release_ms = num(jo, "release_ms");
    o->ceiling_dbfs = num(jo, "ceiling_dbfs");
    cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(jo, "weighting")) {
        dspchain_filter_t *f = &o->weighting[o->n_weighting++];
        CHECK(ftype(cJSON_GetObjectItemCaseSensitive(it, "type")->valuestring, &f->type));
        f->f_hz = num(it, "f_hz");
        f->q = num(it, "q");
        f->gain_db = num(it, "gain_db");
    }
    cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(jo, "thermal")) {
        dspprot_thermal_t *t = &o->thermal[o->n_thermal++];
        t->rms_threshold_dbfs = num(it, "rms_threshold_dbfs");
        t->rms_tau_ms = num(it, "rms_tau_ms");
    }
    memset(acc, 0, sizeof(acc));
    cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(jo, "signal")) {
        const char *kind = cJSON_GetObjectItemCaseSensitive(it, "kind")->valuestring;
        const double amp = num(it, "amp");
        if (strcmp(kind, "impulse") == 0) {
            acc[(size_t)num(it, "at")] += amp;
        } else if (strcmp(kind, "dc") == 0) {
            const size_t st = (size_t)num(it, "start");
            for (size_t k = st; k < st + (size_t)num(it, "len"); ++k) {
                acc[k] += amp;
            }
        } else {
            CHECK(strcmp(kind, "sine") == 0);
            add_sine(acc, (size_t)num(it, "start"), (size_t)num(it, "len"), amp, num(it, "f_hz"));
        }
    }
    for (size_t i = 0U; i < n; ++i) {
        g_x[o->slot][i] = (float)acc[i];
    }
    return 0;
}

static int test_golden(void)
{
    char *text = read_file(DSPPROT_VECTORS_PATH);
    CHECK(text != NULL);
    cJSON *doc = cJSON_Parse(text);
    free(text);
    CHECK(doc != NULL);
    const double tol = num(doc, "tolerance_abs");
    const size_t stride = (size_t)num(doc, "stride");
    const cJSON *consts = cJSON_GetObjectItemCaseSensitive(doc, "constants");
    CHECK(num(consts, "lookahead") == (double)XOVER_LIMITER_LOOKAHEAD_SAMPLES);
    CHECK(num(consts, "attack") == (double)XOVER_LIMITER_ATTACK_SAMPLES);
    CHECK(num(consts, "hold_buckets") == (double)DSPPROT_HOLD_BUCKETS);
    CHECK(num(consts, "rms_decim") == (double)DSPPROT_RMS_DECIM);
    CHECK(num(consts, "hold_min") == (double)DSPPROT_HOLD_MIN_SAMPLES);
    CHECK(tol > 0.0 && stride > 0U);

    const cJSON *v;
    size_t count = 0U;
    cJSON_ArrayForEach(v, cJSON_GetObjectItemCaseSensitive(doc, "vectors")) {
        dspprot_cfg_t c;
        const cJSON *it;
        const size_t n = (size_t)num(v, "n");
        CHECK(n <= MAX_N);
        memset(&c, 0, sizeof(c));
        clear_x();
        cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(v, "outputs")) {
            CHECK(load_output(it, &c.out[c.n_outputs], n) == 0);
            ++c.n_outputs;
        }
        cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(v, "links")) {
            const cJSON *m;
            dspprot_link_t *lk = &c.links[c.n_links++];
            cJSON_ArrayForEach(m, it) {
                lk->slots[lk->n++] = (uint8_t)m->valueint;
            }
        }
        dspprot_t *p = build(&c);
        CHECK(p != NULL);
        run(p, g_x, g_y, n, (size_t)num(v, "block"), 0x3FU);

        double worst = 0.0;
        const cJSON *exp_obj = cJSON_GetObjectItemCaseSensitive(v, "expect");
        const cJSON *slot_arr;
        cJSON_ArrayForEach(slot_arr, exp_obj) {
            const size_t s = (size_t)atoi(slot_arr->string);
            size_t k = 0U;
            const cJSON *e;
            cJSON_ArrayForEach(e, slot_arr) {
                const double d = fabs((double)g_y[s][k * stride] - e->valuedouble);
                worst = (d > worst) ? d : worst;
                ++k;
            }
            CHECK(k == (n + stride - 1U) / stride);
            double peak = 0.0;
            for (size_t i = 0U; i < n; ++i) {
                const double a = fabs((double)g_y[s][i]);
                peak = (a > peak) ? a : peak;
            }
            const double want_peak = num(cJSON_GetObjectItemCaseSensitive(v, "max_abs"), slot_arr->string);
            worst = (fabs(peak - want_peak) > worst) ? fabs(peak - want_peak) : worst;
        }
        printf("  golden %-30s max |C - ref| %.3e (tolerance %.0e)\n",
               cJSON_GetObjectItemCaseSensitive(v, "name")->valuestring, worst, tol);
        CHECK(worst <= tol);
        ++count;
    }
    cJSON_Delete(doc);
    CHECK(count == 6U);
    return 0;
}

int main(void)
{
    static const struct { const char *name; int (*fn)(void); } tests[] = {
        { "constants", test_constants },
        { "build_rejects", test_build_rejects },
        { "size_and_ceilings", test_size_and_ceilings },
        { "below_threshold_exact_delay", test_below_threshold_exact_delay },
        { "flat_never_exceeds_threshold", test_flat_never_exceeds_threshold },
        { "never_exceeds_ceiling", test_never_exceeds_ceiling },
        { "dc_steady_state", test_dc_steady_state },
        { "thermal_steady_state", test_thermal_steady_state },
        { "hold_and_release", test_hold_and_release },
        { "long_release_reaches_unity", test_long_release_reaches_unity },
        { "link_dc", test_link_dc },
        { "slot_mask_and_bad_calls", test_slot_mask_and_bad_calls },
        { "nan_then_reset", test_nan_then_reset },
        { "segmentation_invariant", test_segmentation_invariant },
        { "engine_hook", test_engine_hook },
        { "golden", test_golden },
    };
    int fails = 0;
    for (size_t i = 0U; i < sizeof(tests) / sizeof(tests[0]); ++i) {
        const int rc = tests[i].fn();
        printf("%s %s\n", rc == 0 ? "PASS" : "FAIL", tests[i].name);
        fails += (rc != 0) ? 1 : 0;
    }
    printf("%s (%d failed)\n", fails == 0 ? "ALL PASS" : "FAILED", fails);
    return fails == 0 ? 0 : 1;
}
