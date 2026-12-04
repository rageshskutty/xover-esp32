/* usereq: listener EQ design (V2-07c, ADR 0037). Core 0 only, double precision (R4). */
#include "usereq.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

#include "dspblocks.h"

#define FS_HZ             ((double)DSPCHAIN_FS_HZ)
#define TWO_PI            6.283185307179586
#define WORK_READY        0x45515752U   /* "EQWR" */
#define LIMIT_ITERATIONS  20U           /* bisection of the boost scale: 1e-6 of the boost */
#define N_STEPS           5U
#define N_SUB_STEPS       6U

typedef enum { K_PEAK = 0, K_LOW_SHELF, K_HIGH_SHELF } kind_t;

typedef struct {
    kind_t kind;
    double f_hz;
    double q;
} char_filter_t;

/* Plain fixed filters (Q28), docs/requirements.md "Listener EQ" technical note. */
static const char_filter_t k_char[USEREQ_N_CHARS] = {
    {K_LOW_SHELF, 40.0, 0.7071},   /* Rumble */
    {K_PEAK, 60.0, 1.0},           /* Punch */
    {K_PEAK, 150.0, 0.9},          /* Body */
    {K_PEAK, 350.0, 1.2},          /* Boxiness */
    {K_PEAK, 900.0, 1.0},          /* Mids */
    {K_PEAK, 2500.0, 0.9},         /* Presence */
    {K_PEAK, 6500.0, 1.5},         /* Sibilance */
    {K_HIGH_SHELF, 10000.0, 0.7071} /* Air */
};

static const double k_step_db[N_STEPS] = {-6.0, -3.0, 0.0, 1.5, 3.0};          /* Q26 */
static const double k_sub_db[N_SUB_STEPS] = {0.0, -6.0, -3.0, 0.0, 1.5, 3.0};  /* [0] is Off, Q29 */

void usereq_work_init(usereq_work_t *w)
{
    if (w == NULL) {
        return;
    }
    for (uint32_t k = 0U; k < DSPPROT_STATIC_GRID_POINTS; ++k) {
        const double h = sin(0.5 * TWO_PI * dspprot_static_grid_hz(k) / FS_HZ);
        w->phi[k] = h * h;
        w->fixed2[k] = 1.0;
    }
    w->ready = WORK_READY;
}

void usereq_settings_flat(usereq_settings_t *s)
{
    if (s == NULL) {
        return;
    }
    memset(s, 0, sizeof *s);
    s->eq_on = true;
    for (uint32_t b = 0U; b < USEREQ_N_PEQ; ++b) {
        s->peq[b].on = false;
        s->peq[b].f_hz = 1000.0;
        s->peq[b].q = 1.0;
        s->peq[b].gain_db = 0.0;
    }
}

double usereq_step_db(int8_t step)
{
    if (step < USEREQ_STEP_MIN || step > USEREQ_STEP_MAX) {
        return 0.0;
    }
    return k_step_db[step - USEREQ_STEP_MIN];
}

static bool peq_in_range(const usereq_peq_t *p)
{
    if (!(p->f_hz >= USEREQ_PEQ_F_MIN_HZ && p->f_hz <= USEREQ_PEQ_F_MAX_HZ)) {
        return false;
    }
    if (!(p->q >= USEREQ_PEQ_Q_MIN && p->q <= USEREQ_PEQ_Q_MAX)) {
        return false;
    }
    if (!(p->gain_db >= USEREQ_PEQ_GAIN_MIN_DB && p->gain_db <= USEREQ_PEQ_GAIN_MAX_DB)) {
        return false;
    }
    const double steps = p->gain_db / USEREQ_PEQ_GAIN_STEP_DB;
    return steps == floor(steps);
}

static usereq_err_t check_settings(const usereq_settings_t *s)
{
    for (uint32_t c = 0U; c < USEREQ_N_CHARS; ++c) {
        if (s->step[c] < USEREQ_STEP_MIN || s->step[c] > USEREQ_STEP_MAX) {
            return USEREQ_E_RANGE;
        }
    }
    if (s->sub_step < USEREQ_SUB_OFF || s->sub_step > USEREQ_SUB_MAX) {
        return USEREQ_E_RANGE;
    }
    for (uint32_t b = 0U; b < USEREQ_N_PEQ; ++b) {
        if (!peq_in_range(&s->peq[b])) {
            return USEREQ_E_RANGE;
        }
    }
    return USEREQ_OK;
}

static void identity(dsp_sos_t *s)
{
    memset(s, 0, sizeof *s);
    s->b0 = 1.0f;
}

/* Section i (character or band) at gain_db; 0 dB is identity. */
static usereq_err_t design_section(uint32_t i, const usereq_settings_t *s, double gain_db, dsp_sos_t *out)
{
    if (gain_db == 0.0) {
        identity(out);
        return USEREQ_OK;
    }
    dsp_err_t rc;
    if (i < USEREQ_N_CHARS) {
        const char_filter_t *c = &k_char[i];
        if (c->kind == K_LOW_SHELF) {
            rc = dsp_design_shelf_q(DSP_SHELF_LOW, c->f_hz, c->q, gain_db, FS_HZ, out);
        } else if (c->kind == K_HIGH_SHELF) {
            rc = dsp_design_shelf_q(DSP_SHELF_HIGH, c->f_hz, c->q, gain_db, FS_HZ, out);
        } else {
            rc = dsp_design_peq(c->f_hz, c->q, gain_db, FS_HZ, out);
        }
    } else {
        const usereq_peq_t *p = &s->peq[i - USEREQ_N_CHARS];
        rc = dsp_design_peq(p->f_hz, p->q, gain_db, FS_HZ, out);
    }
    return (rc == DSP_OK) ? USEREQ_OK : USEREQ_E_DESIGN;
}

/* |H(e^jw)|^2 of one section from its float coefficients (what the DSP task runs), in the RBJ
 * form with phi = sin^2(w/2), which keeps its precision at low frequencies:
 * ((b0+b1+b2)/2)^2 - phi (4 b0 b2 (1-phi) + b1 (b0+b2)), over the same in a (a0 = 1). */
static double mag2(const dsp_sos_t *s, double phi)
{
    const double b0 = (double)s->b0;
    const double b1 = (double)s->b1;
    const double b2 = (double)s->b2;
    const double a1 = (double)s->a1 + (double)s->da1;
    const double a2 = (double)s->a2 + (double)s->da2;
    const double hb = 0.5 * (b0 + b1 + b2);
    const double ha = 0.5 * (1.0 + a1 + a2);
    const double num = hb * hb - phi * (4.0 * b0 * b2 * (1.0 - phi) + b1 * (b0 + b2));
    const double den = ha * ha - phi * (4.0 * a2 * (1.0 - phi) + a1 * (1.0 + a2));
    return num / den;
}

/* Designs the boosted sections at scale x and returns the peak |H|^2 of the whole cascade (the
 * fixed part is in w->fixed2). */
static usereq_err_t boosted_peak2(const usereq_settings_t *s, const double gain_db[DSPENGINE_EQ_SECTIONS],
                                  double x, const usereq_work_t *w, dsp_sos_t sos[DSPENGINE_EQ_SECTIONS],
                                  double *peak2)
{
    for (uint32_t i = 0U; i < DSPENGINE_EQ_SECTIONS; ++i) {
        if (gain_db[i] > 0.0) {
            const usereq_err_t rc = design_section(i, s, gain_db[i] * x, &sos[i]);
            if (rc != USEREQ_OK) {
                return rc;
            }
        }
    }
    double peak = 0.0;
    for (uint32_t k = 0U; k < DSPPROT_STATIC_GRID_POINTS; ++k) {
        double m = w->fixed2[k];
        for (uint32_t i = 0U; i < DSPENGINE_EQ_SECTIONS; ++i) {
            if (gain_db[i] > 0.0) {
                m *= mag2(&sos[i], w->phi[k]);
            }
        }
        if (m > peak) {
            peak = m;
        }
    }
    *peak2 = peak;
    return USEREQ_OK;
}

usereq_err_t usereq_design(const usereq_settings_t *s, uint32_t sub_mask, usereq_work_t *w,
                           dspengine_eq_t *out, usereq_info_t *info)
{
    if (s == NULL || w == NULL || out == NULL || w->ready != WORK_READY ||
        (sub_mask >> DSPCHAIN_NUM_SLOTS) != 0U) {
        return USEREQ_E_PARAM;
    }
    usereq_err_t rc = check_settings(s);
    if (rc != USEREQ_OK) {
        return rc;
    }

    double gain_db[DSPENGINE_EQ_SECTIONS];
    bool any_boost = false;
    for (uint32_t i = 0U; i < DSPENGINE_EQ_SECTIONS; ++i) {
        if (!s->eq_on) {
            gain_db[i] = 0.0;
        } else if (i < USEREQ_N_CHARS) {
            gain_db[i] = usereq_step_db(s->step[i]);
        } else {
            const usereq_peq_t *p = &s->peq[i - USEREQ_N_CHARS];
            gain_db[i] = p->on ? p->gain_db : 0.0;
        }
        any_boost = any_boost || gain_db[i] > 0.0;
    }

    /* Cuts are never scaled: design them once and keep their product on the grid. */
    dsp_sos_t sos[DSPENGINE_EQ_SECTIONS];
    for (uint32_t i = 0U; i < DSPENGINE_EQ_SECTIONS; ++i) {
        rc = design_section(i, s, gain_db[i] > 0.0 ? 0.0 : gain_db[i], &sos[i]);
        if (rc != USEREQ_OK) {
            return rc;
        }
    }

    double scale = 1.0;
    double peak2 = 1.0;
    if (any_boost) {
        for (uint32_t k = 0U; k < DSPPROT_STATIC_GRID_POINTS; ++k) {
            double m = 1.0;
            for (uint32_t i = 0U; i < DSPENGINE_EQ_SECTIONS; ++i) {
                if (gain_db[i] < 0.0) {
                    m *= mag2(&sos[i], w->phi[k]);
                }
            }
            w->fixed2[k] = m;
        }
        const double limit2 = pow(10.0, (USEREQ_PEAK_MAX_DB + USEREQ_PEAK_TOL_DB) / 10.0);
        rc = boosted_peak2(s, gain_db, 1.0, w, sos, &peak2);
        if (rc != USEREQ_OK) {
            return rc;
        }
        if (peak2 > limit2) {
            /* Neighbour limit: every boost scaled by the same factor; |H| grows with each boost, so
             * the peak grows with the scale and bisection finds the largest scale within the limit. */
            double lo = 0.0;
            double hi = 1.0;
            for (uint32_t it = 0U; it < LIMIT_ITERATIONS; ++it) {
                const double mid = 0.5 * (lo + hi);
                double p2 = 0.0;
                rc = boosted_peak2(s, gain_db, mid, w, sos, &p2);
                if (rc != USEREQ_OK) {
                    return rc;
                }
                if (p2 > limit2) {
                    hi = mid;
                } else {
                    lo = mid;
                }
            }
            scale = lo;
            rc = boosted_peak2(s, gain_db, scale, w, sos, &peak2);
            if (rc != USEREQ_OK) {
                return rc;
            }
        }
    }

    const double peak_db = (peak2 > 1.0) ? 10.0 * log10(peak2) : 0.0;
    const bool sub_off = (s->sub_step == USEREQ_SUB_OFF);
    const double sub_db = k_sub_db[s->sub_step - USEREQ_SUB_OFF];
    const double head_db = peak_db + ((sub_db > 0.0) ? sub_db : 0.0);
    const double prevol_db = (head_db > 0.0) ? -head_db : 0.0;

    for (uint32_t i = 0U; i < DSPENGINE_EQ_SECTIONS; ++i) {
        out->sos[i] = sos[i];
    }
    /* prevol is rounded down, never up: prevol * peak and prevol * sub_lin * peak stay <= 0 dB
     * exactly, not only to float precision. Each loop moves at most a few float steps. */
    const double prevol = pow(10.0, prevol_db / 20.0);
    const double sub_lin = sub_off ? 0.0 : pow(10.0, sub_db / 20.0);
    const float sl = (float)sub_lin;
    const double headroom = 1.0 / sqrt(peak2) / (((double)sl > 1.0) ? (double)sl : 1.0);
    float pv = (float)prevol;
    while ((double)pv > prevol || (double)pv > headroom) {
        pv = nextafterf(pv, 0.0f);
    }
    out->prevol = pv;
    out->sub_lin = sl;
    out->sub_mask = sub_mask;
    if (info != NULL) {
        info->peak_db = peak_db;
        info->prevol_db = prevol_db;
        info->boost_scale = scale;
    }
    return USEREQ_OK;
}
