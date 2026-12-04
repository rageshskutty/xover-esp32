#include "dspchain.h"
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

typedef union {
    float f;
    uint32_t u;
} vol_word_t;

static uint32_t vol_to_bits(float lin)
{
    vol_word_t w;
    w.f = lin;
    return w.u;
}

/* Listener EQ phases (ADR 0037), DSP task only. */
#define EQ_IDLE      0U
#define EQ_WAIT_VOL  1U  /* the volume ramps run to the lower pre-volume before the crossfade */
#define EQ_FADE      2U

/* Volume target of slot s: listener volume * pre-volume * Sub level on the sub slots, in [0, 1]. */
static float slot_target(const dspengine_t *e, uint32_t s)
{
    vol_word_t w;
    w.u = e->vol_applied;
    float g = w.f * e->eq_prevol;
    if ((e->eq_sub_mask & (1U << s)) != 0U) {
        g *= e->eq_sub_lin;
    }
    if (!(g >= 0.0f)) {
        g = 0.0f;
    }
    if (g > 1.0f) {
        g = 1.0f;
    }
    return g;
}

static void retarget_volume(dspengine_t *e)
{
    for (uint32_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
        dsp_gain_set_target(&e->vol[s], slot_target(e, s), DSPENGINE_VOL_RAMP_FRAMES);
    }
}

/* RT: aims the volume ramps at the requested value when it changed, then applies them. */
static void apply_volume(dspengine_t *e, float *const out[DSPCHAIN_NUM_SLOTS], size_t n_frames)
{
    const uint32_t req = atomic_load(&e->vol_bits);
    if (req != e->vol_applied) {
        e->vol_applied = req;
        retarget_volume(e);
    }
    for (uint32_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
        dsp_gain_process(&e->vol[s], out[s], out[s], n_frames);
    }
}

static bool sos_is_identity(const dsp_sos_t *s)
{
    return s->b0 == 1.0f && s->b1 == 0.0f && s->b2 == 0.0f && s->a1 == 0.0f && s->a2 == 0.0f &&
           s->da1 == 0.0f && s->da2 == 0.0f;
}

static bool sos_equal(const dsp_sos_t *a, const dsp_sos_t *b)
{
    return a->b0 == b->b0 && a->b1 == b->b1 && a->b2 == b->b2 && a->a1 == b->a1 && a->a2 == b->a2 &&
           a->da1 == b->da1 && a->da2 == b->da2;
}

static bool eq_cur_is_identity(const dspengine_t *e)
{
    for (uint32_t i = 0U; i < DSPENGINE_EQ_SECTIONS; ++i) {
        if (!sos_is_identity(&e->eq_cur[i])) {
            return false;
        }
    }
    return true;
}

static void eq_clear_state(dspengine_t *e)
{
    for (uint32_t c = 0U; c < DSPENGINE_EQ_CHANNELS; ++c) {
        for (uint32_t i = 0U; i < DSPENGINE_EQ_SECTIONS; ++i) {
            e->eq_st[c][i].z1 = 0.0f;
            e->eq_st[c][i].z2 = 0.0f;
            e->eq_st_to[c][i].z1 = 0.0f;
            e->eq_st_to[c][i].z2 = 0.0f;
        }
    }
}

/* The request in eq_mail is the target of a change. eq_req stays 1 until the change is complete,
 * so core 0 does not write the mailbox before then. */
/* Last step of a change: the new cascade and gains are in place, the next request may come. */
static void eq_finish(dspengine_t *e)
{
    for (uint32_t i = 0U; i < DSPENGINE_EQ_SECTIONS; ++i) {
        e->eq_cur[i] = e->eq_mail.sos[i];
    }
    e->eq_flat = eq_cur_is_identity(e);
    if (e->eq_prevol != e->eq_mail.prevol || e->eq_sub_lin != e->eq_mail.sub_lin ||
        e->eq_sub_mask != e->eq_mail.sub_mask) {
        e->eq_prevol = e->eq_mail.prevol;
        e->eq_sub_lin = e->eq_mail.sub_lin;
        e->eq_sub_mask = e->eq_mail.sub_mask;
        retarget_volume(e);
    }
    e->eq_phase = EQ_IDLE;
    atomic_store(&e->eq_req, (uint32_t)0U);
}

/* Crossfade from eq_cur to the request in eq_mail; the new cascade starts from the old one's state. Skipped when
 * the cascade does not change (Sub level or pre-volume only). */
static void eq_start_fade(dspengine_t *e)
{
    bool same = true;
    for (uint32_t i = 0U; i < DSPENGINE_EQ_SECTIONS; ++i) {
        same = same && sos_equal(&e->eq_cur[i], &e->eq_mail.sos[i]);
    }
    if (same) {
        eq_finish(e);
        return;
    }
    for (uint32_t c = 0U; c < DSPENGINE_EQ_CHANNELS; ++c) {
        for (uint32_t i = 0U; i < DSPENGINE_EQ_SECTIONS; ++i) {
            e->eq_st_to[c][i] = e->eq_st[c][i];
        }
    }
    e->eq_fade_done = 0U;
    e->eq_flat = false;
    e->eq_phase = EQ_FADE;
}

/* MUTED and FAULT: nothing is playing, so a request (or one still in progress) applies at once. */
static void eq_inactive(dspengine_t *e)
{
    if (e->eq_phase == EQ_IDLE) {
        if (atomic_load(&e->eq_req) == 0U) {
            return;
        }
    }
    for (uint32_t i = 0U; i < DSPENGINE_EQ_SECTIONS; ++i) {
        e->eq_cur[i] = e->eq_mail.sos[i];
    }
    eq_clear_state(e);
    e->eq_flat = eq_cur_is_identity(e);
    e->eq_prevol = e->eq_mail.prevol;
    e->eq_sub_lin = e->eq_mail.sub_lin;
    e->eq_sub_mask = e->eq_mail.sub_mask;
    e->vol_applied = atomic_load(&e->vol_bits);
    for (uint32_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
        dsp_gain_init(&e->vol[s], slot_target(e, s));
    }
    e->eq_phase = EQ_IDLE;
    atomic_store(&e->eq_req, (uint32_t)0U);
}

/* Block start while the chain runs: takes a request and moves the change on. A lower pre-volume
 * ramps first, so neither end of the change is above the flat level. */
static void eq_active(dspengine_t *e)
{
    if (e->eq_phase == EQ_IDLE && atomic_load(&e->eq_req) != 0U) {
        if (e->eq_mail.prevol < e->eq_prevol) {
            e->eq_prevol = e->eq_mail.prevol;
            e->eq_sub_lin = e->eq_mail.sub_lin;
            e->eq_sub_mask = e->eq_mail.sub_mask;
            retarget_volume(e);
            e->eq_phase = EQ_WAIT_VOL;
        } else {
            eq_start_fade(e);
        }
    }
    /* a crossfade that ended in the last block: the volume moves only from this block on */
    if (e->eq_phase == EQ_FADE && e->eq_fade_done >= DSPENGINE_EQ_FADE_FRAMES) {
        for (uint32_t c = 0U; c < DSPENGINE_EQ_CHANNELS; ++c) {
            for (uint32_t i = 0U; i < DSPENGINE_EQ_SECTIONS; ++i) {
                e->eq_st[c][i] = e->eq_st_to[c][i];
            }
        }
        eq_finish(e);
    }
    if (e->eq_phase == EQ_WAIT_VOL) {
        bool done = true;
        for (uint32_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
            done = done && (e->vol[s].current == e->vol[s].target);
        }
        if (done) {
            eq_start_fade(e);
        }
    }
}

/* Filters input channels 0 and 1 into eq_buf and points eq_in at them; other channels pass. */
static void eq_filter(dspengine_t *e, const float *const in[DSPCHAIN_MAX_INPUTS],
                      const float *eq_in[DSPCHAIN_MAX_INPUTS], size_t n_frames)
{
    const float inv = 1.0f / (float)DSPENGINE_EQ_FADE_FRAMES;
    for (uint32_t c = 0U; c < DSPCHAIN_MAX_INPUTS; ++c) {
        eq_in[c] = in[c];
    }
    if (e->eq_phase != EQ_FADE && e->eq_flat) {
        return;
    }
    for (uint32_t c = 0U; c < DSPENGINE_EQ_CHANNELS; ++c) {
        if (in[c] == NULL) {
            continue;
        }
        float *a = e->eq_buf[c];
        dsp_sos_process(e->eq_cur, e->eq_st[c], DSPENGINE_EQ_SECTIONS, in[c], a, n_frames);
        if (e->eq_phase == EQ_FADE) {
            float *b = e->eq_buf_to;
            dsp_sos_process(e->eq_mail.sos, e->eq_st_to[c], DSPENGINE_EQ_SECTIONS, in[c], b, n_frames);
            for (size_t i = 0U; i < n_frames; ++i) {
                const uint32_t k = e->eq_fade_done + (uint32_t)i + 1U;
                if (k >= DSPENGINE_EQ_FADE_FRAMES) {
                    a[i] = b[i];
                } else {
                    const float t = (float)k * inv;
                    a[i] = a[i] + t * (b[i] - a[i]);
                }
            }
        }
        eq_in[c] = a;
    }
    if (e->eq_phase == EQ_FADE && e->eq_fade_done < DSPENGINE_EQ_FADE_FRAMES) {
        e->eq_fade_done += (uint32_t)n_frames;
    }
}

static void zero_slot(float *out, size_t n_frames)
{
    for (size_t i = 0U; i < n_frames; ++i) {
        out[i] = 0.0f;
    }
}

static void zero_all_outputs(float *const out[DSPCHAIN_NUM_SLOTS], size_t n_frames)
{
    for (uint32_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
        zero_slot(out[s], n_frames);
    }
}

static void set_all_targets(dspengine_t *e, float target, uint32_t frames)
{
    for (uint32_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
        dsp_gain_set_target(&e->sys[s], target, frames);
    }
}

/* Entry to RAMP_UP (ADR 0026): the system gains are at 0 here. With a hook latency the
 * engine first primes it (PRIME); the S7 ramp starts when the prime is complete. */
static void begin_ramp_up(dspengine_t *e)
{
    e->prime_left = e->prime_frames;
    if (e->prime_left == 0U) {
        set_all_targets(e, 1.0f, DSPENGINE_RAMP_UP_FRAMES);
    }
    atomic_store(&e->state, (uint32_t)DSPENGINE_RAMP_UP);
}

/* One PRIME block, outputs already zero. A stop mutes at once, but only when the retired
 * slot is free (it may still hold the chain retired by a swap); until then PRIME holds. */
static void prime_step(dspengine_t *e, const dspchain_t *ch, size_t n_frames)
{
    if (atomic_load(&e->stop_req) != 0U) {
        const dspchain_t *expected = NULL;
        if (atomic_compare_exchange_strong(&e->retired, &expected, ch)) {
            atomic_store(&e->active, NULL);
            atomic_store(&e->stop_req, (uint32_t)0U);
            e->prime_left = 0U;
            atomic_store(&e->state, (uint32_t)DSPENGINE_MUTED);
        }
        return;
    }

    if (e->prime_left > (uint32_t)n_frames) {
        e->prime_left -= (uint32_t)n_frames;
    } else {
        e->prime_left = 0U;
        set_all_targets(e, 1.0f, DSPENGINE_RAMP_UP_FRAMES);
    }
}

void dspengine_init(dspengine_t *e)
{
    if (e == NULL) {
        return;
    }

    atomic_store(&e->pending, NULL);
    atomic_store(&e->retired, NULL);
    atomic_store(&e->active, NULL);
    atomic_store(&e->stop_req, (uint32_t)0U);
    atomic_store(&e->state, (uint32_t)DSPENGINE_MUTED);
    atomic_store(&e->fault_count, (uint32_t)0U);
    atomic_store(&e->block_count, (uint32_t)0U);
    atomic_store(&e->blocked_count, (uint32_t)0U);

    for (uint32_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
        dsp_gain_init(&e->sys[s], 0.0f);
        dsp_gain_init(&e->vol[s], 1.0f);
        e->ceiling_lin[s] = 0.0f;
    }
    atomic_store(&e->vol_bits, vol_to_bits(1.0f));
    e->vol_applied = vol_to_bits(1.0f);

    for (uint32_t i = 0U; i < DSPENGINE_EQ_SECTIONS; ++i) {
        const dsp_sos_t id = {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
        e->eq_cur[i] = id;
        e->eq_mail.sos[i] = id;
    }
    e->eq_mail.prevol = 1.0f;
    e->eq_mail.sub_lin = 1.0f;
    e->eq_mail.sub_mask = 0U;
    atomic_store(&e->eq_req, (uint32_t)0U);
    eq_clear_state(e);
    e->eq_phase = EQ_IDLE;
    e->eq_fade_done = 0U;
    e->eq_flat = true;
    e->eq_prevol = 1.0f;
    e->eq_sub_lin = 1.0f;
    e->eq_sub_mask = 0U;

    e->hook = NULL;
    e->hook_ctx = NULL;
    e->protected_mask = 0U;
    e->prime_frames = 0U;
    e->prime_left = 0U;
}

dspchain_err_t dspengine_set_protect(dspengine_t *e, dspengine_protect_fn fn,
                                     void *ctx, uint32_t covered_mask,
                                     const float ceiling_lin[DSPCHAIN_NUM_SLOTS],
                                     uint32_t latency_frames)
{
    if (e == NULL || fn == NULL || ceiling_lin == NULL ||
        covered_mask == 0U ||
        (covered_mask >> DSPCHAIN_NUM_SLOTS) != 0U ||
        latency_frames > DSPENGINE_PRIME_MAX_FRAMES) {
        return DSPCHAIN_E_PARAM;
    }

    for (uint32_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
        if ((covered_mask & (1U << s)) != 0U) {
            const float c = ceiling_lin[s];
            if (!(c > 0.0f && c <= 1.0f)) {
                return DSPCHAIN_E_PARAM;
            }
        }
    }

    if (atomic_load(&e->state) != (uint32_t)DSPENGINE_MUTED) {
        return DSPCHAIN_E_STATE;
    }

    e->hook = fn;
    e->hook_ctx = ctx;
    e->protected_mask = covered_mask;
    e->prime_frames = latency_frames;

    for (uint32_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
        if ((covered_mask & (1U << s)) != 0U) {
            e->ceiling_lin[s] = ceiling_lin[s];
        } else {
            e->ceiling_lin[s] = 0.0f;
        }
    }

    return DSPCHAIN_OK;
}

dspchain_err_t dspengine_request_activate(dspengine_t *e, const dspchain_t *next)
{
    if (e == NULL || next == NULL) {
        return DSPCHAIN_E_PARAM;
    }

    const uint32_t st = atomic_load(&e->state);
    if (st == (uint32_t)DSPENGINE_FAULT ||
        atomic_load(&e->pending) != NULL ||
        atomic_load(&e->stop_req) != 0U) {
        return DSPCHAIN_E_BUSY;
    }

    if ((dspchain_slot_mask(next) & ~e->protected_mask) != 0U) {
        return DSPCHAIN_E_PROTECT;
    }

    atomic_store(&e->pending, next);
    return DSPCHAIN_OK;
}

dspchain_err_t dspengine_request_stop(dspengine_t *e)
{
    if (e == NULL) {
        return DSPCHAIN_E_PARAM;
    }

    const uint32_t st = atomic_load(&e->state);
    if (st == (uint32_t)DSPENGINE_MUTED || st == (uint32_t)DSPENGINE_FAULT) {
        return DSPCHAIN_E_STATE;
    }

    if (atomic_load(&e->stop_req) != 0U || atomic_load(&e->pending) != NULL) {
        return DSPCHAIN_E_BUSY;
    }

    atomic_store(&e->stop_req, (uint32_t)1U);
    return DSPCHAIN_OK;
}

const dspchain_t *dspengine_take_retired(dspengine_t *e)
{
    if (e == NULL) {
        return NULL;
    }
    return atomic_exchange(&e->retired, NULL);
}

dspchain_err_t dspengine_clear_fault(dspengine_t *e)
{
    if (e == NULL) {
        return DSPCHAIN_E_PARAM;
    }

    if (atomic_load(&e->state) != (uint32_t)DSPENGINE_FAULT) {
        return DSPCHAIN_E_STATE;
    }

    const dspchain_t *old = atomic_exchange(&e->active, NULL);
    if (old != NULL) {
        atomic_store(&e->retired, old);
    }

    atomic_store(&e->stop_req, (uint32_t)0U);
    atomic_store(&e->state, (uint32_t)DSPENGINE_MUTED);
    return DSPCHAIN_OK;
}

dspengine_state_t dspengine_state(const dspengine_t *e)
{
    if (e == NULL) {
        return DSPENGINE_MUTED;
    }
    return (dspengine_state_t)atomic_load(&e->state);
}

uint32_t dspengine_fault_count(const dspengine_t *e)
{
    if (e == NULL) {
        return 0U;
    }
    return atomic_load(&e->fault_count);
}

uint32_t dspengine_block_count(const dspengine_t *e)
{
    if (e == NULL) {
        return 0U;
    }
    return atomic_load(&e->block_count);
}

uint32_t dspengine_blocked_count(const dspengine_t *e)
{
    if (e == NULL) {
        return 0U;
    }
    return atomic_load(&e->blocked_count);
}

void dspengine_process(dspengine_t *e,
                       const float *const in[DSPCHAIN_MAX_INPUTS],
                       float *const out[DSPCHAIN_NUM_SLOTS],
                       size_t n_frames)
{
    uint32_t s;
    uint32_t st;
    uint32_t slot_mask;
    uint32_t stop;
    const dspchain_t *p = NULL;
    const dspchain_t *old = NULL;
    const dspchain_t *ch;
    const float *eq_in[DSPCHAIN_MAX_INPUTS];
    dspchain_err_t rc;

    if (e == NULL || out == NULL || n_frames == 0U ||
        n_frames > DSPCHAIN_BLOCK_FRAMES) {
        return;
    }

    for (s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
        if (out[s] == NULL) {
            return;
        }
    }

    atomic_fetch_add(&e->block_count, (uint32_t)1U);

    st = atomic_load(&e->state);

    if (st == (uint32_t)DSPENGINE_FAULT) {
        eq_inactive(e);
        zero_all_outputs(out, n_frames);
        return;
    }

    if (st == (uint32_t)DSPENGINE_MUTED) {
        eq_inactive(e);
        p = atomic_exchange(&e->pending, NULL);

        if (p != NULL &&
            (dspchain_slot_mask(p) & ~e->protected_mask) != 0U) {
            atomic_fetch_add(&e->blocked_count, (uint32_t)1U);
            atomic_store(&e->retired, p);
            zero_all_outputs(out, n_frames);
            return;
        }

        if (p != NULL) {
            atomic_store(&e->active, p);
            begin_ramp_up(e);
            st = (uint32_t)DSPENGINE_RAMP_UP;
        } else {
            zero_all_outputs(out, n_frames);
            return;
        }
    } else if (st == (uint32_t)DSPENGINE_RUN) {
        if (atomic_load(&e->stop_req) != 0U ||
            atomic_load(&e->pending) != NULL) {
            set_all_targets(e, 0.0f, DSPENGINE_RAMP_DOWN_FRAMES);
            atomic_store(&e->state, (uint32_t)DSPENGINE_RAMP_DOWN);
            st = (uint32_t)DSPENGINE_RAMP_DOWN;
        }
    }

    ch = atomic_load(&e->active);
    if (in == NULL || ch == NULL) {
        goto fault_path;
    }

    /* listener EQ on input channels 0 and 1, before the chain (ADR 0037) */
    eq_active(e);
    eq_filter(e, in, eq_in, n_frames);

    /* engine owns mutable chain state while active */
    rc = dspchain_process((dspchain_t *)ch, eq_in, out, n_frames);
    if (rc != DSPCHAIN_OK) {
        goto fault_path;
    }

    slot_mask = dspchain_slot_mask(ch);

    for (s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
        if ((slot_mask & (1U << s)) == 0U) {
            zero_slot(out[s], n_frames);
        }
    }

    apply_volume(e, out, n_frames); /* before the hook and the ceiling: protection runs last (S5) */

    if (e->hook != NULL) {
        e->hook(e->hook_ctx, out, slot_mask, n_frames);
    }

    for (s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
        if ((slot_mask & (1U << s)) != 0U) {
            if (dsp_check_nan_inf(out[s], n_frames)) {
                goto fault_path;
            }
        }
    }

    if (e->prime_left != 0U) {
        zero_all_outputs(out, n_frames);
        prime_step(e, ch, n_frames);
        return;
    }

    for (s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
        if ((slot_mask & (1U << s)) != 0U) {
            const float c = e->ceiling_lin[s];
            for (size_t i = 0U; i < n_frames; ++i) {
                float v = out[s][i];
                if (v > c) {
                    v = c;
                }
                if (v < -c) {
                    v = -c;
                }
                out[s][i] = v;
            }
        }
    }

    for (s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
        dsp_gain_process(&e->sys[s], out[s], out[s], n_frames);
    }

    if (e->sys[0].remaining == 0U) {
        if (st == (uint32_t)DSPENGINE_RAMP_UP) {
            atomic_store(&e->state, (uint32_t)DSPENGINE_RUN);
        } else if (st == (uint32_t)DSPENGINE_RAMP_DOWN) {
            old = atomic_exchange(&e->active, NULL);
            atomic_store(&e->retired, old);

            stop = atomic_exchange(&e->stop_req, (uint32_t)0U);
            p = atomic_exchange(&e->pending, NULL);

            if (stop != 0U || p == NULL) {
                if (p != NULL) {
                    atomic_store(&e->pending, p);
                }
                atomic_store(&e->state, (uint32_t)DSPENGINE_MUTED);
            } else {
                atomic_store(&e->active, p);
                begin_ramp_up(e);
            }
        }
    }

    return;

fault_path:
    zero_all_outputs(out, n_frames);
    for (s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
        dsp_gain_init(&e->sys[s], 0.0f);
    }
    atomic_store(&e->stop_req, (uint32_t)0U);
    e->prime_left = 0U;
    eq_clear_state(e);
    atomic_fetch_add(&e->fault_count, (uint32_t)1U);
    atomic_store(&e->state, (uint32_t)DSPENGINE_FAULT);
}

dspchain_err_t dspengine_set_volume(dspengine_t *e, float lin)
{
    if (e == NULL || !(lin >= 0.0f && lin <= 1.0f)) {
        return DSPCHAIN_E_PARAM;
    }
    atomic_store(&e->vol_bits, vol_to_bits(lin));
    return DSPCHAIN_OK;
}

static bool sos_finite(const dsp_sos_t *s)
{
    return !dsp_is_nan_or_inf(s->b0) && !dsp_is_nan_or_inf(s->b1) && !dsp_is_nan_or_inf(s->b2) &&
           !dsp_is_nan_or_inf(s->a1) && !dsp_is_nan_or_inf(s->a2) &&
           !dsp_is_nan_or_inf(s->da1) && !dsp_is_nan_or_inf(s->da2);
}

/* Core 0. */
dspchain_err_t dspengine_set_eq(dspengine_t *e, const dspengine_eq_t *eq)
{
    if (e == NULL || eq == NULL) {
        return DSPCHAIN_E_PARAM;
    }
    if (!(eq->prevol > 0.0f && eq->prevol <= 1.0f) ||
        !(eq->sub_lin >= 0.0f && eq->sub_lin <= DSPENGINE_EQ_SUB_MAX_LIN) ||
        eq->prevol * eq->sub_lin > 1.0f ||
        (eq->sub_mask >> DSPCHAIN_NUM_SLOTS) != 0U) {
        return DSPCHAIN_E_PARAM;
    }
    for (uint32_t i = 0U; i < DSPENGINE_EQ_SECTIONS; ++i) {
        if (!sos_finite(&eq->sos[i]) || dsp_check_stable(&eq->sos[i]) != DSP_OK) {
            return DSPCHAIN_E_PARAM;
        }
    }
    if (atomic_load(&e->eq_req) != 0U) {
        return DSPCHAIN_E_BUSY;
    }
    e->eq_mail = *eq;
    atomic_store(&e->eq_req, (uint32_t)1U);
    return DSPCHAIN_OK;
}

void dspengine_float_to_i32(const float *in, int32_t *out, size_t n)
{
    if (in == NULL || out == NULL) {
        return;
    }

    for (size_t i = 0U; i < n; ++i) {
        const float x = in[i];
        if (x != x) {
            out[i] = 0;
        } else if (x >= 1.0f) {
            out[i] = INT32_MAX;
        } else if (x <= -1.0f) {
            out[i] = INT32_MIN;
        } else {
            out[i] = (int32_t)(x * 2147483648.0f);
        }
    }
}
