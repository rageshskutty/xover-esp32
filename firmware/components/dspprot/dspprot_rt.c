/* dspprot RT side (ADR 0021, ADR 0014 section 3). DSP task only: float, no
 * heap, no logging, no locks, no libm, bounded loops (R1). The normative
 * model is tools/protection_dsp_ref.py. */

#include "dspprot_internal.h"

#define Q24_ONE_F      16777216.0f   /* 2^24 */
#define RSQRT_MAGIC    0x5F375A86U
#define RSQRT_STEPS    3U

/* 1/sqrt(x) for finite x > 0 by Newton iteration (no libm in the DSP task).
 * Three steps from the bit-level estimate reach float precision. */
static float rsqrt_f(float x)
{
    union { float f; uint32_t u; } v;
    v.f = x;
    v.u = RSQRT_MAGIC - (v.u >> 1);
    float y = v.f;
    for (uint32_t k = 0U; k < RSQRT_STEPS; ++k) {
        y = y * (1.5f - 0.5f * x * y * y);
    }
    return y;
}

static void hold_update(dspprot_slot_state_t *st)
{
    st->hold_ring[st->hold_pos] = st->hold_cur;
    st->hold_pos = (st->hold_pos + 1U == DSPPROT_HOLD_BUCKETS) ? 0U : st->hold_pos + 1U;
    float m = 0.0f;
    for (uint32_t k = 0U; k < DSPPROT_HOLD_BUCKETS; ++k) {
        m = (st->hold_ring[k] > m) ? st->hold_ring[k] : m;
    }
    st->hold_max = m;
    st->hold_cur = 0.0f;
    st->hold_cnt = 0U;
}

static void thermal_update(const dspprot_slot_cfg_t *c, dspprot_slot_state_t *st)
{
    const float mean = st->rms_acc * (1.0f / (float)DSPPROT_RMS_DECIM);

    if (dsp_is_nan_or_inf(mean)) {
        st->r_th = 0.0f; /* fail closed for this period; ms keeps its history */
    } else {
        float r = 1.0f;
        for (uint8_t k = 0U; k < c->n_th; ++k) {
            st->ms[k] += c->th_c[k] * (mean - st->ms[k]);
            if (st->ms[k] > c->th_ms[k]) {
                const float v = c->th_rms[k] * rsqrt_f(st->ms[k]);
                r = (v < r) ? v : r;
            }
        }
        st->r_th = r;
    }
    st->rms_acc = 0.0f;
    st->rms_cnt = 0U;
}

/* Push r at time t, return the minimum over the last ATTACK samples. */
static float minq_push(dspprot_minq_t *q, uint32_t t, float r)
{
    const uint32_t cap = XOVER_LIMITER_ATTACK_SAMPLES;

    while (q->count > 0U && (t - q->t[q->head]) >= cap) {
        q->head = (q->head + 1U == cap) ? 0U : q->head + 1U;
        --q->count;
    }
    while (q->count > 0U) {
        uint32_t back = q->head + q->count - 1U;
        back = (back >= cap) ? back - cap : back;
        if (q->val[back] < r) {
            break;
        }
        --q->count;
    }
    uint32_t pos = q->head + q->count;
    pos = (pos >= cap) ? pos - cap : pos;
    q->val[pos] = r;
    q->t[pos] = t;
    ++q->count;
    return q->val[q->head];
}

/* Per-sample gain of one slot for the block into st->gain (before linking). */
static void slot_gain(dspprot_slot_t *s, const float *x, size_t n)
{
    const dspprot_slot_cfg_t *c = &s->cfg;
    dspprot_slot_state_t *st = &s->st;
    const float full = (float)DSPPROT_MA_FULL;

    for (size_t i = 0U; i < n; ++i) {
        st->det[i] = x[i];
    }
    dsp_sos_process(c->w, st->wst, c->n_w, st->det, st->det, n);

    for (size_t i = 0U; i < n; ++i) {
        const float w = st->det[i];
        const float a = (w < 0.0f) ? -w : w;
        st->hold_cur = (a > st->hold_cur) ? a : st->hold_cur;
        const float held = (st->hold_cur > st->hold_max) ? st->hold_cur : st->hold_max;
        if (++st->hold_cnt == c->bucket) {
            hold_update(st);
        }
        float r = (held <= c->thr_peak) ? 1.0f : c->thr_peak / held;

        st->rms_acc += x[i] * x[i];
        if (++st->rms_cnt == DSPPROT_RMS_DECIM) {
            thermal_update(c, st);
        }
        r = (st->r_th < r) ? st->r_th : r;
        r = (r > 0.0f) ? r : 0.0f; /* also maps NaN to 0 */
        r = (r < 1.0f) ? r : 1.0f;

        const float m = minq_push(&st->minq, st->t, r);
        const uint32_t q = (uint32_t)(m * Q24_ONE_F + 0.5f);
        st->ma_sum = st->ma_sum - st->ma_ring[st->ma_pos] + q;
        st->ma_ring[st->ma_pos] = q;
        st->ma_pos = (st->ma_pos + 1U == XOVER_LIMITER_ATTACK_SAMPLES) ? 0U : st->ma_pos + 1U;
        /* Work on the attenuation depth e = 1 - g: near g = 1 a float32
         * one-pole on g stalls once a * (1 - g) drops below half an ulp of 1,
         * while e keeps full relative precision and reaches 0 exactly. */
        const float es = (float)(DSPPROT_MA_FULL - st->ma_sum) / full;

        if (es >= st->e) {
            st->e = es;
        } else {
            st->e -= c->rel_a * (st->e - es);
            if ((st->e - es) <= DSPPROT_RELEASE_SNAP) {
                st->e = es;
            }
        }
        st->gain[i] = 1.0f - st->e;
        ++st->t;
    }
}

static void slot_apply(dspprot_slot_t *s, float *buf, size_t n)
{
    dspprot_slot_state_t *st = &s->st;
    const float ceil = s->cfg.ceiling;

    for (size_t i = 0U; i < n; ++i) {
        const float d = st->delay[st->d_pos];
        st->delay[st->d_pos] = buf[i];
        st->d_pos = (st->d_pos + 1U == XOVER_LIMITER_LOOKAHEAD_SAMPLES) ? 0U : st->d_pos + 1U;
        float y = d * st->gain[i];
        y = (y > ceil) ? ceil : y;
        y = (y < -ceil) ? -ceil : y;
        buf[i] = y;
    }
}

static void link_min(dspprot_t *p, uint32_t active, size_t n)
{
    for (uint8_t l = 0U; l < p->n_links; ++l) {
        for (size_t i = 0U; i < n; ++i) {
            float m = 1.0f;
            for (uint8_t k = 0U; k < p->link_n[l]; ++k) {
                const uint8_t idx = p->link_idx[l][k];
                if ((active & (1U << idx)) != 0U) {
                    const float g = p->slots[idx].st.gain[i];
                    m = (g < m) ? g : m;
                }
            }
            for (uint8_t k = 0U; k < p->link_n[l]; ++k) {
                p->slots[p->link_idx[l][k]].st.gain[i] = m;
            }
        }
    }
}

void dspprot_process(void *ctx, float *const buf[DSPCHAIN_NUM_SLOTS],
                     uint32_t slot_mask, size_t n_frames)
{
    dspprot_t *p = (dspprot_t *)ctx;
    uint32_t active = 0U; /* bit per index into p->slots */

    if (p == NULL || buf == NULL) {
        return;
    }
    for (uint8_t i = 0U; i < p->n_slots; ++i) {
        const uint8_t s = p->slots[i].cfg.slot;
        if ((slot_mask & (1U << s)) != 0U && buf[s] != NULL) {
            active |= 1U << i;
        }
    }
    if (n_frames == 0U || n_frames > DSPCHAIN_BLOCK_FRAMES) {
        for (uint8_t i = 0U; i < p->n_slots; ++i) {
            if ((active & (1U << i)) != 0U) {
                float *b = buf[p->slots[i].cfg.slot];
                for (size_t k = 0U; k < n_frames; ++k) {
                    b[k] = 0.0f;
                }
            }
        }
        return;
    }
    for (uint8_t i = 0U; i < p->n_slots; ++i) {
        if ((active & (1U << i)) != 0U) {
            slot_gain(&p->slots[i], buf[p->slots[i].cfg.slot], n_frames);
        }
    }
    link_min(p, active, n_frames);
    for (uint8_t i = 0U; i < p->n_slots; ++i) {
        if ((active & (1U << i)) != 0U) {
            slot_apply(&p->slots[i], buf[p->slots[i].cfg.slot], n_frames);
        }
    }
}
