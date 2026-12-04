/* V2-07c listener EQ stage in the engine (ADR 0037). Analytic checks with DC input and pure-gain
 * sections (b0 = g, the rest 0), so every expected sample is known exactly:
 * - flat EQ passes the input unchanged; the EQ acts on input channels 0 and 1 only;
 * - a change crossfades per sample over DSPENGINE_EQ_FADE_FRAMES with no step (S7);
 * - a boost lowers the volume first and a cut raises it last, so the level never goes above the flat
 *   level (docs/requirements.md "Volume and driver protection");
 * - Sub level Off ramps only the sub slots to 0 (Q29, S7);
 * - bad requests are rejected, a second request waits (E_BUSY), MUTED applies at once;
 * - protection still runs last and an unprotected chain is still rejected (S5, S6);
 * - NaN at the input still faults (R6). */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "dspchain.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

#define FS_HZ          48000U
#define S7_DOWN_FRAMES (FS_HZ * 5U / 1000U)    /* 5 ms */
#define S7_UP_FRAMES   (FS_HZ * 20U / 1000U)   /* 20 ms */
#define RUN_BLOCKS     20U                      /* ramp up (1000 frames) is over after 16 blocks */
#define CAP_BLOCKS     40U                      /* 2560 frames: a volume ramp plus a crossfade */
#define CAP_FRAMES     (CAP_BLOCKS * DSPCHAIN_BLOCK_FRAMES)
#define N_SLOTS_USED   4U
#define SUB_SLOT       4U
#define PROT_MASK      0x17U                    /* slots 0, 1, 2, 4 */
#define DC             0.5f
#define EPS            1e-6f

static _Alignas(8) uint8_t s_arena[65536];
static const float k_ceil1[DSPCHAIN_NUM_SLOTS] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
static const float k_ceil_q[DSPCHAIN_NUM_SLOTS] = {0.25f, 0.25f, 0.25f, 0.25f, 0.25f, 0.25f};
static uint32_t s_hook_calls;

static void hook_count(void *ctx, float *const buf[DSPCHAIN_NUM_SLOTS], uint32_t slot_mask, size_t n)
{
    (void)ctx;
    (void)buf;
    (void)slot_mask;
    (void)n;
    ++s_hook_calls;
}

/* slot 0 <- ch 0, slot 1 <- ch 1, slot 2 <- ch 2, slot 4 (sub) <- ch 0 */
static void cfg_outputs(dspchain_cfg_t *cfg)
{
    static const uint8_t slot[N_SLOTS_USED] = {0U, 1U, 2U, SUB_SLOT};
    static const uint8_t ch[N_SLOTS_USED] = {0U, 1U, 2U, 0U};
    memset(cfg, 0, sizeof *cfg);
    cfg->n_inputs = 3U;
    for (uint8_t i = 0U; i < 3U; ++i) {
        cfg->inputs[i] = i;
    }
    cfg->n_outputs = N_SLOTS_USED;
    for (uint32_t o = 0U; o < N_SLOTS_USED; ++o) {
        cfg->out[o].slot = slot[o];
        cfg->out[o].n_in = 1U;
        cfg->out[o].in[0].channel = ch[o];
        cfg->out[o].in[0].weight = 1.0;
        cfg->out[o].polarity = 1;
    }
}

static void eq_flat(dspengine_eq_t *eq)
{
    memset(eq, 0, sizeof *eq);
    for (uint32_t i = 0U; i < DSPENGINE_EQ_SECTIONS; ++i) {
        eq->sos[i].b0 = 1.0f;
    }
    eq->prevol = 1.0f;
    eq->sub_lin = 1.0f;
    eq->sub_mask = 1U << SUB_SLOT;
}

typedef struct {
    float s[DSPCHAIN_NUM_SLOTS][CAP_FRAMES];
    size_t n;
} cap_t;

/* nblocks of DC on channels 0..2; captures every slot when cap is not NULL. */
static void run(dspengine_t *e, size_t nblocks, float dc, cap_t *cap)
{
    float inbuf[DSPCHAIN_BLOCK_FRAMES];
    float outbuf[DSPCHAIN_NUM_SLOTS][DSPCHAIN_BLOCK_FRAMES];
    for (size_t b = 0U; b < nblocks; ++b) {
        for (size_t i = 0U; i < DSPCHAIN_BLOCK_FRAMES; ++i) {
            inbuf[i] = dc;
        }
        const float *in[DSPCHAIN_MAX_INPUTS] = { inbuf, inbuf, inbuf, NULL, NULL, NULL };
        float *out[DSPCHAIN_NUM_SLOTS] = { outbuf[0], outbuf[1], outbuf[2], outbuf[3], outbuf[4], outbuf[5] };
        dspengine_process(e, in, out, DSPCHAIN_BLOCK_FRAMES);
        if (cap != NULL && cap->n + DSPCHAIN_BLOCK_FRAMES <= CAP_FRAMES) {
            for (uint32_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
                memcpy(&cap->s[s][cap->n], outbuf[s], sizeof outbuf[s]);
            }
            cap->n += DSPCHAIN_BLOCK_FRAMES;
        }
    }
}

static int start(dspengine_t *e, const float ceil[DSPCHAIN_NUM_SLOTS])
{
    dspchain_cfg_t cfg;
    cfg_outputs(&cfg);
    dspchain_t *ch = NULL;
    size_t used = 0U;
    CHECK(dspchain_build(&cfg, s_arena, sizeof s_arena, &ch, &used) == DSPCHAIN_OK);
    dspengine_init(e);
    CHECK(dspengine_set_protect(e, hook_count, NULL, PROT_MASK, ceil, 0U) == DSPCHAIN_OK);
    CHECK(dspengine_request_activate(e, ch) == DSPCHAIN_OK);
    run(e, RUN_BLOCKS, DC, NULL);
    CHECK(dspengine_state(e) == DSPENGINE_RUN);
    return 0;
}

/* Index of the first sample within EPS of `to`, or n. */
static size_t first_at(const float *c, size_t n, float to)
{
    for (size_t i = 0U; i < n; ++i) {
        if (fabsf(c[i] - to) <= EPS) {
            return i;
        }
    }
    return n;
}

static float max_step(const float *c, size_t n)
{
    float m = 0.0f;
    for (size_t i = 1U; i < n; ++i) {
        const float d = fabsf(c[i] - c[i - 1U]);
        if (d > m) {
            m = d;
        }
    }
    return m;
}

static int test_param(void)
{
    static dspengine_t e;
    dspengine_eq_t eq;
    dspengine_init(&e);
    eq_flat(&eq);
    CHECK(dspengine_set_eq(NULL, &eq) == DSPCHAIN_E_PARAM);
    CHECK(dspengine_set_eq(&e, NULL) == DSPCHAIN_E_PARAM);
    const float bad_prevol[] = {0.0f, -0.1f, 1.001f, NAN, INFINITY};
    for (size_t i = 0U; i < sizeof bad_prevol / sizeof bad_prevol[0]; ++i) {
        eq_flat(&eq);
        eq.prevol = bad_prevol[i];
        CHECK(dspengine_set_eq(&e, &eq) == DSPCHAIN_E_PARAM);
    }
    const float bad_sub[] = {-0.01f, 1.42f, NAN};
    for (size_t i = 0U; i < sizeof bad_sub / sizeof bad_sub[0]; ++i) {
        eq_flat(&eq);
        eq.prevol = 0.5f;
        eq.sub_lin = bad_sub[i];
        CHECK(dspengine_set_eq(&e, &eq) == DSPCHAIN_E_PARAM);
    }
    eq_flat(&eq);
    eq.sub_lin = 1.2f; /* net boost on the sub: prevol * sub_lin > 1 */
    CHECK(dspengine_set_eq(&e, &eq) == DSPCHAIN_E_PARAM);
    eq_flat(&eq);
    eq.sub_mask = 1U << DSPCHAIN_NUM_SLOTS;
    CHECK(dspengine_set_eq(&e, &eq) == DSPCHAIN_E_PARAM);
    eq_flat(&eq);
    eq.sos[3].a2 = 1.0f; /* pole on the unit circle */
    CHECK(dspengine_set_eq(&e, &eq) == DSPCHAIN_E_PARAM);
    eq_flat(&eq);
    eq.sos[10].b1 = NAN;
    CHECK(dspengine_set_eq(&e, &eq) == DSPCHAIN_E_PARAM);

    /* MUTED: taken at the next block, so a second request is accepted after one block */
    eq_flat(&eq);
    eq.prevol = 0.5f;
    CHECK(dspengine_set_eq(&e, &eq) == DSPCHAIN_OK);
    CHECK(dspengine_set_eq(&e, &eq) == DSPCHAIN_E_BUSY);
    run(&e, 1U, DC, NULL);
    CHECK(dspengine_set_eq(&e, &eq) == DSPCHAIN_OK);
    return 0;
}

static int test_flat_and_channels(void)
{
    static dspengine_t e;
    static cap_t cap;
    dspengine_eq_t eq;
    CHECK(start(&e, k_ceil1) == 0);
    eq_flat(&eq);
    CHECK(dspengine_set_eq(&e, &eq) == DSPCHAIN_OK);
    cap.n = 0U;
    run(&e, CAP_BLOCKS, DC, &cap);
    for (size_t i = 0U; i < cap.n; ++i) {
        CHECK(cap.s[0][i] == DC && cap.s[1][i] == DC && cap.s[2][i] == DC && cap.s[SUB_SLOT][i] == DC);
    }

    /* cut to half on channels 0 and 1: slots 0, 1 and the sub (from ch 0) follow, slot 2 (ch 2) does not */
    eq.sos[0].b0 = 0.5f;
    CHECK(dspengine_set_eq(&e, &eq) == DSPCHAIN_OK);
    CHECK(dspengine_set_eq(&e, &eq) == DSPCHAIN_E_BUSY);
    cap.n = 0U;
    run(&e, CAP_BLOCKS, DC, &cap);
    const size_t at = first_at(cap.s[0], cap.n, 0.25f);
    const float step = max_step(cap.s[0], cap.n);
    printf("eq crossfade: %zu frames, largest step %.3g (S7 needs >= %u frames)\n", at + 1U,
           (double)step, S7_UP_FRAMES);
    CHECK(at + 1U == DSPENGINE_EQ_FADE_FRAMES);
    CHECK(step <= 0.25f / (float)DSPENGINE_EQ_FADE_FRAMES + EPS);
    CHECK(step <= 0.001f); /* -60 dBFS */
    for (size_t i = 1U; i < cap.n; ++i) {
        CHECK(cap.s[0][i] <= cap.s[0][i - 1U]);
        CHECK(cap.s[1][i] == cap.s[0][i]);
        CHECK(cap.s[SUB_SLOT][i] == cap.s[0][i]);
        CHECK(cap.s[2][i] == DC);
    }
    CHECK(fabsf(cap.s[0][cap.n - 1U] - 0.25f) <= EPS);
    run(&e, 1U, DC, NULL);
    CHECK(dspengine_set_eq(&e, &eq) == DSPCHAIN_OK); /* idle again */
    return 0;
}

/* +6 dB at DC with prevol 0.5: the flat level is DC; it is never exceeded, either way. */
static int test_order(void)
{
    static dspengine_t e;
    static cap_t cap;
    dspengine_eq_t eq;
    CHECK(start(&e, k_ceil1) == 0);
    eq_flat(&eq);
    eq.sos[5].b0 = 2.0f;
    eq.prevol = 0.5f;
    CHECK(dspengine_set_eq(&e, &eq) == DSPCHAIN_OK);
    cap.n = 0U;
    run(&e, CAP_BLOCKS, DC, &cap);
    /* volume first: DC -> DC/2 over the volume ramp, then the crossfade back up to DC */
    const size_t low = first_at(cap.s[0], cap.n, 0.5f * DC);
    printf("boost: volume down after %zu frames, then crossfade\n", low + 1U);
    CHECK(low + 1U == DSPENGINE_VOL_RAMP_FRAMES);
    /* the crossfade starts at the next block start and takes DSPENGINE_EQ_FADE_FRAMES */
    const size_t back = low + 1U + first_at(&cap.s[0][low + 1U], cap.n - low - 1U, DC);
    CHECK(back < cap.n && back - low >= DSPENGINE_EQ_FADE_FRAMES);
    for (size_t i = 0U; i < cap.n; ++i) {
        CHECK(cap.s[0][i] <= DC + EPS);
        CHECK(cap.s[SUB_SLOT][i] <= DC + EPS);
    }
    CHECK(max_step(cap.s[0], cap.n) <= 0.001f);

    /* back to flat: crossfade first (down to DC/2), then the volume comes back up */
    eq_flat(&eq);
    CHECK(dspengine_set_eq(&e, &eq) == DSPCHAIN_OK);
    cap.n = 0U;
    run(&e, CAP_BLOCKS, DC, &cap);
    const size_t low2 = first_at(cap.s[0], cap.n, 0.5f * DC);
    CHECK(low2 + 1U == DSPENGINE_EQ_FADE_FRAMES);
    for (size_t i = 0U; i < cap.n; ++i) {
        CHECK(cap.s[0][i] <= DC + EPS);
    }
    CHECK(fabsf(cap.s[0][cap.n - 1U] - DC) <= EPS);
    CHECK(max_step(cap.s[0], cap.n) <= 0.001f);

    /* listener volume and pre-volume multiply */
    eq.prevol = 0.5f;
    CHECK(dspengine_set_volume(&e, 0.5f) == DSPCHAIN_OK);
    CHECK(dspengine_set_eq(&e, &eq) == DSPCHAIN_OK);
    run(&e, CAP_BLOCKS, DC, NULL);
    cap.n = 0U;
    run(&e, 1U, DC, &cap);
    CHECK(fabsf(cap.s[0][0] - 0.25f * DC) <= EPS);
    return 0;
}

static int test_sub_level(void)
{
    static dspengine_t e;
    static cap_t cap;
    dspengine_eq_t eq;
    CHECK(start(&e, k_ceil1) == 0);
    eq_flat(&eq);
    eq.sub_lin = 0.0f; /* Off */
    CHECK(dspengine_set_eq(&e, &eq) == DSPCHAIN_OK);
    cap.n = 0U;
    run(&e, CAP_BLOCKS, DC, &cap);
    const size_t start_i = first_at(cap.s[SUB_SLOT], cap.n, DC - 0.5f / (float)DSPENGINE_VOL_RAMP_FRAMES);
    const size_t off = first_at(cap.s[SUB_SLOT], cap.n, 0.0f);
    printf("sub off: ramp %zu frames (S7 needs >= %u)\n", off - start_i + 1U, S7_DOWN_FRAMES);
    CHECK(off < cap.n && off - start_i + 1U == DSPENGINE_VOL_RAMP_FRAMES);
    for (size_t i = 1U; i < cap.n; ++i) {
        CHECK(cap.s[SUB_SLOT][i] <= cap.s[SUB_SLOT][i - 1U]);
        CHECK(cap.s[0][i] == DC && cap.s[1][i] == DC && cap.s[2][i] == DC);
    }
    CHECK(max_step(cap.s[SUB_SLOT], cap.n) <= 0.001f);

    /* back on: ramps up, the mains untouched */
    eq.sub_lin = 1.0f;
    CHECK(dspengine_set_eq(&e, &eq) == DSPCHAIN_OK);
    cap.n = 0U;
    run(&e, CAP_BLOCKS, DC, &cap);
    const size_t up0 = first_at(cap.s[SUB_SLOT], cap.n, 0.5f / (float)DSPENGINE_VOL_RAMP_FRAMES);
    const size_t up = first_at(cap.s[SUB_SLOT], cap.n, DC);
    CHECK(up < cap.n && up - up0 + 1U >= S7_UP_FRAMES);
    for (size_t i = 0U; i < cap.n; ++i) {
        CHECK(cap.s[0][i] == DC);
    }
    return 0;
}

static int test_protection_kept(void)
{
    static dspengine_t e;
    static cap_t cap;
    dspengine_eq_t eq;
    CHECK(start(&e, k_ceil_q) == 0);
    s_hook_calls = 0U;
    eq_flat(&eq);
    eq.sos[0].b0 = 1.9f;
    eq.prevol = 0.526f;
    CHECK(dspengine_set_eq(&e, &eq) == DSPCHAIN_OK);
    cap.n = 0U;
    run(&e, CAP_BLOCKS, 0.9f, &cap);
    CHECK(s_hook_calls == CAP_BLOCKS);
    for (size_t i = 0U; i < cap.n; ++i) {
        CHECK(cap.s[0][i] <= 0.25f && cap.s[SUB_SLOT][i] <= 0.25f);
    }

    /* S6: a chain with an unprotected slot is still blocked whatever the EQ */
    static dspengine_t e2;
    dspchain_cfg_t cfg;
    cfg_outputs(&cfg);
    dspchain_t *ch = NULL;
    size_t used = 0U;
    CHECK(dspchain_build(&cfg, s_arena, sizeof s_arena, &ch, &used) == DSPCHAIN_OK);
    dspengine_init(&e2);
    CHECK(dspengine_set_protect(&e2, hook_count, NULL, 0x07U, k_ceil1, 0U) == DSPCHAIN_OK);
    CHECK(dspengine_set_eq(&e2, &eq) == DSPCHAIN_OK);
    CHECK(dspengine_request_activate(&e2, ch) == DSPCHAIN_E_PROTECT);
    return 0;
}

/* R6: NaN on an EQ channel faults; after clear and restart the EQ state holds no NaN. */
static int test_nan_fault(void)
{
    static dspengine_t e;
    static cap_t cap;
    dspengine_eq_t eq;
    CHECK(start(&e, k_ceil1) == 0);
    eq_flat(&eq);
    eq.sos[0].b0 = 0.5f;
    eq.sos[0].b1 = 0.25f;
    eq.sos[0].a1 = -0.5f;
    CHECK(dspengine_set_eq(&e, &eq) == DSPCHAIN_OK);
    run(&e, CAP_BLOCKS, DC, NULL);
    const uint32_t faults = dspengine_fault_count(&e);
    run(&e, 1U, NAN, NULL);
    CHECK(dspengine_state(&e) == DSPENGINE_FAULT);
    CHECK(dspengine_fault_count(&e) == faults + 1U);
    CHECK(dspengine_clear_fault(&e) == DSPCHAIN_OK);
    const dspchain_t *old = dspengine_take_retired(&e);
    CHECK(old != NULL);
    CHECK(dspengine_request_activate(&e, old) == DSPCHAIN_OK);
    cap.n = 0U;
    run(&e, CAP_BLOCKS, DC, &cap);
    CHECK(dspengine_state(&e) == DSPENGINE_RUN);
    for (size_t i = 0U; i < cap.n; ++i) {
        CHECK(cap.s[0][i] == cap.s[0][i]);
    }
    return 0;
}

int main(void)
{
    if (test_param() || test_flat_and_channels() || test_order() || test_sub_level() ||
        test_protection_kept() || test_nan_fault()) {
        return 1;
    }
    printf("test_dspengine_eq: PASS\n");
    return 0;
}
