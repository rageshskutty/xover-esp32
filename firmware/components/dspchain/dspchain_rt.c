#include "dspchain_internal.h"

dspchain_err_t dspchain_process(dspchain_t *c,
                                const float *const in[DSPCHAIN_MAX_INPUTS],
                                float *const out[DSPCHAIN_NUM_SLOTS],
                                size_t n_frames)
{
    if (c == NULL || in == NULL || out == NULL) {
        return DSPCHAIN_E_PARAM;
    }
    if (n_frames == (size_t)0U || n_frames > (size_t)DSPCHAIN_BLOCK_FRAMES) {
        return DSPCHAIN_E_PARAM;
    }

    for (uint32_t ch = 0U; ch < (uint32_t)DSPCHAIN_MAX_INPUTS; ++ch) {
        const uint32_t bit = (uint32_t)1U << ch;
        if ((c->input_mask & bit) != 0U && in[ch] == NULL) {
            return DSPCHAIN_E_PARAM;
        }
    }
    for (uint32_t slot = 0U; slot < (uint32_t)DSPCHAIN_NUM_SLOTS; ++slot) {
        const uint32_t bit = (uint32_t)1U << slot;
        if ((c->slot_mask & bit) != 0U && out[slot] == NULL) {
            return DSPCHAIN_E_PARAM;
        }
    }

    for (uint32_t i = 0U; i < (uint32_t)c->n_pre; ++i) {
        dspchain_pre_rt_t *p = &c->pre[i];
        dsp_sos_process(p->list.sos, p->list.st, p->list.n,
                        in[p->channel], p->buf, n_frames);
    }

    for (uint32_t i = 0U; i < (uint32_t)c->n_out; ++i) {
        dspchain_out_rt_t *o = &c->out[i];
        const float *src[DSPCHAIN_MAX_MIX];

        for (uint32_t j = 0U; j < (uint32_t)o->n_in; ++j) {
            const uint8_t ch = o->in_ch[j];
            const int8_t pi = c->pre_index[ch];
            if (pi >= 0) {
                src[j] = c->pre[(uint8_t)pi].buf;
            } else {
                src[j] = in[ch];
            }
        }

        /* d must not alias any source; caller contract. */
        float *d = out[o->slot];
        const dsp_err_t mix_rc = dsp_mix_process(src, o->weight, o->n_in, d, n_frames);
        if (mix_rc != DSP_OK) {
            return DSPCHAIN_E_PARAM;
        }
        if (o->list.n > 0U) {
            dsp_sos_process(o->list.sos, o->list.st, o->list.n, d, d, n_frames);
        }
        dsp_gain_process(&o->trim, d, d, n_frames);
        if (o->delay_samples > 0U) {
            dsp_delay_process(&o->delay, d, d, n_frames);
        }
    }

    return DSPCHAIN_OK;
}
