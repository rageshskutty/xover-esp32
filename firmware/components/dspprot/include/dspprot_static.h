/*
 * dspprot_static (V1-01, ADR 0017): C implementation of check_peak_gain of
 * tools/protection_oracle.py and the per-output static bound evaluator.
 * Core 0 only, double precision allowed.
 */
#ifndef DSPPROT_STATIC_H
#define DSPPROT_STATIC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "dspchain.h"
#include "dspprot.h"

#define DSPPROT_STATIC_CAP_MAX_DB     24.0   /* ADR 0017 (amended 2026-12-04), schema maximum */
#define DSPPROT_STATIC_WARN_DB        18.0   /* ADR 0017: accepted above this, with W_PEAK_GAIN_HIGH */
#define DSPPROT_STATIC_GRID_STEPS     981U   /* floor(96 * log2(24000 / 20)) */
#define DSPPROT_STATIC_GRID_POINTS    983U   /* 20 * 2^(k/96), k = 0..981, then 24000 */

typedef enum {
    DSPPROT_STATIC_OK = 0,
    DSPPROT_STATIC_E_PARAM,    /* NULL, out index >= n_outputs, n_points 0 */
    DSPPROT_STATIC_E_RANGE,    /* a filter fails dspchain_design_filter */
    DSPPROT_STATIC_E_PROTECT   /* cap violated */
} dspprot_static_err_t;

typedef struct {
    double cap_db[DSPCHAIN_NUM_SLOTS]; /* per slot: record peak_gain_cap_db (default 18) */
    double limit_db;                   /* config peak_gain_limit_db; ignored unless limit_given */
    bool limit_given;                  /* the config carries peak_gain_limit_db */
} dspprot_static_limits_t;

/* Fills f_hz[0..DSPPROT_STATIC_GRID_POINTS-1]: f[k] = 20 * 2^(k/96) for k = 0..981, f[982] = 24000. */
void dspprot_static_grid(double f_hz[DSPPROT_STATIC_GRID_POINTS]);

/* Grid point k of dspprot_static_grid, bit-identical to f_hz[k]; 0 for k >= GRID_POINTS. Lets callers
 * walk the grid in chunks instead of holding two 983-point arrays on the stack (V2-08d, ADR 0029). */
double dspprot_static_grid_hz(uint32_t k);

/* Points per chunk used by the callers that walk the grid in pieces (stack budget, ADR 0029). */
#define DSPPROT_STATIC_CHUNK          64U

/* Conservative bound of output cfg->out[out_index] in dB at each frequency:
 * 20*log10( sum_i |w_i| * |H_pre(ch_i)(f)| * |H_out(f)| * 10^(gain_db/20) ).
 * Pre chain of a channel without pre entry is 1. Polarity and delay ignored.
 * A magnitude of exactly 0 gives -400.0 dB. */
dspprot_static_err_t dspprot_static_bound_db(const dspchain_cfg_t *cfg, size_t out_index,
                                             const double *f_hz, size_t n_points,
                                             double *bound_db);

/* ADR 0017. E_PROTECT if: limit_given and limit_db not finite or > CAP_MAX (24); for any
 * configured output, its slot's cap_db not finite or > CAP_MAX, or limit_given and
 * limit_db > cap_db, or max over the grid of bound_db > cap_db (or min(cap_db, limit_db)
 * when limit_given). Without a limit each output is held to its own cap. max_db (optional, may be NULL)
 * receives the per-output maxima, index = out_index, unused entries -400.0. */
dspprot_static_err_t dspprot_static_check(const dspchain_cfg_t *cfg,
                                          const dspprot_static_limits_t *lim,
                                          double max_db[DSPCHAIN_MAX_OUTPUTS]);
/* V1-02, ADR 0014 section 3 design rule: weighting group delay at 20 Hz must not exceed
 * (lookahead - attack) / fs = 10 ms. */
#define DSPPROT_GD_F_HZ   20.0
#define DSPPROT_GD_MAX_MS ((double)(XOVER_LIMITER_LOOKAHEAD_SAMPLES - XOVER_LIMITER_ATTACK_SAMPLES) * 1000.0 / 48000.0)
/* Group delay in ms of the cascade at f_hz (sum of sections). Empty list gives 0. */
dspprot_static_err_t dspprot_static_group_delay_ms(const dspchain_filter_t *f, size_t n,
                                                   double f_hz, double *gd_ms);
/* E_PROTECT if any output's weighting group delay at 20 Hz > DSPPROT_GD_MAX_MS. */
dspprot_static_err_t dspprot_static_check_gd(const dspprot_cfg_t *p);

const char *dspprot_static_err_str(dspprot_static_err_t e); /* "OK","E_PARAM","E_RANGE","E_PROTECT" */

#endif /* DSPPROT_STATIC_H */
