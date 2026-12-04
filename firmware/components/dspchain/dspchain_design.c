#include "dspchain.h"

#include <math.h>
#include <float.h>

#define DSPCHAIN_PI 3.14159265358979323846

static bool dspchain_finite_d(double v)
{
    return (v == v) && (v <= DBL_MAX) && (v >= -DBL_MAX);
}

static dspchain_err_t dspchain_map_err(dsp_err_t e)
{
    switch (e) {
    case DSP_OK:
        return DSPCHAIN_OK;
    case DSP_E_PARAM:
        return DSPCHAIN_E_PARAM;
    case DSP_E_RANGE:
        return DSPCHAIN_E_RANGE;
    case DSP_E_UNSTABLE:
        return DSPCHAIN_E_UNSTABLE;
    case DSP_E_UNSUPPORTED:
        return DSPCHAIN_E_PARAM;
    case DSP_E_NOMEM:
        return DSPCHAIN_E_PARAM;
    default:
        return DSPCHAIN_E_PARAM;
    }
}

/* Designs the new first-order and bilinear-transformed biquads. */
static dspchain_err_t dspchain_design_new(const dspchain_filter_t *f,
                                          dsp_sos_t *out)
{
    const double fs = (double)DSPCHAIN_FS_HZ;
    const double k = tan(DSPCHAIN_PI * f->f_hz / fs);
    double b0;
    double b1;
    double b2;
    double a1;
    double a2;

    switch (f->type) {
    case DSPCHAIN_F_LP1: {
        const double n = 1.0 + k;
        b0 = k / n;
        b1 = k / n;
        b2 = 0.0;
        a1 = (k - 1.0) / n;
        a2 = 0.0;
        break;
    }
    case DSPCHAIN_F_HP1: {
        const double n = 1.0 + k;
        b0 = 1.0 / n;
        b1 = -1.0 / n;
        b2 = 0.0;
        a1 = (k - 1.0) / n;
        a2 = 0.0;
        break;
    }
    case DSPCHAIN_F_LP2: {
        const double n = 1.0 + k / f->q + k * k;
        b0 = (k * k) / n;
        b1 = 2.0 * b0;
        b2 = b0;
        a1 = 2.0 * (k * k - 1.0) / n;
        a2 = (1.0 - k / f->q + k * k) / n;
        break;
    }
    case DSPCHAIN_F_HP2: {
        const double n = 1.0 + k / f->q + k * k;
        b0 = 1.0 / n;
        b1 = -2.0 * b0;
        b2 = b0;
        a1 = 2.0 * (k * k - 1.0) / n;
        a2 = (1.0 - k / f->q + k * k) / n;
        break;
    }
    case DSPCHAIN_F_AP1: {
        const double a = (k - 1.0) / (k + 1.0);
        b0 = a;
        b1 = 1.0;
        b2 = 0.0;
        a1 = a;
        a2 = 0.0;
        break;
    }
    default:
        return DSPCHAIN_E_PARAM;
    }

    const float a1f = (float)a1;
    const float a2f = (float)a2;

    out->b0 = (float)b0;
    out->b1 = (float)b1;
    out->b2 = (float)b2;
    out->a1 = a1f;
    out->a2 = a2f;
    out->da1 = (float)(a1 - (double)a1f);
    out->da2 = (float)(a2 - (double)a2f);

    if (f->type == DSPCHAIN_F_AP1) {
        out->da1 = 0.0f;
        out->da2 = 0.0f;
    }

    if (dsp_check_stable(out) != DSP_OK) {
        return DSPCHAIN_E_UNSTABLE;
    }
    return DSPCHAIN_OK;
}

/* Linkwitz transform (ADR 0036): zeros at the box (f0, Q0), poles at the target
 * (fp, Qp). Each polynomial is bilinear-transformed with its own prewarp, so both
 * corners land exactly: P(z) = (1 - z^-1)^2 + (k/Q)(1 - z^-2) + k^2 (1 + z^-1)^2,
 * k = tan(pi f / fs). H = N/D is 1 at Nyquist and (k0/kp)^2 at DC. The numerator is
 * plain float32 (worst 0.022 dB over the V2-15 cases, inside ADR 0016); the
 * denominator keeps the split hi/lo form of lp2/hp2. */
static dspchain_err_t dspchain_design_lt(const dspchain_filter_t *f, dsp_sos_t *out)
{
    const double fs = (double)DSPCHAIN_FS_HZ;
    const double k0 = tan(DSPCHAIN_PI * f->f_hz / fs);
    const double kp = tan(DSPCHAIN_PI * f->fp_hz / fs);
    const double n0 = 1.0 + k0 / f->q + k0 * k0;
    const double n1 = 2.0 * (k0 * k0 - 1.0);
    const double n2 = 1.0 - k0 / f->q + k0 * k0;
    const double d0 = 1.0 + kp / f->qp + kp * kp;
    const double a1 = 2.0 * (kp * kp - 1.0) / d0;
    const double a2 = (1.0 - kp / f->qp + kp * kp) / d0;
    const float a1f = (float)a1;
    const float a2f = (float)a2;

    out->b0 = (float)(n0 / d0);
    out->b1 = (float)(n1 / d0);
    out->b2 = (float)(n2 / d0);
    out->a1 = a1f;
    out->a2 = a2f;
    out->da1 = (float)(a1 - (double)a1f);
    out->da2 = (float)(a2 - (double)a2f);
    if (dsp_check_stable(out) != DSP_OK) {
        return DSPCHAIN_E_UNSTABLE;
    }
    return DSPCHAIN_OK;
}

dspchain_err_t dspchain_design_filter(const dspchain_filter_t *f, dsp_sos_t *out)
{
    if (f == NULL || out == NULL) {
        return DSPCHAIN_E_PARAM;
    }

    switch (f->type) {
    case DSPCHAIN_F_LP1:
    case DSPCHAIN_F_HP1:
    case DSPCHAIN_F_LP2:
    case DSPCHAIN_F_HP2:
    case DSPCHAIN_F_PEQ:
    case DSPCHAIN_F_LSHELF:
    case DSPCHAIN_F_HSHELF:
    case DSPCHAIN_F_AP1:
    case DSPCHAIN_F_AP2:
    case DSPCHAIN_F_NOTCH:
    case DSPCHAIN_F_LT:
        break;
    default:
        return DSPCHAIN_E_PARAM;
    }

    if (!dspchain_finite_d(f->f_hz) || f->f_hz < 20.0 || f->f_hz >= 21600.0) {
        return DSPCHAIN_E_RANGE;
    }
    if (!dspchain_finite_d(f->q) || f->q < 0.1 || f->q > 20.0) {
        return DSPCHAIN_E_RANGE;
    }
    if (!dspchain_finite_d(f->gain_db) ||
        f->gain_db < -24.0 || f->gain_db > 12.0) {
        return DSPCHAIN_E_RANGE;
    }
    if (f->gain_db != 0.0 &&
        f->type != DSPCHAIN_F_PEQ &&
        f->type != DSPCHAIN_F_LSHELF &&
        f->type != DSPCHAIN_F_HSHELF) {
        return DSPCHAIN_E_RANGE;
    }
    if (f->type == DSPCHAIN_F_LT) {
        if (!dspchain_finite_d(f->fp_hz) || f->fp_hz < 20.0 || f->fp_hz >= 21600.0) {
            return DSPCHAIN_E_RANGE;
        }
        if (!dspchain_finite_d(f->qp) || f->qp < 0.1 || f->qp > 20.0) {
            return DSPCHAIN_E_RANGE;
        }
        return dspchain_design_lt(f, out);
    }

    switch (f->type) {
    case DSPCHAIN_F_PEQ: {
        const double fs = (double)DSPCHAIN_FS_HZ;
        const dsp_err_t e = dsp_design_peq(f->f_hz, f->q, f->gain_db, fs, out);
        if (e != DSP_OK) {
            return dspchain_map_err(e);
        }
        break;
    }
    case DSPCHAIN_F_LSHELF: {
        const double fs = (double)DSPCHAIN_FS_HZ;
        const dsp_err_t e = dsp_design_shelf_q(DSP_SHELF_LOW, f->f_hz, f->q,
                                               f->gain_db, fs, out);
        if (e != DSP_OK) {
            return dspchain_map_err(e);
        }
        break;
    }
    case DSPCHAIN_F_HSHELF: {
        const double fs = (double)DSPCHAIN_FS_HZ;
        const dsp_err_t e = dsp_design_shelf_q(DSP_SHELF_HIGH, f->f_hz, f->q,
                                               f->gain_db, fs, out);
        if (e != DSP_OK) {
            return dspchain_map_err(e);
        }
        break;
    }
    case DSPCHAIN_F_AP2: {
        const double fs = (double)DSPCHAIN_FS_HZ;
        const dsp_err_t e = dsp_design_allpass(f->f_hz, f->q, fs, out);
        if (e != DSP_OK) {
            return dspchain_map_err(e);
        }
        break;
    }
    case DSPCHAIN_F_NOTCH: {
        const double fs = (double)DSPCHAIN_FS_HZ;
        const dsp_err_t e = dsp_design_notch(f->f_hz, f->q, fs, out);
        if (e != DSP_OK) {
            return dspchain_map_err(e);
        }
        break;
    }
    case DSPCHAIN_F_LP1:
    case DSPCHAIN_F_HP1:
    case DSPCHAIN_F_LP2:
    case DSPCHAIN_F_HP2:
    case DSPCHAIN_F_AP1:
        return dspchain_design_new(f, out);
    default:
        return DSPCHAIN_E_PARAM;
    }

    if (dsp_check_stable(out) != DSP_OK) {
        return DSPCHAIN_E_UNSTABLE;
    }
    return DSPCHAIN_OK;
}
