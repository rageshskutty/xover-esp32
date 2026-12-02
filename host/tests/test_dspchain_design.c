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

        g.type = DSPCHAIN_F_LSHELF;
        g.f_hz = 100.0;
        CHECK(dspchain_design_filter(&g, &a) == DSPCHAIN_OK);
        CHECK(dsp_design_shelf(DSP_SHELF_LOW, g.f_hz, g.gain_db, 48000.0, &b)
              == DSP_OK);
        CHECK_SOS_EQ(a, b);

        g.type = DSPCHAIN_F_HSHELF;
        g.f_hz = 10000.0;
        CHECK(dspchain_design_filter(&g, &a) == DSPCHAIN_OK);
        CHECK(dsp_design_shelf(DSP_SHELF_HIGH, g.f_hz, g.gain_db, 48000.0, &b)
              == DSP_OK);
        CHECK_SOS_EQ(a, b);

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

    puts("PASS: test_dspchain_design");
    return 0;
}
