#include <stdio.h>
#include <math.h>
#include <stdbool.h>

#include "dspchain.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

#define QB 0.7071067811865476

#define CHECK_SOS_EQ(x, y) do { \
    CHECK((x).b0 == (y).b0); \
    CHECK((x).b1 == (y).b1); \
    CHECK((x).b2 == (y).b2); \
    CHECK((x).a1 == (y).a1); \
    CHECK((x).a2 == (y).a2); \
    CHECK((x).da1 == (y).da1); \
    CHECK((x).da2 == (y).da2); \
} while (0)

#define CHECK_SOS_NEAR(x, y) do { \
    CHECK(fabs((double)(x).b0 - (double)(y).b0) <= 1e-6); \
    CHECK(fabs((double)(x).b1 - (double)(y).b1) <= 1e-6); \
    CHECK(fabs((double)(x).b2 - (double)(y).b2) <= 1e-6); \
    CHECK(fabs((double)(x).a1 - (double)(y).a1) <= 1e-6); \
    CHECK(fabs((double)(x).a2 - (double)(y).a2) <= 1e-6); \
} while (0)

static const double PI_D = 3.14159265358979323846;

static double abs_h(const dsp_sos_t *s, double f)
{
    double re = 0.0;
    double im = 0.0;
    const dsp_err_t e = dsp_sos_eval(s, 1U, 48000.0, f, &re, &im);
    if (e != DSP_OK) {
        return -1.0;
    }
    return sqrt(re * re + im * im);
}

static double angle_deg(const dsp_sos_t *s, double f)
{
    double re = 0.0;
    double im = 0.0;
    (void)dsp_sos_eval(s, 1U, 48000.0, f, &re, &im);
    return atan2(im, re) * (180.0 / PI_D);
}

static bool near_d(double a, double b, double tol)
{
    return fabs(a - b) <= tol;
}

/* ADR 0016: accepted float32 magnitude error of EQ-class sections. */
#define EQ_F32_LIMIT_DB 0.26
#define FS_D 48000.0
#define GRID_N 200U

static double grid_hz(unsigned i)
{
    return 20.0 * pow(1000.0, (double)i / (double)(GRID_N - 1U));
}

static double db_of(double mag)
{
    return 20.0 * log10(mag);
}

/* V2-15 (ADR 0036): bilinear transform with each polynomial prewarped at its
 * own corner. Dividing N(z) by (1 + z^-1)^2 gives k0^2 - t^2 + j t k0 / q0
 * with t = tan(pi f / fs), so this closed form is the exact response of the
 * double-precision design. */
static double lt_ref_db(double f, double f0, double q0, double fp, double qp)
{
    const double t = tan(PI_D * f / FS_D);
    const double k0 = tan(PI_D * f0 / FS_D);
    const double kp = tan(PI_D * fp / FS_D);
    const double nr = k0 * k0 - t * t;
    const double ni = t * k0 / q0;
    const double dr = kp * kp - t * t;
    const double di = t * kp / qp;
    return 10.0 * log10((nr * nr + ni * ni) / (dr * dr + di * di));
}

/* RBJ shelf analog prototypes with Q, at s = j tan(pi f / fs) / tan(pi f0 / fs). */
static double shelf_ref_db(bool low, double f, double f0, double q, double gain_db)
{
    const double a = pow(10.0, gain_db / 40.0);
    const double sa = sqrt(a) / q;
    const double w = tan(PI_D * f / FS_D) / tan(PI_D * f0 / FS_D);
    double nr;
    double dr;
    if (low) {
        nr = a - w * w;          /* s^2 + sa s + A */
        dr = 1.0 - a * w * w;    /* A s^2 + sa s + 1 */
    } else {
        nr = 1.0 - a * w * w;
        dr = a - w * w;
    }
    const double ni = sa * w;
    return db_of(a) + 10.0 * log10((nr * nr + ni * ni) / (dr * dr + ni * ni));
}

static dspchain_filter_t lt_filter(double f0, double q0, double fp, double qp)
{
    dspchain_filter_t f;
    f.type = DSPCHAIN_F_LT;
    f.f_hz = f0;
    f.q = q0;
    f.gain_db = 0.0;
    f.fp_hz = fp;
    f.qp = qp;
    return f;
}

static int test_lt(void)
{
    static const double cases[][4] = {
        { 50.0, 0.9, 25.0, 0.5 },
        { 30.0, 1.5, 24.0, 0.7071 },
        { 80.0, 0.7071, 40.0, 0.6 },
        { 20.0, 1.2, 20.0, 0.5 },
        { 120.0, 0.6, 60.0, 0.7071 },
        { 40.0, 0.8, 60.0, 0.7071 },
    };
    dsp_sos_t sos;
    for (size_t c = 0U; c < sizeof cases / sizeof cases[0]; c++) {
        const double *v = cases[c];
        dspchain_filter_t f = lt_filter(v[0], v[1], v[2], v[3]);
        CHECK(dspchain_design_filter(&f, &sos) == DSPCHAIN_OK);
        CHECK(dsp_check_stable(&sos) == DSP_OK);
        double worst = 0.0;
        for (unsigned i = 0U; i < GRID_N; i++) {
            const double fr = grid_hz(i);
            const double e = fabs(db_of(abs_h(&sos, fr)) - lt_ref_db(fr, v[0], v[1], v[2], v[3]));
            if (e > worst) {
                worst = e;
            }
        }
        printf("lt f0=%g q0=%g fp=%g qp=%g: max float32 error %.4f dB\n",
               v[0], v[1], v[2], v[3], worst);
        CHECK(worst <= EQ_F32_LIMIT_DB);
        /* Denominator is kept split (a + da = the double design), like lp2/hp2. */
        const double kp = tan(PI_D * v[2] / FS_D);
        const double n = 1.0 + kp / v[3] + kp * kp;
        CHECK(near_d((double)sos.a1 + (double)sos.da1, 2.0 * (kp * kp - 1.0) / n, 1e-12));
        CHECK(near_d((double)sos.a2 + (double)sos.da2, (1.0 - kp / v[3] + kp * kp) / n, 1e-12));
        /* Unity at Nyquist, (k0/kp)^2 toward DC. */
        CHECK(near_d(abs_h(&sos, 24000.0), 1.0, 1e-4));
        const double k0 = tan(PI_D * v[0] / FS_D);
        CHECK(near_d(abs_h(&sos, 0.0), (k0 * k0) / (kp * kp), 0.01 * (k0 * k0) / (kp * kp)));
    }
    /* fp = f0 and qp = q0: the transform does nothing. */
    {
        dspchain_filter_t f = lt_filter(45.0, 0.9, 45.0, 0.9);
        CHECK(dspchain_design_filter(&f, &sos) == DSPCHAIN_OK);
        for (unsigned i = 0U; i < GRID_N; i++) {
            CHECK(fabs(db_of(abs_h(&sos, grid_hz(i)))) <= 0.01);
        }
    }
    /* Rejects: the target fields share the f_hz / q bounds; gain_db stays 0. */
    {
        dspchain_filter_t f = lt_filter(50.0, 0.9, 25.0, 0.5);
        f.fp_hz = 19.99;
        CHECK(dspchain_design_filter(&f, &sos) == DSPCHAIN_E_RANGE);
        f.fp_hz = 21600.0;
        CHECK(dspchain_design_filter(&f, &sos) == DSPCHAIN_E_RANGE);
        f.fp_hz = (double)NAN;
        CHECK(dspchain_design_filter(&f, &sos) == DSPCHAIN_E_RANGE);
        f.fp_hz = 25.0;
        f.qp = 0.09;
        CHECK(dspchain_design_filter(&f, &sos) == DSPCHAIN_E_RANGE);
        f.qp = 20.01;
        CHECK(dspchain_design_filter(&f, &sos) == DSPCHAIN_E_RANGE);
        f.qp = (double)INFINITY;
        CHECK(dspchain_design_filter(&f, &sos) == DSPCHAIN_E_RANGE);
        f.qp = 0.5;
        f.gain_db = 1.0;
        CHECK(dspchain_design_filter(&f, &sos) == DSPCHAIN_E_RANGE);
    }
    return 0;
}

static int test_shelf_q(void)
{
    static const double f0s[] = { 30.0, 100.0, 1000.0, 8000.0 };
    static const double qs[] = { 0.3, 0.5, 0.7071, 1.0, 2.0 };
    static const double gains[] = { -24.0, -6.0, 6.0, 12.0 };
    dsp_sos_t sos;
    double worst = 0.0;
    for (size_t a = 0U; a < sizeof f0s / sizeof f0s[0]; a++) {
        for (size_t b = 0U; b < sizeof qs / sizeof qs[0]; b++) {
            for (size_t g = 0U; g < sizeof gains / sizeof gains[0]; g++) {
                for (int low = 0; low <= 1; low++) {
                    dspchain_filter_t f;
                    f.type = low ? DSPCHAIN_F_LSHELF : DSPCHAIN_F_HSHELF;
                    f.f_hz = f0s[a];
                    f.q = qs[b];
                    f.gain_db = gains[g];
                    CHECK(dspchain_design_filter(&f, &sos) == DSPCHAIN_OK);
                    for (unsigned i = 0U; i < GRID_N; i++) {
                        const double fr = grid_hz(i);
                        const double e = fabs(db_of(abs_h(&sos, fr)) -
                                              shelf_ref_db(low != 0, fr, f0s[a], qs[b], gains[g]));
                        if (e > worst) {
                            worst = e;
                        }
                    }
                }
            }
        }
    }
    printf("shelf with q: max float32 error %.4f dB (limit %.2f)\n", worst, EQ_F32_LIMIT_DB);
    CHECK(worst <= EQ_F32_LIMIT_DB);
    /* A larger q gives a steeper transition: at f0/2 a +12 dB low shelf is
     * closer to full boost with q 2 than with q 0.5. */
    {
        dspchain_filter_t f;
        dsp_sos_t lo;
        dsp_sos_t hi;
        f.type = DSPCHAIN_F_LSHELF;
        f.f_hz = 1000.0;
        f.gain_db = 12.0;
        f.q = 0.5;
        CHECK(dspchain_design_filter(&f, &lo) == DSPCHAIN_OK);
        f.q = 2.0;
        CHECK(dspchain_design_filter(&f, &hi) == DSPCHAIN_OK);
        CHECK(db_of(abs_h(&hi, 500.0)) > db_of(abs_h(&lo, 500.0)) + 1.0);
    }
    return 0;
}

int main(void)
{
    dspchain_filter_t flt;
    dsp_sos_t sos;

    /* --- |H(fc)| for first and second order LP/HP --- */
    flt.type = DSPCHAIN_F_LP1;
    flt.f_hz = 1000.0;
    flt.q = QB;
    flt.gain_db = 0.0;
    CHECK(dspchain_design_filter(&flt, &sos) == DSPCHAIN_OK);
    CHECK(near_d(abs_h(&sos, 1000.0), 0.70711, 1e-4));

    flt.type = DSPCHAIN_F_HP1;
    CHECK(dspchain_design_filter(&flt, &sos) == DSPCHAIN_OK);
    CHECK(near_d(abs_h(&sos, 1000.0), 0.70711, 1e-4));

    flt.type = DSPCHAIN_F_LP2;
    CHECK(dspchain_design_filter(&flt, &sos) == DSPCHAIN_OK);
    CHECK(near_d(abs_h(&sos, 1000.0), 0.70711, 1e-4));

    flt.type = DSPCHAIN_F_HP2;
    CHECK(dspchain_design_filter(&flt, &sos) == DSPCHAIN_OK);
    CHECK(near_d(abs_h(&sos, 1000.0), 0.70711, 1e-4));

    flt.type = DSPCHAIN_F_LP2;
    flt.q = 2.0;
    CHECK(dspchain_design_filter(&flt, &sos) == DSPCHAIN_OK);
    CHECK(near_d(abs_h(&sos, 1000.0), 2.0, 1e-3));

    flt.type = DSPCHAIN_F_HP2;
    CHECK(dspchain_design_filter(&flt, &sos) == DSPCHAIN_OK);
    CHECK(near_d(abs_h(&sos, 1000.0), 2.0, 1e-3));
    flt.q = QB;

    /* --- PEQ +6 dB at fc --- */
    flt.type = DSPCHAIN_F_PEQ;
    flt.gain_db = 6.0;
    CHECK(dspchain_design_filter(&flt, &sos) == DSPCHAIN_OK);
    CHECK(near_d(abs_h(&sos, 1000.0), 1.99526, 1e-3));

    /* --- NOTCH at fc --- */
    flt.type = DSPCHAIN_F_NOTCH;
    flt.gain_db = 0.0;
    CHECK(dspchain_design_filter(&flt, &sos) == DSPCHAIN_OK);
    CHECK(abs_h(&sos, 1000.0) < 1e-4);

    /* --- Shelves: corner 1 kHz, plateau gain far from the corner --- */
    flt.type = DSPCHAIN_F_LSHELF;
    flt.f_hz = 1000.0;
    flt.gain_db = 6.0;
    CHECK(dspchain_design_filter(&flt, &sos) == DSPCHAIN_OK);
    CHECK(near_d(abs_h(&sos, 20.0), 1.99526, 0.02));

    flt.type = DSPCHAIN_F_HSHELF;
    CHECK(dspchain_design_filter(&flt, &sos) == DSPCHAIN_OK);
    CHECK(near_d(abs_h(&sos, 20000.0), 1.99526, 0.02));

    /* --- Allpasses --- */
    flt.type = DSPCHAIN_F_AP1;
    flt.f_hz = 1000.0;
    flt.gain_db = 0.0;
    CHECK(dspchain_design_filter(&flt, &sos) == DSPCHAIN_OK);
    CHECK(near_d(abs_h(&sos, 100.0), 1.0, 1e-4));
    CHECK(near_d(abs_h(&sos, 1000.0), 1.0, 1e-4));
    CHECK(near_d(abs_h(&sos, 10000.0), 1.0, 1e-4));
    CHECK(near_d(angle_deg(&sos, 1000.0), -90.0, 0.1));

    flt.type = DSPCHAIN_F_AP2;
    CHECK(dspchain_design_filter(&flt, &sos) == DSPCHAIN_OK);
    CHECK(near_d(abs_h(&sos, 100.0), 1.0, 1e-4));
    CHECK(near_d(abs_h(&sos, 1000.0), 1.0, 1e-4));
    CHECK(near_d(abs_h(&sos, 10000.0), 1.0, 1e-4));
    CHECK(near_d(fabs(fabs(angle_deg(&sos, 1000.0)) - 180.0), 0.0, 0.1));

    /* --- LP2 at f=20 Hz, Butterworth Q --- */
    flt.type = DSPCHAIN_F_LP2;
    flt.f_hz = 20.0;
    flt.q = QB;
    CHECK(dspchain_design_filter(&flt, &sos) == DSPCHAIN_OK);
    CHECK(near_d(abs_h(&sos, 20.0), 0.70711, 5e-4));

    /* --- Compare against dsp_design_xo (Butterworth, order 1/2) --- */
    {
        dsp_cascade_t cas;
        dspchain_filter_t g;
        dsp_sos_t ours;

        g.f_hz = 1000.0;
        g.q = QB;
        g.gain_db = 0.0;

        g.type = DSPCHAIN_F_LP1;
        CHECK(dspchain_design_filter(&g, &ours) == DSPCHAIN_OK);
        CHECK(dsp_design_xo(DSP_FAMILY_BUTTERWORTH, DSP_MODE_LOWPASS, 1U,
                            1000.0, 48000.0, &cas) == DSP_OK);
        CHECK(cas.n >= 1U);
        CHECK(near_d((double)cas.sos[0].b0, (double)ours.b0, 1e-7));
        CHECK(near_d((double)cas.sos[0].b1, (double)ours.b1, 1e-7));
        CHECK(near_d((double)cas.sos[0].b2, (double)ours.b2, 1e-7));
        CHECK(near_d((double)cas.sos[0].a1 + (double)cas.sos[0].da1,
                     (double)ours.a1 + (double)ours.da1, 1e-9));
        CHECK(near_d((double)cas.sos[0].a2 + (double)cas.sos[0].da2,
                     (double)ours.a2 + (double)ours.da2, 1e-9));

        g.type = DSPCHAIN_F_HP1;
        CHECK(dspchain_design_filter(&g, &ours) == DSPCHAIN_OK);
        CHECK(dsp_design_xo(DSP_FAMILY_BUTTERWORTH, DSP_MODE_HIGHPASS, 1U,
                            1000.0, 48000.0, &cas) == DSP_OK);
        CHECK(cas.n >= 1U);
        CHECK(near_d((double)cas.sos[0].b0, (double)ours.b0, 1e-7));
        CHECK(near_d((double)cas.sos[0].b1, (double)ours.b1, 1e-7));
        CHECK(near_d((double)cas.sos[0].b2, (double)ours.b2, 1e-7));
        CHECK(near_d((double)cas.sos[0].a1 + (double)cas.sos[0].da1,
                     (double)ours.a1 + (double)ours.da1, 1e-9));
        CHECK(near_d((double)cas.sos[0].a2 + (double)cas.sos[0].da2,
                     (double)ours.a2 + (double)ours.da2, 1e-9));

        g.type = DSPCHAIN_F_LP2;
        CHECK(dspchain_design_filter(&g, &ours) == DSPCHAIN_OK);
        CHECK(dsp_design_xo(DSP_FAMILY_BUTTERWORTH, DSP_MODE_LOWPASS, 2U,
                            1000.0, 48000.0, &cas) == DSP_OK);
        CHECK(cas.n >= 1U);
        CHECK(near_d((double)cas.sos[0].b0, (double)ours.b0, 1e-7));
        CHECK(near_d((double)cas.sos[0].b1, (double)ours.b1, 1e-7));
        CHECK(near_d((double)cas.sos[0].b2, (double)ours.b2, 1e-7));
        CHECK(near_d((double)cas.sos[0].a1 + (double)cas.sos[0].da1,
                     (double)ours.a1 + (double)ours.da1, 1e-9));
        CHECK(near_d((double)cas.sos[0].a2 + (double)cas.sos[0].da2,
                     (double)ours.a2 + (double)ours.da2, 1e-9));

        g.type = DSPCHAIN_F_HP2;
        CHECK(dspchain_design_filter(&g, &ours) == DSPCHAIN_OK);
        CHECK(dsp_design_xo(DSP_FAMILY_BUTTERWORTH, DSP_MODE_HIGHPASS, 2U,
                            1000.0, 48000.0, &cas) == DSP_OK);
        CHECK(cas.n >= 1U);
        CHECK(near_d((double)cas.sos[0].b0, (double)ours.b0, 1e-7));
        CHECK(near_d((double)cas.sos[0].b1, (double)ours.b1, 1e-7));
        CHECK(near_d((double)cas.sos[0].b2, (double)ours.b2, 1e-7));
        CHECK(near_d((double)cas.sos[0].a1 + (double)cas.sos[0].da1,
                     (double)ours.a1 + (double)ours.da1, 1e-9));
        CHECK(near_d((double)cas.sos[0].a2 + (double)cas.sos[0].da2,
                     (double)ours.a2 + (double)ours.da2, 1e-9));
    }

    /* --- Field-by-field equality with dsp_design_* --- */
    {
        dspchain_filter_t g;
        dsp_sos_t a;
        dsp_sos_t b;

        g.f_hz = 1000.0;
        g.q = 1.0;
        g.gain_db = 6.0;

        g.type = DSPCHAIN_F_PEQ;
        CHECK(dspchain_design_filter(&g, &a) == DSPCHAIN_OK);
        CHECK(dsp_design_peq(g.f_hz, g.q, g.gain_db, 48000.0, &b) == DSP_OK);
        CHECK_SOS_EQ(a, b);

        /* V2-15: shelves use q; q = 1/sqrt(2) is the old fixed shape. */
        g.q = QB;
        g.type = DSPCHAIN_F_LSHELF;
        g.f_hz = 100.0;
        CHECK(dspchain_design_filter(&g, &a) == DSPCHAIN_OK);
        CHECK(dsp_design_shelf(DSP_SHELF_LOW, g.f_hz, g.gain_db, 48000.0, &b)
              == DSP_OK);
        CHECK_SOS_NEAR(a, b);

        g.type = DSPCHAIN_F_HSHELF;
        g.f_hz = 10000.0;
        CHECK(dspchain_design_filter(&g, &a) == DSPCHAIN_OK);
        CHECK(dsp_design_shelf(DSP_SHELF_HIGH, g.f_hz, g.gain_db, 48000.0, &b)
              == DSP_OK);
        CHECK_SOS_NEAR(a, b);
        g.q = 1.0;

        g.type = DSPCHAIN_F_AP2;
        g.f_hz = 1000.0;
        g.gain_db = 0.0;
        CHECK(dspchain_design_filter(&g, &a) == DSPCHAIN_OK);
        CHECK(dsp_design_allpass(g.f_hz, g.q, 48000.0, &b) == DSP_OK);
        CHECK_SOS_EQ(a, b);

        g.type = DSPCHAIN_F_NOTCH;
        CHECK(dspchain_design_filter(&g, &a) == DSPCHAIN_OK);
        CHECK(dsp_design_notch(g.f_hz, g.q, 48000.0, &b) == DSP_OK);
        CHECK_SOS_EQ(a, b);
    }

    /* --- Rejects --- */
    {
        dspchain_filter_t r;
        dsp_sos_t d;

        r.type = DSPCHAIN_F_LP2;
        r.q = QB;
        r.gain_db = 0.0;

        r.f_hz = 19.99;
        CHECK(dspchain_design_filter(&r, &d) == DSPCHAIN_E_RANGE);
        r.f_hz = 21600.0;
        CHECK(dspchain_design_filter(&r, &d) == DSPCHAIN_E_RANGE);
        r.f_hz = (double)NAN;
        CHECK(dspchain_design_filter(&r, &d) == DSPCHAIN_E_RANGE);

        r.f_hz = 1000.0;
        r.q = 0.09;
        CHECK(dspchain_design_filter(&r, &d) == DSPCHAIN_E_RANGE);
        r.q = 20.01;
        CHECK(dspchain_design_filter(&r, &d) == DSPCHAIN_E_RANGE);
        r.q = QB;

        r.type = DSPCHAIN_F_PEQ;
        r.gain_db = 12.01;
        CHECK(dspchain_design_filter(&r, &d) == DSPCHAIN_E_RANGE);
        r.gain_db = -24.01;
        CHECK(dspchain_design_filter(&r, &d) == DSPCHAIN_E_RANGE);

        r.type = DSPCHAIN_F_LP2;
        r.gain_db = 1.0;
        CHECK(dspchain_design_filter(&r, &d) == DSPCHAIN_E_RANGE);

        r.gain_db = 0.0;
        CHECK(dspchain_design_filter(NULL, &d) == DSPCHAIN_E_PARAM);
    }

    CHECK(test_lt() == 0);
    CHECK(test_shelf_q() == 0);

    puts("PASS: test_dspchain_design");
    return 0;
}
