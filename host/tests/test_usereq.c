/* V2-07c listener EQ design (ADR 0037). Analytic checks (C2): each section equals its dspblocks
 * designer, a peak filter has exactly its gain at its centre and a shelf at DC or Nyquist; the
 * neighbour limit keeps the combined curve within +3 dB; a seeded sweep of settings is checked
 * independently with dsp_sos_eval: prevol * |H| (and prevol * sub_lin * |H| on the sub slots) never
 * exceeds 0 dB on the protection grid. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "dspblocks.h"
#include "dspchain.h"
#include "dspprot_static.h"
#include "usereq.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

#define FS_HZ      48000.0
#define TOL_DB     1e-3     /* float32 coefficients against the analytic value */
#define TOL_SHELF_DC_DB 0.05 /* low shelf at DC: float32 poles near z = 1 */
#define LIMIT_EPS  1e-9
#define SWEEP_N    300U
#define SUB_MASK   0x08U    /* slot 3 is the sub in these tests */

static usereq_work_t s_work;

static int is_identity(const dsp_sos_t *s)
{
    return s->b0 == 1.0f && s->b1 == 0.0f && s->b2 == 0.0f && s->a1 == 0.0f && s->a2 == 0.0f &&
           s->da1 == 0.0f && s->da2 == 0.0f;
}

static double mag_db(const dsp_sos_t *s, size_t n, double f)
{
    double re = 0.0;
    double im = 0.0;
    if (dsp_sos_eval(s, n, FS_HZ, f, &re, &im) != DSP_OK) {
        return 1e9;
    }
    return 20.0 * log10(hypot(re, im));
}

/* Highest point of the cascade on the protection grid, in dB. */
static double grid_peak_db(const dspengine_eq_t *eq)
{
    double peak = -1e9;
    for (uint32_t k = 0U; k < DSPPROT_STATIC_GRID_POINTS; ++k) {
        const double g = mag_db(eq->sos, DSPENGINE_EQ_SECTIONS, dspprot_static_grid_hz(k));
        if (g > peak) {
            peak = g;
        }
    }
    return peak;
}

static int test_flat_and_off(void)
{
    usereq_settings_t s;
    dspengine_eq_t eq;
    usereq_info_t info;
    usereq_settings_flat(&s);
    CHECK(usereq_design(&s, SUB_MASK, &s_work, &eq, &info) == USEREQ_OK);
    for (uint32_t i = 0U; i < DSPENGINE_EQ_SECTIONS; ++i) {
        CHECK(is_identity(&eq.sos[i]));
    }
    CHECK(eq.prevol == 1.0f && eq.sub_lin == 1.0f && eq.sub_mask == SUB_MASK);
    CHECK(info.peak_db == 0.0 && info.prevol_db == 0.0 && info.boost_scale == 1.0);

    /* EQ off bypasses characters and bands but keeps the Sub level (and its pre-volume) */
    s.eq_on = false;
    s.step[USEREQ_BODY] = USEREQ_STEP_MAX;
    s.peq[0].on = true;
    s.peq[0].gain_db = 3.0;
    s.sub_step = USEREQ_SUB_MAX;
    CHECK(usereq_design(&s, SUB_MASK, &s_work, &eq, &info) == USEREQ_OK);
    for (uint32_t i = 0U; i < DSPENGINE_EQ_SECTIONS; ++i) {
        CHECK(is_identity(&eq.sos[i]));
    }
    CHECK(fabs(info.prevol_db + 3.0) < 1e-12);
    CHECK(fabsf(eq.sub_lin - DSPENGINE_EQ_SUB_MAX_LIN) < 1e-6f);
    CHECK(eq.prevol * eq.sub_lin <= 1.0f);

    /* Sub level Off: sub_lin exactly 0, no pre-volume */
    s.sub_step = USEREQ_SUB_OFF;
    CHECK(usereq_design(&s, SUB_MASK, &s_work, &eq, &info) == USEREQ_OK);
    CHECK(eq.sub_lin == 0.0f && eq.prevol == 1.0f);
    s.sub_step = -2;
    CHECK(usereq_design(&s, SUB_MASK, &s_work, &eq, &info) == USEREQ_OK);
    CHECK(fabsf(eq.sub_lin - 0.5011872f) < 1e-6f && eq.prevol == 1.0f);
    return 0;
}

/* Each character at each step: the section equals the dspblocks designer, the others stay identity,
 * and the analytic gain holds at the centre (peak) or at DC / Nyquist (shelf). */
static int test_each_character(void)
{
    static const double f_hz[USEREQ_N_CHARS] = {40.0, 60.0, 150.0, 350.0, 900.0, 2500.0, 6500.0, 10000.0};
    static const double q[USEREQ_N_CHARS] = {0.7071, 1.0, 0.9, 1.2, 1.0, 0.9, 1.5, 0.7071};
    static const double step_db[5] = {-6.0, -3.0, 0.0, 1.5, 3.0};
    for (uint32_t c = 0U; c < USEREQ_N_CHARS; ++c) {
        for (int8_t st = USEREQ_STEP_MIN; st <= USEREQ_STEP_MAX; ++st) {
            usereq_settings_t s;
            dspengine_eq_t eq;
            usereq_info_t info;
            usereq_settings_flat(&s);
            s.step[c] = st;
            const double g = step_db[st + 2];
            CHECK(usereq_step_db(st) == g);
            CHECK(usereq_design(&s, SUB_MASK, &s_work, &eq, &info) == USEREQ_OK);
            for (uint32_t i = 0U; i < DSPENGINE_EQ_SECTIONS; ++i) {
                if (i != c || st == 0) {
                    CHECK(is_identity(&eq.sos[i]));
                }
            }
            if (st == 0) {
                continue;
            }
            dsp_sos_t ref;
            double at_db;
            if (c == USEREQ_RUMBLE) {
                CHECK(dsp_design_shelf_q(DSP_SHELF_LOW, f_hz[c], q[c], g, FS_HZ, &ref) == DSP_OK);
                at_db = mag_db(&eq.sos[c], 1U, 0.0);
            } else if (c == USEREQ_AIR) {
                CHECK(dsp_design_shelf_q(DSP_SHELF_HIGH, f_hz[c], q[c], g, FS_HZ, &ref) == DSP_OK);
                at_db = mag_db(&eq.sos[c], 1U, FS_HZ / 2.0);
            } else {
                CHECK(dsp_design_peq(f_hz[c], q[c], g, FS_HZ, &ref) == DSP_OK);
                at_db = mag_db(&eq.sos[c], 1U, f_hz[c]);
            }
            if (memcmp(&ref, &eq.sos[c], sizeof ref) != 0) {
                fprintf(stderr, "char %u step %d: b0 %.9g vs %.9g scale %.9f\n", c, st, (double)ref.b0, (double)eq.sos[c].b0, info.boost_scale);
            }
            CHECK(memcmp(&ref, &eq.sos[c], sizeof ref) == 0);
            /* float32 coefficients of the 40 Hz shelf put its DC gain about 0.02 dB off */
            const double tol = (c == USEREQ_RUMBLE) ? TOL_SHELF_DC_DB : TOL_DB;
            if (!(fabs(at_db - g) < tol)) {
                fprintf(stderr, "char %u step %d: %.6f dB, expected %.6f\n", c, st, at_db, g);
            }
            CHECK(fabs(at_db - g) < tol);
            /* one character alone is never limited: its peak is its own gain */
            CHECK(info.boost_scale == 1.0);
            /* the grid starts at 20 Hz, so the Rumble shelf peaks a little below its gain there */
            const double gp = grid_peak_db(&eq);
            if (!(fabs(info.peak_db - (gp > 0.0 ? gp : 0.0)) < 1e-6)) {
                fprintf(stderr, "char %u step %d: peak %.9f grid %.9f\n", c, st, info.peak_db, gp);
            }
            CHECK(fabs(info.peak_db - (gp > 0.0 ? gp : 0.0)) < 1e-6);
            CHECK(info.peak_db <= (g > 0.0 ? g : 0.0) + TOL_DB);
            if (c != USEREQ_RUMBLE && g > 0.0) {
                CHECK(fabs(info.peak_db - g) < TOL_DB);
            }
            CHECK(info.prevol_db == -(info.peak_db > 0.0 ? info.peak_db : 0.0));
            CHECK(fabsf(eq.prevol - (float)pow(10.0, info.prevol_db / 20.0)) < 1e-6f);
        }
    }
    return 0;
}

static int test_peq_bands(void)
{
    usereq_settings_t s;
    dspengine_eq_t eq;
    usereq_info_t info;
    usereq_settings_flat(&s);
    s.peq[1].on = true;
    s.peq[1].f_hz = 20000.0;
    s.peq[1].q = 4.0;
    s.peq[1].gain_db = -6.0;
    CHECK(usereq_design(&s, SUB_MASK, &s_work, &eq, &info) == USEREQ_OK);
    dsp_sos_t ref;
    CHECK(dsp_design_peq(20000.0, 4.0, -6.0, FS_HZ, &ref) == DSP_OK);
    CHECK(memcmp(&ref, &eq.sos[USEREQ_N_CHARS + 1U], sizeof ref) == 0);
    CHECK(fabs(mag_db(&eq.sos[USEREQ_N_CHARS + 1U], 1U, 20000.0) + 6.0) < TOL_DB);
    /* cuts alone never raise the pre-volume above 0 dB */
    CHECK(info.prevol_db == 0.0 && eq.prevol == 1.0f);

    /* a band that is off is identity even with a gain set */
    s.peq[1].on = false;
    CHECK(usereq_design(&s, SUB_MASK, &s_work, &eq, &info) == USEREQ_OK);
    CHECK(is_identity(&eq.sos[USEREQ_N_CHARS + 1U]));
    return 0;
}

/* Neighbours piled up: Punch, Body, Boxiness, Mids at +3 dB and two bands boosting in between. */
static int test_neighbour_limit(void)
{
    usereq_settings_t s;
    dspengine_eq_t eq;
    usereq_info_t info;
    usereq_settings_flat(&s);
    s.step[USEREQ_PUNCH] = 2;
    s.step[USEREQ_BODY] = 2;
    s.step[USEREQ_BOXINESS] = 2;
    s.step[USEREQ_MIDS] = 2;
    s.peq[0].on = true;
    s.peq[0].f_hz = 250.0;
    s.peq[0].q = 0.5;
    s.peq[0].gain_db = 3.0;
    s.peq[2].on = true;
    s.peq[2].f_hz = 100.0;
    s.peq[2].q = 0.5;
    s.peq[2].gain_db = 3.0;
    CHECK(usereq_design(&s, SUB_MASK, &s_work, &eq, &info) == USEREQ_OK);
    const double peak = grid_peak_db(&eq);
    printf("neighbour limit: scale %.4f, peak %.4f dB (reported %.4f), prevol %.4f dB\n",
           info.boost_scale, peak, info.peak_db, info.prevol_db);
    CHECK(info.boost_scale < 1.0 && info.boost_scale > 0.0);
    CHECK(peak <= USEREQ_PEAK_MAX_DB + USEREQ_PEAK_TOL_DB);
    CHECK(peak >= USEREQ_PEAK_MAX_DB - 0.01);         /* the limit is tight, not over-cautious */
    CHECK(fabs(peak - info.peak_db) < 1e-6);
    CHECK(fabs(info.prevol_db + info.peak_db) < 1e-12);
    return 0;
}

static uint32_t s_rng = 12345U;
static uint32_t rnd(uint32_t n)
{
    s_rng = s_rng * 1664525U + 1013904223U;
    return (s_rng >> 8) % n;
}

/* Seeded sweep: random settings, checked independently on the grid. */
static int test_sweep(void)
{
    double worst_main = -1e9;
    double worst_sub = -1e9;
    for (uint32_t n = 0U; n < SWEEP_N; ++n) {
        usereq_settings_t s;
        dspengine_eq_t eq;
        usereq_info_t info;
        usereq_settings_flat(&s);
        for (uint32_t c = 0U; c < USEREQ_N_CHARS; ++c) {
            s.step[c] = (int8_t)((int32_t)rnd(5U) + USEREQ_STEP_MIN);
        }
        s.sub_step = (int8_t)((int32_t)rnd(6U) + USEREQ_SUB_OFF);
        for (uint32_t b = 0U; b < USEREQ_N_PEQ; ++b) {
            s.peq[b].on = rnd(2U) != 0U;
            s.peq[b].f_hz = 20.0 * pow(1000.0, (double)rnd(1001U) / 1000.0);
            s.peq[b].q = 0.5 + 3.5 * (double)rnd(1001U) / 1000.0;
            s.peq[b].gain_db = -6.0 + 0.5 * (double)rnd(19U);
        }
        CHECK(usereq_design(&s, SUB_MASK, &s_work, &eq, &info) == USEREQ_OK);
        const double peak = grid_peak_db(&eq);
        CHECK(peak <= USEREQ_PEAK_MAX_DB + USEREQ_PEAK_TOL_DB);
        CHECK(info.prevol_db <= 0.0);
        const double main_db = peak + 20.0 * log10((double)eq.prevol);
        const double sub_db = eq.sub_lin > 0.0f ? main_db + 20.0 * log10((double)eq.sub_lin) : -1e9;
        CHECK(main_db <= LIMIT_EPS);
        CHECK(sub_db <= LIMIT_EPS);
        CHECK(eq.prevol * eq.sub_lin <= 1.0f);
        for (uint32_t i = 0U; i < DSPENGINE_EQ_SECTIONS; ++i) {
            CHECK(dsp_check_stable(&eq.sos[i]) == DSP_OK);
        }
        if (main_db > worst_main) {
            worst_main = main_db;
        }
        if (sub_db > worst_sub) {
            worst_sub = sub_db;
        }
    }
    printf("sweep %u settings: worst main %.6f dB, worst sub %.6f dB (limit 0)\n", SWEEP_N,
           worst_main, worst_sub);
    return 0;
}

static int test_range(void)
{
    usereq_settings_t s;
    dspengine_eq_t eq;
    usereq_info_t info;
    memset(&eq, 0x5A, sizeof eq);
    const dspengine_eq_t before = eq;
    usereq_settings_flat(&s);
    CHECK(usereq_design(NULL, 0U, &s_work, &eq, &info) == USEREQ_E_PARAM);
    CHECK(usereq_design(&s, 0U, NULL, &eq, &info) == USEREQ_E_PARAM);
    CHECK(usereq_design(&s, 0U, &s_work, NULL, &info) == USEREQ_E_PARAM);
    CHECK(usereq_design(&s, 0x40U, &s_work, &eq, &info) == USEREQ_E_PARAM);
    s.step[USEREQ_AIR] = 3;
    CHECK(usereq_design(&s, 0U, &s_work, &eq, &info) == USEREQ_E_RANGE);
    s.step[USEREQ_AIR] = -3;
    CHECK(usereq_design(&s, 0U, &s_work, &eq, &info) == USEREQ_E_RANGE);
    usereq_settings_flat(&s);
    s.sub_step = -4;
    CHECK(usereq_design(&s, 0U, &s_work, &eq, &info) == USEREQ_E_RANGE);
    s.sub_step = 3;
    CHECK(usereq_design(&s, 0U, &s_work, &eq, &info) == USEREQ_E_RANGE);
    const struct { double f; double q; double g; } bad[] = {
        {19.9, 1.0, 0.0}, {20000.1, 1.0, 0.0}, {1000.0, 0.49, 0.0}, {1000.0, 4.01, 0.0},
        {1000.0, 1.0, -6.5}, {1000.0, 1.0, 3.5}, {1000.0, 1.0, 0.25}, {NAN, 1.0, 0.0},
        {1000.0, NAN, 0.0}, {1000.0, 1.0, NAN},
    };
    for (size_t i = 0U; i < sizeof bad / sizeof bad[0]; ++i) {
        usereq_settings_flat(&s);
        s.peq[2].on = false; /* checked even while off */
        s.peq[2].f_hz = bad[i].f;
        s.peq[2].q = bad[i].q;
        s.peq[2].gain_db = bad[i].g;
        CHECK(usereq_design(&s, 0U, &s_work, &eq, &info) == USEREQ_E_RANGE);
    }
    CHECK(memcmp(&eq, &before, sizeof eq) == 0); /* all-or-nothing */
    CHECK(usereq_step_db(5) == 0.0);
    usereq_settings_flat(&s);
    CHECK(usereq_design(&s, 0U, &s_work, &eq, NULL) == USEREQ_OK);
    return 0;
}

int main(void)
{
    usereq_work_init(&s_work);
    if (test_flat_and_off() || test_each_character() || test_peq_bands() ||
        test_neighbour_limit() || test_sweep() || test_range()) {
        return 1;
    }
    printf("test_usereq: PASS\n");
    return 0;
}
