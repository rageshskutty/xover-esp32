/* V2-07v listener volume in the engine (ADR 0028 decision 5, amendment 2026-12-04).
 * Analytic checks: unity by default, linear ramp of DSPENGINE_VOL_RAMP_FRAMES both ways (S7:
 * >= 5 ms down, >= 20 ms up at 48 kHz), attenuation only, protection clamp and the protected
 * slot mask still enforced after a volume change (S5, S6). */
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
#define CAP_BLOCKS     40U

static _Alignas(8) uint8_t s_arena[65536];
static const float k_ceil1[DSPCHAIN_NUM_SLOTS] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
static const float k_ceil_half[DSPCHAIN_NUM_SLOTS] = {0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f};

static void hook_nop(void *ctx, float *const buf[DSPCHAIN_NUM_SLOTS], uint32_t slot_mask, size_t n)
{
    (void)ctx;
    (void)buf;
    (void)slot_mask;
    (void)n;
}

static void cfg_two_outputs(dspchain_cfg_t *cfg)
{
    memset(cfg, 0, sizeof *cfg);
    cfg->n_inputs = 1U;
    cfg->inputs[0] = 0U;
    cfg->n_outputs = 2U;
    cfg->out[0].slot = 0U;
    cfg->out[0].n_in = 1U;
    cfg->out[0].in[0].channel = 0U;
    cfg->out[0].in[0].weight = 1.0;
    cfg->out[0].polarity = 1;
    cfg->out[1] = cfg->out[0];
    cfg->out[1].slot = 4U;
}

/* Runs nblocks of constant input dc and appends slot 0 (and checks slot 4 equals it). */
static int run(dspengine_t *e, size_t nblocks, float dc, float *cap, size_t *pos)
{
    float inbuf[DSPCHAIN_BLOCK_FRAMES];
    float outbuf[DSPCHAIN_NUM_SLOTS][DSPCHAIN_BLOCK_FRAMES];
    for (size_t b = 0U; b < nblocks; ++b) {
        for (size_t i = 0U; i < DSPCHAIN_BLOCK_FRAMES; ++i) {
            inbuf[i] = dc;
        }
        const float *in[DSPCHAIN_MAX_INPUTS] = { inbuf, NULL, NULL, NULL, NULL, NULL };
        float *out[DSPCHAIN_NUM_SLOTS] = { outbuf[0], outbuf[1], outbuf[2], outbuf[3], outbuf[4], outbuf[5] };
        dspengine_process(e, in, out, DSPCHAIN_BLOCK_FRAMES);
        CHECK(memcmp(outbuf[0], outbuf[4], sizeof outbuf[0]) == 0);
        if (cap != NULL) {
            memcpy(cap + *pos, outbuf[0], sizeof outbuf[0]);
            *pos += DSPCHAIN_BLOCK_FRAMES;
        }
    }
    return 0;
}

static int start(dspengine_t *e, const float ceil[DSPCHAIN_NUM_SLOTS])
{
    dspchain_cfg_t cfg;
    cfg_two_outputs(&cfg);
    dspchain_t *ch = NULL;
    size_t used = 0U;
    CHECK(dspchain_build(&cfg, s_arena, sizeof s_arena, &ch, &used) == DSPCHAIN_OK);
    dspengine_init(e);
    CHECK(dspengine_set_protect(e, hook_nop, NULL, 0x11U, ceil, 0U) == DSPCHAIN_OK);
    CHECK(dspengine_request_activate(e, ch) == DSPCHAIN_OK);
    CHECK(run(e, RUN_BLOCKS, 0.5f, NULL, NULL) == 0);
    CHECK(dspengine_state(e) == DSPENGINE_RUN);
    return 0;
}

/* Frames until the output first reaches `to` (the capture starts in the block where the new
 * volume was set, and the gain changes from its first sample). */
static size_t ramp_len(const float *c, size_t n, float to)
{
    for (size_t i = 0U; i < n; ++i) {
        if (fabsf(c[i] - to) <= 1e-6f) {
            return i + 1U;
        }
    }
    return 0U;
}

static int test_param_and_default(void)
{
    static dspengine_t e;
    dspengine_init(&e);
    CHECK(dspengine_set_volume(NULL, 0.5f) == DSPCHAIN_E_PARAM);
    CHECK(dspengine_set_volume(&e, -0.01f) == DSPCHAIN_E_PARAM);
    CHECK(dspengine_set_volume(&e, 1.001f) == DSPCHAIN_E_PARAM);
    CHECK(dspengine_set_volume(&e, NAN) == DSPCHAIN_E_PARAM);
    CHECK(dspengine_set_volume(&e, INFINITY) == DSPCHAIN_E_PARAM);
    CHECK(dspengine_set_volume(&e, 0.0f) == DSPCHAIN_OK);
    CHECK(dspengine_set_volume(&e, 1.0f) == DSPCHAIN_OK);
    /* default unity: a running chain passes the input unchanged */
    static float cap[CAP_BLOCKS * DSPCHAIN_BLOCK_FRAMES];
    size_t pos = 0U;
    CHECK(start(&e, k_ceil1) == 0);
    CHECK(run(&e, 2U, 0.5f, cap, &pos) == 0);
    for (size_t i = 0U; i < pos; ++i) {
        CHECK(cap[i] == 0.5f);
    }
    return 0;
}

static int test_ramps(void)
{
    static dspengine_t e;
    static float cap[CAP_BLOCKS * DSPCHAIN_BLOCK_FRAMES];
    CHECK(start(&e, k_ceil1) == 0);

    /* down: 1.0 -> 0.1, linear, monotonic, no step, length >= 5 ms */
    size_t pos = 0U;
    CHECK(dspengine_set_volume(&e, 0.1f) == DSPCHAIN_OK);
    CHECK(run(&e, CAP_BLOCKS, 0.5f, cap, &pos) == 0);
    for (size_t i = 1U; i < pos; ++i) {
        CHECK(cap[i] <= cap[i - 1U]);
        CHECK(cap[i - 1U] - cap[i] <= 0.5f * 0.9f / (float)S7_DOWN_FRAMES);
    }
    const size_t down = ramp_len(cap, pos, 0.05f);
    printf("volume ramp down %zu frames (S7 needs >= %u)\n", down, S7_DOWN_FRAMES);
    CHECK(down >= S7_DOWN_FRAMES && down == DSPENGINE_VOL_RAMP_FRAMES);
    CHECK(fabsf(cap[pos - 1U] - 0.05f) <= 1e-6f);

    /* up: 0.1 -> 0.8, length >= 20 ms */
    pos = 0U;
    CHECK(dspengine_set_volume(&e, 0.8f) == DSPCHAIN_OK);
    CHECK(run(&e, CAP_BLOCKS, 0.5f, cap, &pos) == 0);
    for (size_t i = 1U; i < pos; ++i) {
        CHECK(cap[i] >= cap[i - 1U]);
    }
    const size_t up = ramp_len(cap, pos, 0.4f);
    printf("volume ramp up %zu frames (S7 needs >= %u)\n", up, S7_UP_FRAMES);
    CHECK(up >= S7_UP_FRAMES && up == DSPENGINE_VOL_RAMP_FRAMES);

    /* a new target mid-ramp continues from where the ramp is, without a jump */
    pos = 0U;
    CHECK(dspengine_set_volume(&e, 0.0f) == DSPCHAIN_OK);
    CHECK(run(&e, 4U, 0.5f, cap, &pos) == 0);
    const float mid = cap[pos - 1U];
    CHECK(dspengine_set_volume(&e, 1.0f) == DSPCHAIN_OK);
    CHECK(run(&e, 1U, 0.5f, cap, &pos) == 0);
    CHECK(fabsf(cap[pos - DSPCHAIN_BLOCK_FRAMES] - mid) <= 0.5f / (float)S7_DOWN_FRAMES);
    return 0;
}

/* S5/S6: volume runs before the protection clamp and cannot raise the level past it; a chain
 * whose slots are not protected is still blocked. */
static int test_protection_kept(void)
{
    static dspengine_t e;
    static float cap[CAP_BLOCKS * DSPCHAIN_BLOCK_FRAMES];
    CHECK(start(&e, k_ceil_half) == 0);
    size_t pos = 0U;
    CHECK(dspengine_set_volume(&e, 1.0f) == DSPCHAIN_OK);
    CHECK(run(&e, CAP_BLOCKS, 0.9f, cap, &pos) == 0);
    for (size_t i = 0U; i < pos; ++i) {
        CHECK(cap[i] <= 0.5f);
    }
    /* turning down moves the signal below the ceiling: the clamp no longer acts */
    pos = 0U;
    CHECK(dspengine_set_volume(&e, 0.25f) == DSPCHAIN_OK);
    CHECK(run(&e, CAP_BLOCKS, 0.9f, cap, &pos) == 0);
    CHECK(fabsf(cap[pos - 1U] - 0.225f) <= 1e-6f);

    /* unprotected slot mask still blocked whatever the volume */
    static dspengine_t e2;
    dspchain_cfg_t cfg;
    cfg_two_outputs(&cfg);
    dspchain_t *ch = NULL;
    size_t used = 0U;
    CHECK(dspchain_build(&cfg, s_arena, sizeof s_arena, &ch, &used) == DSPCHAIN_OK);
    dspengine_init(&e2);
    CHECK(dspengine_set_protect(&e2, hook_nop, NULL, 0x01U, k_ceil1, 0U) == DSPCHAIN_OK);
    CHECK(dspengine_set_volume(&e2, 1.0f) == DSPCHAIN_OK);
    CHECK(dspengine_request_activate(&e2, ch) == DSPCHAIN_E_PROTECT);
    return 0;
}

int main(void)
{
    if (test_param_and_default() || test_ramps() || test_protection_kept()) {
        return 1;
    }
    printf("test_dspengine_volume: PASS\n");
    return 0;
}
