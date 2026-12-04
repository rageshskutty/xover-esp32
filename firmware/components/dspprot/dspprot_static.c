/*
 * dspprot_static: conservative static bound and peak-gain cap (ADR 0017).
 * Core 0 only. Mirrors conservative_bound_db / check_peak_gain of
 * tools/protection_oracle.py.
 */
#include "dspprot_static.h"

#include <math.h>
#include <stdint.h>

#define GRID_F_MIN_HZ       20.0
#define GRID_F_MAX_HZ       24000.0
#define GRID_STEPS_PER_OCT  96.0
#define FS_HZ               48000.0
#define DB_FLOOR            (-400.0)
#define DB_PER_DECADE       20.0
#define DECADE_BASE         10.0
#define MS_PER_S            1000.0
#define TWO_PI              6.283185307179586

typedef struct {
    dsp_sos_t sos[DSPCHAIN_MAX_FILTERS];
    size_t n;
} cascade_t;

double dspprot_static_grid_hz(uint32_t k)
{
    if (k <= DSPPROT_STATIC_GRID_STEPS) {
        return GRID_F_MIN_HZ * pow(2.0, (double)k / GRID_STEPS_PER_OCT);
    }
    return (k == DSPPROT_STATIC_GRID_POINTS - 1U) ? GRID_F_MAX_HZ : 0.0;
}

void dspprot_static_grid(double f_hz[DSPPROT_STATIC_GRID_POINTS])
{
    for (uint32_t k = 0U; k < DSPPROT_STATIC_GRID_POINTS; k++) {
        f_hz[k] = dspprot_static_grid_hz(k);
    }
}

static dspprot_static_err_t design_list(const dspchain_filter_t *f, size_t n, cascade_t *c)
{
    c->n = n;
    for (size_t i = 0U; i < n; i++) {
        if (dspchain_design_filter(&f[i], &c->sos[i]) != DSPCHAIN_OK) {
            return DSPPROT_STATIC_E_RANGE;
        }
    }
    return DSPPROT_STATIC_OK;
}

/* Magnitude of the cascade at f; 1 for an empty list. */
static double cascade_mag(const cascade_t *c, double f_hz)
{
    double mag = 1.0;
    for (size_t i = 0U; i < c->n; i++) {
        double re = 0.0;
        double im = 0.0;
        if (dsp_sos_eval(&c->sos[i], 1U, FS_HZ, f_hz, &re, &im) != DSP_OK) {
            return NAN;
        }
        mag *= sqrt((re * re) + (im * im));
    }
    return mag;
}

dspprot_static_err_t dspprot_static_bound_db(const dspchain_cfg_t *cfg, size_t out_index,
                                             const double *f_hz, size_t n_points,
                                             double *bound_db)
{
    if (cfg == NULL || f_hz == NULL || bound_db == NULL || n_points == 0U ||
        out_index >= cfg->n_outputs || out_index >= DSPCHAIN_MAX_OUTPUTS) {
        return DSPPROT_STATIC_E_PARAM;
    }
    const dspchain_out_cfg_t *o = &cfg->out[out_index];
    if (o->n_in > DSPCHAIN_MAX_MIX || o->n_filters > DSPCHAIN_MAX_FILTERS) {
        return DSPPROT_STATIC_E_PARAM;
    }
    cascade_t out_c;
    cascade_t pre_c[DSPCHAIN_MAX_MIX];
    dspprot_static_err_t e = design_list(o->filters, o->n_filters, &out_c);
    if (e != DSPPROT_STATIC_OK) {
        return e;
    }
    for (size_t i = 0U; i < o->n_in; i++) {
        pre_c[i].n = 0U;
        for (size_t j = 0U; j < cfg->n_pre && j < DSPCHAIN_MAX_INPUTS; j++) {
            if (cfg->pre[j].channel == o->in[i].channel && cfg->pre[j].n <= DSPCHAIN_MAX_FILTERS) {
                e = design_list(cfg->pre[j].f, cfg->pre[j].n, &pre_c[i]);
                if (e != DSPPROT_STATIC_OK) {
                    return e;
                }
                break;
            }
        }
    }
    const double gain = pow(DECADE_BASE, o->gain_db / DB_PER_DECADE);
    for (size_t k = 0U; k < n_points; k++) {
        const double h_out = cascade_mag(&out_c, f_hz[k]);
        double sum = 0.0;
        for (size_t i = 0U; i < o->n_in; i++) {
            sum += fabs(o->in[i].weight) * cascade_mag(&pre_c[i], f_hz[k]) * h_out;
        }
        sum *= gain;
        if (!isfinite(sum)) {
            return DSPPROT_STATIC_E_RANGE;
        }
        bound_db[k] = (sum > 0.0) ? (DB_PER_DECADE * log10(sum)) : DB_FLOOR;
    }
    return DSPPROT_STATIC_OK;
}

dspprot_static_err_t dspprot_static_check(const dspchain_cfg_t *cfg,
                                          const dspprot_static_limits_t *lim,
                                          double max_db[DSPCHAIN_MAX_OUTPUTS])
{
    if (cfg == NULL || lim == NULL || cfg->n_outputs > DSPCHAIN_MAX_OUTPUTS) {
        return DSPPROT_STATIC_E_PARAM;
    }
    if (max_db != NULL) {
        for (size_t i = 0U; i < DSPCHAIN_MAX_OUTPUTS; i++) {
            max_db[i] = DB_FLOOR;
        }
    }
    if (lim->limit_given && (!isfinite(lim->limit_db) || lim->limit_db > DSPPROT_STATIC_CAP_MAX_DB)) {
        return DSPPROT_STATIC_E_PROTECT;
    }
    /* The grid is walked in chunks so the check fits a small core-0 stack (V2-08d); every point
     * gets exactly the value the whole-grid evaluation gave. */
    double f[DSPPROT_STATIC_CHUNK];
    double b[DSPPROT_STATIC_CHUNK];
    int violated = 0;
    for (size_t i = 0U; i < cfg->n_outputs; i++) {
        const uint8_t slot = cfg->out[i].slot;
        if (slot >= DSPCHAIN_NUM_SLOTS) {
            return DSPPROT_STATIC_E_PARAM;
        }
        const double cap = lim->cap_db[slot];
        if (!isfinite(cap) || cap > DSPPROT_STATIC_CAP_MAX_DB || (lim->limit_given && lim->limit_db > cap)) {
            violated = 1;
            continue;
        }
        double mx = DB_FLOOR;
        for (uint32_t k0 = 0U; k0 < DSPPROT_STATIC_GRID_POINTS; k0 += DSPPROT_STATIC_CHUNK) {
            const uint32_t left = DSPPROT_STATIC_GRID_POINTS - k0;
            const uint32_t n = (left < DSPPROT_STATIC_CHUNK) ? left : DSPPROT_STATIC_CHUNK;
            for (uint32_t j = 0U; j < n; j++) {
                f[j] = dspprot_static_grid_hz(k0 + j);
            }
            const dspprot_static_err_t e = dspprot_static_bound_db(cfg, i, f, n, b);
            if (e != DSPPROT_STATIC_OK) {
                return e;
            }
            for (uint32_t j = 0U; j < n; j++) {
                if (b[j] > mx) {
                    mx = b[j];
                }
            }
        }
        if (max_db != NULL) {
            max_db[i] = mx;
        }
        const double allowed = (lim->limit_given && lim->limit_db < cap) ? lim->limit_db : cap;
        if (mx > allowed) {
            violated = 1;
        }
    }
    return violated ? DSPPROT_STATIC_E_PROTECT : DSPPROT_STATIC_OK;
}

/* Group delay in samples of one section: Re(N'/N) - Re(D'/D) with N' = sum k*c_k*z^-k. */
static double section_tau(const dsp_sos_t *s, double w)
{
    const double b[3] = { (double)s->b0, (double)s->b1, (double)s->b2 };
    const double a[3] = { 1.0, (double)s->a1 + (double)s->da1, (double)s->a2 + (double)s->da2 };
    double nr = 0.0;
    double ni = 0.0;
    double npr = 0.0;
    double npi = 0.0;
    double dr = 0.0;
    double di = 0.0;
    double dpr = 0.0;
    double dpi = 0.0;
    for (uint32_t k = 0U; k < 3U; k++) {
        const double c = cos((double)k * w);
        const double sn = -sin((double)k * w);
        nr += b[k] * c;
        ni += b[k] * sn;
        npr += (double)k * b[k] * c;
        npi += (double)k * b[k] * sn;
        dr += a[k] * c;
        di += a[k] * sn;
        dpr += (double)k * a[k] * c;
        dpi += (double)k * a[k] * sn;
    }
    const double nn = (nr * nr) + (ni * ni);
    const double dd = (dr * dr) + (di * di);
    if (nn <= 0.0 || dd <= 0.0) {
        return NAN;
    }
    return (((npr * nr) + (npi * ni)) / nn) - (((dpr * dr) + (dpi * di)) / dd);
}

dspprot_static_err_t dspprot_static_group_delay_ms(const dspchain_filter_t *f, size_t n,
                                                   double f_hz, double *gd_ms)
{
    if (gd_ms == NULL || (f == NULL && n > 0U) || !isfinite(f_hz)) {
        return DSPPROT_STATIC_E_PARAM;
    }
    const double w = TWO_PI * f_hz / FS_HZ;
    double tau = 0.0;
    for (size_t i = 0U; i < n; i++) {
        dsp_sos_t sos;
        if (dspchain_design_filter(&f[i], &sos) != DSPCHAIN_OK) {
            return DSPPROT_STATIC_E_RANGE;
        }
        tau += section_tau(&sos, w);
    }
    if (!isfinite(tau)) {
        return DSPPROT_STATIC_E_RANGE;
    }
    *gd_ms = tau * MS_PER_S / FS_HZ;
    return DSPPROT_STATIC_OK;
}

dspprot_static_err_t dspprot_static_check_gd(const dspprot_cfg_t *p)
{
    if (p == NULL || p->n_outputs > DSPCHAIN_MAX_OUTPUTS) {
        return DSPPROT_STATIC_E_PARAM;
    }
    for (size_t i = 0U; i < p->n_outputs; i++) {
        double gd = 0.0;
        if (p->out[i].n_weighting > DSPPROT_MAX_WEIGHTING) {
            return DSPPROT_STATIC_E_PARAM;
        }
        const dspprot_static_err_t e = dspprot_static_group_delay_ms(
            p->out[i].weighting, p->out[i].n_weighting, DSPPROT_GD_F_HZ, &gd);
        if (e != DSPPROT_STATIC_OK) {
            return e;
        }
        if (gd > DSPPROT_GD_MAX_MS) {
            return DSPPROT_STATIC_E_PROTECT;
        }
    }
    return DSPPROT_STATIC_OK;
}

const char *dspprot_static_err_str(dspprot_static_err_t e)
{
    switch (e) {
    case DSPPROT_STATIC_OK:        return "OK";
    case DSPPROT_STATIC_E_PARAM:   return "E_PARAM";
    case DSPPROT_STATIC_E_RANGE:   return "E_RANGE";
    case DSPPROT_STATIC_E_PROTECT: return "E_PROTECT";
    default:                       return "E_UNKNOWN";
    }
}
