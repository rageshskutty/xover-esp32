/* dspprot core-0 side (ADR 0021): validation, unit conversion, arena layout.
 * Double precision is allowed here (R4). */

#include <math.h>
#include <string.h>

#include "dspprot_internal.h"

#define ARENA_ALIGN      8U
#define MS_PER_S         1000.0

static size_t align_up(size_t n)
{
    return (n + (ARENA_ALIGN - 1U)) & ~(size_t)(ARENA_ALIGN - 1U);
}

static size_t bytes_for(size_t n_slots)
{
    return align_up(sizeof(struct dspprot)) + n_slots * align_up(sizeof(dspprot_slot_t));
}

static int in_range(double v, double lo, double hi)
{
    return isfinite(v) && v >= lo && v <= hi;
}

static double samples_per_ms(void)
{
    return (double)DSPCHAIN_FS_HZ / MS_PER_S;
}

static dspprot_err_t map_chain_err(dspchain_err_t rc)
{
    switch (rc) {
    case DSPCHAIN_OK:
        return DSPPROT_OK;
    case DSPCHAIN_E_RANGE:
        return DSPPROT_E_RANGE;
    case DSPCHAIN_E_UNSTABLE:
        return DSPPROT_E_UNSTABLE;
    default:
        return DSPPROT_E_PARAM;
    }
}

static dspprot_err_t check_output(const dspprot_out_cfg_t *o,
                                  dsp_sos_t w[DSPPROT_MAX_WEIGHTING])
{
    if (o->slot >= DSPCHAIN_NUM_SLOTS || o->n_weighting > DSPPROT_MAX_WEIGHTING ||
        o->n_thermal < 1U || o->n_thermal > DSPPROT_MAX_THERMAL) {
        return DSPPROT_E_PARAM;
    }
    if (!in_range(o->peak_threshold_dbfs, DSPPROT_DBFS_MIN, DSPPROT_DBFS_MAX) ||
        !in_range(o->hold_ms, 0.0, DSPPROT_HOLD_MS_MAX) ||
        !in_range(o->release_ms, DSPPROT_RELEASE_MS_MIN, DSPPROT_RELEASE_MS_MAX) ||
        !in_range(o->ceiling_dbfs, DSPPROT_DBFS_MIN, DSPPROT_DBFS_MAX)) {
        return DSPPROT_E_RANGE;
    }
    for (uint8_t k = 0U; k < o->n_thermal; ++k) {
        if (!in_range(o->thermal[k].rms_threshold_dbfs, DSPPROT_DBFS_MIN, DSPPROT_DBFS_MAX) ||
            !in_range(o->thermal[k].rms_tau_ms, DSPPROT_TAU_MS_MIN, DSPPROT_TAU_MS_MAX)) {
            return DSPPROT_E_RANGE;
        }
        if (k > 0U && !(o->thermal[k].rms_tau_ms > o->thermal[k - 1U].rms_tau_ms)) {
            return DSPPROT_E_RANGE; /* ADR 0014: strictly increasing time constants */
        }
    }
    for (uint8_t k = 0U; k < o->n_weighting; ++k) {
        const dspprot_err_t rc = map_chain_err(dspchain_design_filter(&o->weighting[k], &w[k]));
        if (rc != DSPPROT_OK) {
            return rc;
        }
    }
    return DSPPROT_OK;
}

static dspprot_err_t check_links(const dspprot_cfg_t *cfg, uint32_t mask)
{
    uint32_t seen = 0U;

    if (cfg->n_links > DSPPROT_MAX_LINKS) {
        return DSPPROT_E_PARAM;
    }
    for (uint8_t l = 0U; l < cfg->n_links; ++l) {
        const dspprot_link_t *lk = &cfg->links[l];
        if (lk->n < 2U || lk->n > DSPCHAIN_NUM_SLOTS) {
            return DSPPROT_E_PARAM;
        }
        for (uint8_t m = 0U; m < lk->n; ++m) {
            const uint8_t s = lk->slots[m];
            if (s >= DSPCHAIN_NUM_SLOTS || (mask & (1U << s)) == 0U ||
                (seen & (1U << s)) != 0U) {
                return DSPPROT_E_PARAM;
            }
            seen |= 1U << s;
        }
    }
    return DSPPROT_OK;
}

/* Validates the whole config; fills the designed weighting sections. */
static dspprot_err_t validate(const dspprot_cfg_t *cfg,
                              dsp_sos_t w[DSPCHAIN_MAX_OUTPUTS][DSPPROT_MAX_WEIGHTING],
                              uint32_t *mask_out)
{
    uint32_t mask = 0U;

    if (cfg->n_outputs < 1U || cfg->n_outputs > DSPCHAIN_MAX_OUTPUTS) {
        return DSPPROT_E_PARAM;
    }
    for (uint8_t i = 0U; i < cfg->n_outputs; ++i) {
        const dspprot_err_t rc = check_output(&cfg->out[i], w[i]);
        if (rc != DSPPROT_OK) {
            return rc;
        }
        if ((mask & (1U << cfg->out[i].slot)) != 0U) {
            return DSPPROT_E_PARAM;
        }
        mask |= 1U << cfg->out[i].slot;
    }
    const dspprot_err_t rc = check_links(cfg, mask);
    if (rc == DSPPROT_OK) {
        *mask_out = mask;
    }
    return rc;
}

static void derive(const dspprot_out_cfg_t *o, const dsp_sos_t w[DSPPROT_MAX_WEIGHTING],
                   dspprot_slot_cfg_t *c)
{
    const double spm = samples_per_ms();
    uint32_t hold = (uint32_t)floor(o->hold_ms * spm + 0.5);

    memset(c, 0, sizeof(*c));
    for (uint8_t k = 0U; k < o->n_weighting; ++k) {
        c->w[k] = w[k];
    }
    if (hold < DSPPROT_HOLD_MIN_SAMPLES) {
        hold = DSPPROT_HOLD_MIN_SAMPLES;
    }
    c->bucket = (hold + DSPPROT_HOLD_BUCKETS - 1U) / DSPPROT_HOLD_BUCKETS;
    c->thr_peak = (float)pow(10.0, o->peak_threshold_dbfs / 20.0);
    c->rel_a = (float)(1.0 - exp(-1.0 / (o->release_ms * spm)));
    c->ceiling = (float)pow(10.0, o->ceiling_dbfs / 20.0);
    for (uint8_t k = 0U; k < o->n_thermal; ++k) {
        const double thr = pow(10.0, o->thermal[k].rms_threshold_dbfs / 20.0);
        c->th_rms[k] = (float)thr;
        c->th_ms[k] = (float)(thr * thr);
        c->th_c[k] = (float)(1.0 - exp(-(double)DSPPROT_RMS_DECIM /
                                       (o->thermal[k].rms_tau_ms * spm)));
    }
    c->slot = o->slot;
    c->n_w = o->n_weighting;
    c->n_th = o->n_thermal;
}

void dspprot_slot_reset(dspprot_slot_t *s)
{
    dspprot_slot_state_t *st = &s->st;

    memset(st, 0, sizeof(*st));
    st->r_th = 1.0f;
    for (uint32_t i = 0U; i < XOVER_LIMITER_ATTACK_SAMPLES; ++i) {
        st->ma_ring[i] = DSPPROT_Q24_ONE;
    }
    st->ma_sum = DSPPROT_MA_FULL;
}

dspprot_err_t dspprot_size(const dspprot_cfg_t *cfg, size_t *bytes)
{
    dsp_sos_t w[DSPCHAIN_MAX_OUTPUTS][DSPPROT_MAX_WEIGHTING];
    uint32_t mask = 0U;

    if (cfg == NULL || bytes == NULL) {
        return DSPPROT_E_PARAM;
    }
    const dspprot_err_t rc = validate(cfg, w, &mask);
    if (rc != DSPPROT_OK) {
        return rc;
    }
    *bytes = bytes_for(cfg->n_outputs);
    return DSPPROT_OK;
}

size_t dspprot_size_max(void)
{
    return bytes_for(DSPCHAIN_MAX_OUTPUTS);
}

dspprot_err_t dspprot_build(const dspprot_cfg_t *cfg, void *arena,
                            size_t arena_bytes, dspprot_t **out, size_t *used)
{
    dsp_sos_t w[DSPCHAIN_MAX_OUTPUTS][DSPPROT_MAX_WEIGHTING];
    uint32_t mask = 0U;

    if (cfg == NULL || arena == NULL || out == NULL || used == NULL ||
        ((uintptr_t)arena % ARENA_ALIGN) != 0U) {
        return DSPPROT_E_PARAM;
    }
    const dspprot_err_t rc = validate(cfg, w, &mask);
    if (rc != DSPPROT_OK) {
        return rc;
    }
    const size_t need = bytes_for(cfg->n_outputs);
    if (arena_bytes < need) {
        return DSPPROT_E_NOMEM;
    }

    memset(arena, 0, need);
    dspprot_t *p = (dspprot_t *)arena;
    p->slots = (dspprot_slot_t *)(void *)((uint8_t *)arena + align_up(sizeof(struct dspprot)));
    p->mask = mask;
    p->n_slots = cfg->n_outputs;
    for (uint8_t i = 0U; i < cfg->n_outputs; ++i) {
        derive(&cfg->out[i], w[i], &p->slots[i].cfg);
        dspprot_slot_reset(&p->slots[i]);
    }
    p->n_links = cfg->n_links;
    for (uint8_t l = 0U; l < cfg->n_links; ++l) {
        p->link_n[l] = cfg->links[l].n;
        for (uint8_t m = 0U; m < cfg->links[l].n; ++m) {
            for (uint8_t i = 0U; i < cfg->n_outputs; ++i) {
                if (cfg->out[i].slot == cfg->links[l].slots[m]) {
                    p->link_idx[l][m] = i;
                }
            }
        }
    }
    *out = p;
    *used = need;
    return DSPPROT_OK;
}

uint32_t dspprot_slot_mask(const dspprot_t *p)
{
    return (p == NULL) ? 0U : p->mask;
}

dspprot_err_t dspprot_ceilings(const dspprot_t *p, float ceiling_lin[DSPCHAIN_NUM_SLOTS])
{
    if (p == NULL || ceiling_lin == NULL) {
        return DSPPROT_E_PARAM;
    }
    for (uint32_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
        ceiling_lin[s] = 1.0f;
    }
    for (uint8_t i = 0U; i < p->n_slots; ++i) {
        ceiling_lin[p->slots[i].cfg.slot] = p->slots[i].cfg.ceiling;
    }
    return DSPPROT_OK;
}

dspprot_err_t dspprot_reset(dspprot_t *p)
{
    if (p == NULL) {
        return DSPPROT_E_PARAM;
    }
    for (uint8_t i = 0U; i < p->n_slots; ++i) {
        dspprot_slot_reset(&p->slots[i]);
    }
    return DSPPROT_OK;
}
