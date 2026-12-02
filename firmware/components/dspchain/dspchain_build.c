#include "dspchain_internal.h"

#include <string.h>
#include <math.h>
#include <stdint.h>

#define DSPCHAIN_ALIGN8(x) (((x) + 7U) & ~(size_t)7U)

static dspchain_err_t validate_cfg(const dspchain_cfg_t *cfg)
{
    uint32_t input_mask = 0U;
    uint32_t pre_mask = 0U;
    uint32_t slot_mask = 0U;

    const uint32_t n_in = (uint32_t)cfg->n_inputs;
    if (n_in == 0U || n_in > DSPCHAIN_MAX_INPUTS) {
        return DSPCHAIN_E_PARAM;
    }
    for (uint32_t i = 0U; i < n_in; i++) {
        const uint32_t ch = (uint32_t)cfg->inputs[i];
        if (ch >= DSPCHAIN_MAX_INPUTS) {
            return DSPCHAIN_E_PARAM;
        }
        if ((input_mask & (1U << ch)) != 0U) {
            return DSPCHAIN_E_PARAM;
        }
        input_mask |= (1U << ch);
    }

    const uint32_t n_pre = (uint32_t)cfg->n_pre;
    if (n_pre > DSPCHAIN_MAX_INPUTS) {
        return DSPCHAIN_E_PARAM;
    }
    for (uint32_t i = 0U; i < n_pre; i++) {
        const uint32_t ch = (uint32_t)cfg->pre[i].channel;
        if (ch >= DSPCHAIN_MAX_INPUTS) {
            return DSPCHAIN_E_PARAM;
        }
        if ((input_mask & (1U << ch)) == 0U) {
            return DSPCHAIN_E_PARAM;
        }
        if ((pre_mask & (1U << ch)) != 0U) {
            return DSPCHAIN_E_PARAM;
        }
        pre_mask |= (1U << ch);
        if ((uint32_t)cfg->pre[i].n > DSPCHAIN_MAX_FILTERS) {
            return DSPCHAIN_E_PARAM;
        }
    }

    const uint32_t n_out = (uint32_t)cfg->n_outputs;
    if (n_out == 0U || n_out > DSPCHAIN_MAX_OUTPUTS) {
        return DSPCHAIN_E_PARAM;
    }
    for (uint32_t i = 0U; i < n_out; i++) {
        const dspchain_out_cfg_t *o = &cfg->out[i];
        const uint32_t slot = (uint32_t)o->slot;
        if (slot >= DSPCHAIN_NUM_SLOTS) {
            return DSPCHAIN_E_PARAM;
        }
        if ((slot_mask & (1U << slot)) != 0U) {
            return DSPCHAIN_E_PARAM;
        }
        slot_mask |= (1U << slot);
        const uint32_t n_mix = (uint32_t)o->n_in;
        if (n_mix == 0U || n_mix > DSPCHAIN_MAX_MIX) {
            return DSPCHAIN_E_PARAM;
        }
        uint32_t mix_mask = 0U;
        for (uint32_t j = 0U; j < n_mix; j++) {
            const uint32_t ch = (uint32_t)o->in[j].channel;
            if (ch >= DSPCHAIN_MAX_INPUTS) {
                return DSPCHAIN_E_PARAM;
            }
            if ((input_mask & (1U << ch)) == 0U) {
                return DSPCHAIN_E_PARAM;
            }
            if ((mix_mask & (1U << ch)) != 0U) {
                return DSPCHAIN_E_PARAM;
            }
            mix_mask |= (1U << ch);
        }
        if ((uint32_t)o->n_filters > DSPCHAIN_MAX_FILTERS) {
            return DSPCHAIN_E_PARAM;
        }
    }

    for (uint32_t i = 0U; i < n_out; i++) {
        const dspchain_out_cfg_t *o = &cfg->out[i];
        const uint32_t n_mix = (uint32_t)o->n_in;
        for (uint32_t j = 0U; j < n_mix; j++) {
            const double w = o->in[j].weight;
            if (!(w == w) || w == 0.0 || fabs(w) > 4.0) {
                return DSPCHAIN_E_RANGE;
            }
        }
        const double g = o->gain_db;
        if (!(g == g) || g < -60.0 || g > 12.0) {
            return DSPCHAIN_E_RANGE;
        }
        if (o->polarity != 1 && o->polarity != -1) {
            return DSPCHAIN_E_RANGE;
        }
        if ((uint32_t)o->delay_samples > DSP_MAX_DELAY_SAMPLES) {
            return DSPCHAIN_E_RANGE;
        }
    }

    uint32_t total = 0U;
    for (uint32_t i = 0U; i < n_pre; i++) {
        total += (uint32_t)cfg->pre[i].n;
    }
    for (uint32_t i = 0U; i < n_out; i++) {
        total += (uint32_t)cfg->out[i].n_filters;
    }
    if (total > DSPCHAIN_MAX_SECTIONS) {
        return DSPCHAIN_E_RESOURCE;
    }

    for (uint32_t i = 0U; i < n_pre; i++) {
        const uint32_t nf = (uint32_t)cfg->pre[i].n;
        for (uint32_t k = 0U; k < nf; k++) {
            dsp_sos_t tmp;
            const dspchain_err_t e = dspchain_design_filter(&cfg->pre[i].f[k], &tmp);
            if (e != DSPCHAIN_OK) {
                return e;
            }
        }
    }
    for (uint32_t i = 0U; i < n_out; i++) {
        const uint32_t nf = (uint32_t)cfg->out[i].n_filters;
        for (uint32_t k = 0U; k < nf; k++) {
            dsp_sos_t tmp;
            const dspchain_err_t e = dspchain_design_filter(&cfg->out[i].filters[k], &tmp);
            if (e != DSPCHAIN_OK) {
                return e;
            }
        }
    }

    return DSPCHAIN_OK;
}

static size_t layout_chain(void *base, const dspchain_cfg_t *cfg)
{
    size_t off = DSPCHAIN_ALIGN8(sizeof(dspchain_t));
    dspchain_t *c = (dspchain_t *)base;
    const uint32_t n_pre = (uint32_t)cfg->n_pre;
    const uint32_t n_out = (uint32_t)cfg->n_outputs;
    uint32_t stored = 0U;

    if (c != NULL) {
        memset(c, 0, sizeof(*c));
        c->n_out = (uint8_t)n_out;
        for (uint32_t i = 0U; i < DSPCHAIN_MAX_INPUTS; i++) {
            c->pre_index[i] = (int8_t)-1;
        }
        for (uint32_t i = 0U; i < (uint32_t)cfg->n_inputs; i++) {
            c->input_mask |= (uint32_t)(1U << cfg->inputs[i]);
        }
        for (uint32_t i = 0U; i < n_out; i++) {
            c->slot_mask |= (uint32_t)(1U << cfg->out[i].slot);
        }
        uint32_t total = 0U;
        for (uint32_t i = 0U; i < n_pre; i++) {
            total += (uint32_t)cfg->pre[i].n;
        }
        for (uint32_t i = 0U; i < n_out; i++) {
            total += (uint32_t)cfg->out[i].n_filters;
        }
        c->section_count = total;
    }

    for (uint32_t i = 0U; i < n_pre; i++) {
        const dspchain_pre_t *pc = &cfg->pre[i];
        const uint32_t nf = (uint32_t)pc->n;
        if (nf == 0U) {
            continue; /* identity pre entry: not stored */
        }
        const uint32_t idx = stored;
        stored++;
        if (c != NULL) {
            c->n_pre = (uint8_t)stored;
            c->pre_index[pc->channel] = (int8_t)idx;
            c->pre[idx].channel = pc->channel;
            c->pre[idx].list.n = nf;
            c->pre[idx].list.sos = (dsp_sos_t *)((uint8_t *)base + off);
            for (uint32_t k = 0U; k < nf; k++) {
                (void)dspchain_design_filter(&pc->f[k], &c->pre[idx].list.sos[k]);
            }
        }
        off += DSPCHAIN_ALIGN8((size_t)nf * sizeof(dsp_sos_t));
        if (c != NULL) {
            c->pre[idx].list.st = (dsp_state_t *)((uint8_t *)base + off);
            memset(c->pre[idx].list.st, 0, (size_t)nf * sizeof(dsp_state_t));
        }
        off += DSPCHAIN_ALIGN8((size_t)nf * sizeof(dsp_state_t));
        if (c != NULL) {
            c->pre[idx].buf = (float *)((uint8_t *)base + off);
            memset(c->pre[idx].buf, 0, (size_t)DSPCHAIN_BLOCK_FRAMES * sizeof(float));
        }
        off += DSPCHAIN_ALIGN8((size_t)DSPCHAIN_BLOCK_FRAMES * sizeof(float));
    }

    for (uint32_t i = 0U; i < n_out; i++) {
        const dspchain_out_cfg_t *oc = &cfg->out[i];
        const uint32_t nf = (uint32_t)oc->n_filters;
        const uint32_t ds = (uint32_t)oc->delay_samples;
        if (c != NULL) {
            c->out[i].slot = oc->slot;
            c->out[i].n_in = oc->n_in;
            for (uint32_t j = 0U; j < (uint32_t)oc->n_in; j++) {
                c->out[i].in_ch[j] = oc->in[j].channel;
                c->out[i].weight[j] = (float)oc->in[j].weight;
            }
            const float v = (float)oc->polarity * dsp_db_to_linear((float)oc->gain_db);
            dsp_gain_init(&c->out[i].trim, v);
            c->out[i].delay_samples = ds;
            c->out[i].list.n = nf;
        }
        if (nf > 0U) {
            const size_t sos_sz = DSPCHAIN_ALIGN8((size_t)nf * sizeof(dsp_sos_t));
            if (c != NULL) {
                c->out[i].list.sos = (dsp_sos_t *)((uint8_t *)base + off);
                for (uint32_t k = 0U; k < nf; k++) {
                    (void)dspchain_design_filter(&oc->filters[k], &c->out[i].list.sos[k]);
                }
            }
            off += sos_sz;
            const size_t st_sz = DSPCHAIN_ALIGN8((size_t)nf * sizeof(dsp_state_t));
            if (c != NULL) {
                c->out[i].list.st = (dsp_state_t *)((uint8_t *)base + off);
                memset(c->out[i].list.st, 0, (size_t)nf * sizeof(dsp_state_t));
            }
            off += st_sz;
        } else if (c != NULL) {
            c->out[i].list.sos = NULL;
            c->out[i].list.st = NULL;
        }
        if (ds > 0U) {
            const size_t dbuf_sz = DSPCHAIN_ALIGN8((size_t)ds * sizeof(float));
            if (c != NULL) {
                float *dbuf = (float *)((uint8_t *)base + off);
                (void)dsp_delay_init(&c->out[i].delay, dbuf, (size_t)ds, (size_t)ds);
            }
            off += dbuf_sz;
        }
    }

    return off;
}

dspchain_err_t dspchain_size(const dspchain_cfg_t *cfg, size_t *bytes)
{
    if (cfg == NULL || bytes == NULL) {
        return DSPCHAIN_E_PARAM;
    }
    const dspchain_err_t e = validate_cfg(cfg);
    if (e != DSPCHAIN_OK) {
        return e;
    }
    *bytes = layout_chain(NULL, cfg);
    return DSPCHAIN_OK;
}

dspchain_err_t dspchain_build(const dspchain_cfg_t *cfg, void *arena,
                              size_t arena_bytes, dspchain_t **out,
                              size_t *used)
{
    if (cfg == NULL || out == NULL || used == NULL) {
        return DSPCHAIN_E_PARAM;
    }
    *out = NULL;
    *used = 0U;

    const dspchain_err_t e = validate_cfg(cfg);
    if (e != DSPCHAIN_OK) {
        return e;
    }
    if (arena == NULL) {
        return DSPCHAIN_E_PARAM;
    }
    if (((uintptr_t)arena & (uintptr_t)7U) != (uintptr_t)0U) {
        return DSPCHAIN_E_PARAM;
    }
    const size_t need = layout_chain(NULL, cfg);
    if (arena_bytes < need) {
        return DSPCHAIN_E_NOMEM;
    }
    memset(arena, 0, need);
    (void)layout_chain(arena, cfg);
    *used = need;
    *out = (dspchain_t *)arena;
    return DSPCHAIN_OK;
}

uint32_t dspchain_slot_mask(const dspchain_t *c)
{
    return (c != NULL) ? c->slot_mask : 0U;
}

size_t dspchain_section_count(const dspchain_t *c)
{
    return (c != NULL) ? (size_t)c->section_count : (size_t)0U;
}
