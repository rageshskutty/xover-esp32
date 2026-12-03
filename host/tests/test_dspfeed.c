#include "dspfeed.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

#define LEFT_IN   4194304
#define RIGHT_IN  (-2097152)
#define LEFT_OUT  1073741824
#define RIGHT_OUT (-536870912)

static _Alignas(8) uint8_t g_arena[65536];
static dspfeed_t g_feed;
static dspengine_t g_eng;
static dspfeed_frame_t g_frames[DSPFEED_FRAMES + 1U];

static void hook_nop(void *ctx, float *const buf[DSPCHAIN_NUM_SLOTS],
                     uint32_t slot_mask, size_t n_frames)
{
    (void)ctx;
    (void)buf;
    (void)slot_mask;
    (void)n_frames;
}

static void fill_frames(int32_t l, int32_t r)
{
    for (size_t i = 0U; i < DSPFEED_FRAMES + 1U; ++i) {
        g_frames[i].left = l;
        g_frames[i].right = r;
    }
}

static int lanes_zero(void)
{
    for (size_t i = 0U; i < DSPFEED_LANE0_WORDS; ++i) {
        if (g_feed.lane0[i] != 0) {
            return 0;
        }
    }
    for (size_t i = 0U; i < DSPFEED_LANE1_WORDS; ++i) {
        if (g_feed.lane1[i] != 0) {
            return 0;
        }
    }
    return 1;
}

static int build_chain(dspchain_t **out)
{
    dspchain_cfg_t cfg;
    size_t bytes = 0U;
    size_t used = 0U;

    memset(&cfg, 0, sizeof(cfg));
    cfg.n_inputs = 2U;
    cfg.inputs[0] = 0U;
    cfg.inputs[1] = 1U;
    cfg.n_outputs = 2U;
    cfg.out[0].slot = 0U;
    cfg.out[0].n_in = 1U;
    cfg.out[0].in[0].channel = 0U;
    cfg.out[0].in[0].weight = 1.0;
    cfg.out[0].gain_db = 0.0;
    cfg.out[0].polarity = 1;
    cfg.out[1] = cfg.out[0];
    cfg.out[1].slot = 4U;
    cfg.out[1].in[0].channel = 1U;

    CHECK(dspchain_size(&cfg, &bytes) == DSPCHAIN_OK);
    CHECK(bytes <= sizeof(g_arena));
    CHECK(dspchain_build(&cfg, g_arena, sizeof(g_arena), out, &used) == DSPCHAIN_OK);
    return 0;
}

int main(void)
{
    const float ceil1[DSPCHAIN_NUM_SLOTS] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
    dspchain_t *chain = NULL;

    /* 1. Fresh engine is MUTED: all lane words zero. */
    dspfeed_init(&g_feed);
    dspengine_init(&g_eng);
    fill_frames(LEFT_IN, RIGHT_IN);
    CHECK(dspfeed_process_block(&g_feed, &g_eng, g_frames, DSPFEED_FRAMES) == DSPCHAIN_OK);
    CHECK(lanes_zero());
    CHECK(dspfeed_underruns(&g_feed) == 0U);

    /* 2. Chain routes L to slot 0 and R to slot 4. */
    CHECK(build_chain(&chain) == 0);
    CHECK(dspengine_set_protect(&g_eng, hook_nop, NULL, 0x11U, ceil1, 0U) == DSPCHAIN_OK);
    CHECK(dspengine_request_activate(&g_eng, chain) == DSPCHAIN_OK);
    for (int b = 0; b < 20; ++b) {
        CHECK(dspfeed_process_block(&g_feed, &g_eng, g_frames, DSPFEED_FRAMES) == DSPCHAIN_OK);
    }
    CHECK(dspengine_state(&g_eng) == DSPENGINE_RUN);
    for (size_t f = 0U; f < DSPFEED_FRAMES; ++f) {
        CHECK(g_feed.lane0[f * 4U + 0U] == LEFT_OUT);
        CHECK(g_feed.lane0[f * 4U + 1U] == 0);
        CHECK(g_feed.lane0[f * 4U + 2U] == 0);
        CHECK(g_feed.lane0[f * 4U + 3U] == 0);
        CHECK(g_feed.lane1[f * 2U + 0U] == RIGHT_OUT);
        CHECK(g_feed.lane1[f * 2U + 1U] == 0);
    }

    /* 3. Short read in RUN: missing frames are zero, one underrun. */
    CHECK(dspfeed_process_block(&g_feed, &g_eng, g_frames, 10U) == DSPCHAIN_OK);
    for (size_t f = 0U; f < DSPFEED_FRAMES; ++f) {
        CHECK(g_feed.lane0[f * 4U + 0U] == (f < 10U ? LEFT_OUT : 0));
    }
    CHECK(dspfeed_underruns(&g_feed) == 1U);
    CHECK(dspfeed_process_block(&g_feed, &g_eng, g_frames, DSPFEED_FRAMES) == DSPCHAIN_OK);
    CHECK(dspfeed_underruns(&g_feed) == 1U);

    /* 4. Bad parameters. */
    CHECK(dspfeed_process_block(&g_feed, &g_eng, g_frames, DSPFEED_FRAMES + 1U) == DSPCHAIN_E_PARAM);
    CHECK(lanes_zero());
    CHECK(dspfeed_process_block(&g_feed, &g_eng, g_frames, DSPFEED_FRAMES) == DSPCHAIN_OK);
    CHECK(dspfeed_process_block(NULL, &g_eng, g_frames, DSPFEED_FRAMES) == DSPCHAIN_E_PARAM);
    CHECK(dspfeed_process_block(&g_feed, NULL, g_frames, DSPFEED_FRAMES) == DSPCHAIN_E_PARAM);

    /* 5. Full-scale conversion in RUN (ceiling 1.0, gain 0 dB). */
    fill_frames(8388607, -8388608);
    CHECK(dspfeed_process_block(&g_feed, &g_eng, g_frames, DSPFEED_FRAMES) == DSPCHAIN_OK);
    CHECK(g_feed.lane0[0] == 2147483392);
    CHECK(g_feed.lane1[0] == INT32_MIN);

    printf("PASS: test_dspfeed\n");
    return 0;
}
