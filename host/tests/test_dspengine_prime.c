/*
 * V1-32 ENGINE-PRIME (ADR 0026, S7): the engine primes the protection lookahead before every
 * RAMP_UP, so the first non-zero output sample is new-chain audio at the start of the ramp.
 * Board evidence of the defect: 1 %->99 % in 9 ms with a step to ~0.55 of the signal (ADR 0026).
 *
 * Uses the real protection instance and chain of configs/examples/loopback_dsp.json through
 * xocfg (validate, build, build_protect, install_protect) and dspfeed, i.e. the board path.
 * Input: 1 kHz tone at -30 dBFS from audiosrc_tone_fill. Slot 0 is the flat chain.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audiosrc_tone.h"
#include "dspfeed.h"
#include "dspprot.h"
#include "xocfg_build.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

#define TONE_HZ 1000U
#define TONE_DBFS (-30.0f)
#define PRIME ((size_t)XOVER_LIMITER_LOOKAHEAD_SAMPLES)
#define RAMP_UP ((size_t)DSPENGINE_RAMP_UP_FRAMES)
#define RAMP_DOWN ((size_t)DSPENGINE_RAMP_DOWN_FRAMES)
#define MIN_RISE_FRAMES 960U       /* S7: >= 20 ms up at 48 kHz */
#define CAP_BLOCKS 60U
#define CAP_FRAMES (CAP_BLOCKS * DSPFEED_FRAMES)
#define STEADY_FRAMES 480U         /* 10 periods of the tone: every phase is seen */
#define B_GAIN_DB (-6.0206)        /* chain B = chain A at half amplitude */
#define REL_EPS 1e-4               /* float ramp accumulation, relative to the amplitude */

static xocfg_arenas_t g_arenas;
static xocfg_candidate_t g_cand;
static xocfg_candidate_t g_cand_b;
static dspengine_t g_engine;
static dspfeed_t g_feed;
static audiosrc_frame_t g_tone[DSPFEED_FRAMES];
static float g_cap[DSPCHAIN_NUM_SLOTS][CAP_FRAMES];
static uint32_t g_frame;

static char *read_fixture(size_t *len)
{
    char path[512];
    (void)snprintf(path, sizeof(path), "%s/examples/loopback_dsp.json", CONFIGS_DIR);
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        return NULL;
    }
    char *buf = NULL;
    if (fseek(f, 0L, SEEK_END) == 0) {
        const long n = ftell(f);
        if (n > 0L && fseek(f, 0L, SEEK_SET) == 0) {
            buf = malloc((size_t)n + 1U);
            if (buf != NULL) {
                *len = fread(buf, 1U, (size_t)n, f);
                buf[*len] = '\0';
            }
        }
    }
    (void)fclose(f);
    return buf;
}

/* Fresh engine, arenas and feed; builds chain A (and B if idx_b != NULL) and installs the
 * protection of the fixture. */
static int setup(uint8_t *idx_a, uint8_t *idx_b)
{
    xocfg_arenas_init(&g_arenas);
    dspengine_init(&g_engine);
    dspfeed_init(&g_feed);
    g_frame = 0U;
    CHECK(xocfg_build(&g_arenas, &g_cand, idx_a) == XO_OK);
    if (idx_b != NULL) {
        CHECK(xocfg_build(&g_arenas, &g_cand_b, idx_b) == XO_OK);
    }
    CHECK(xocfg_build_protect(&g_arenas, &g_cand) == XO_OK);
    CHECK(xocfg_install_protect(&g_arenas, &g_engine) == XO_OK);
    return 0;
}

/* Runs nblocks tone blocks through dspfeed; captures all slots from frame 0 of the capture. */
static int run(size_t nblocks, int capture)
{
    for (size_t b = 0U; b < nblocks; ++b) {
        CHECK(audiosrc_tone_fill(g_tone, DSPFEED_FRAMES, TONE_HZ, TONE_DBFS, g_frame) == 0);
        g_frame += DSPFEED_FRAMES;
        CHECK(dspfeed_process_block(&g_feed, &g_engine, (const dspfeed_frame_t *)g_tone,
                                    DSPFEED_FRAMES) == DSPCHAIN_OK);
        if (capture != 0 && b < CAP_BLOCKS) {
            for (uint32_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
                memcpy(&g_cap[s][b * DSPFEED_FRAMES], g_feed.out[s],
                       DSPFEED_FRAMES * sizeof(float));
            }
        }
    }
    return 0;
}

static double peak(const float *x, size_t from, size_t to)
{
    double m = 0.0;
    for (size_t i = from; i < to; ++i) {
        const double v = fabs((double)x[i]);
        if (v > m) {
            m = v;
        }
    }
    return m;
}

static int all_zero(size_t from, size_t to)
{
    for (uint32_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
        for (size_t i = from; i < to; ++i) {
            if (g_cap[s][i] != 0.0f) {
                return 0;
            }
        }
    }
    return 1;
}

/* First index in [from, CAP_FRAMES) with |x| >= level, CAP_FRAMES if none. */
static size_t first_at_least(const float *x, size_t from, double level)
{
    for (size_t i = from; i < CAP_FRAMES; ++i) {
        if (fabs((double)x[i]) >= level) {
            return i;
        }
    }
    return CAP_FRAMES;
}

/* From frame `start` on, the envelope rises at most amp/RAMP_UP per frame from zero:
 * |x[start + k]| <= amp * (k + 1 + slack) / RAMP_UP. Also reports the 1 %->99 % rise. */
static int check_ramp_up(const float *x, size_t start, size_t slack, double amp, size_t *rise)
{
    const double eps = amp * REL_EPS;
    for (size_t i = start; i < CAP_FRAMES; ++i) {
        double g = (double)(i - start + 1U + slack) / (double)RAMP_UP;
        if (g > 1.0) {
            g = 1.0;
        }
        if (fabs((double)x[i]) > amp * g + eps) {
            fprintf(stderr, "  ramp-up bound broken at +%u: |y|=%.6g bound=%.6g\n",
                    (unsigned)(i - start), fabs((double)x[i]), amp * g);
            return 1;
        }
    }
    const size_t t1 = first_at_least(x, start, 0.01 * amp);
    const size_t t99 = first_at_least(x, start, 0.99 * amp);
    CHECK(t1 < CAP_FRAMES && t99 < CAP_FRAMES && t99 > t1);
    *rise = t99 - t1;
    return 0;
}

/* 1: activation from MUTED. */
static int test_activate(void)
{
    uint8_t a = 0U;
    CHECK(setup(&a, NULL) == 0);
    CHECK(dspengine_request_activate(&g_engine, g_arenas.chain[a]) == DSPCHAIN_OK);
    CHECK(run(CAP_BLOCKS, 1) == 0);
    CHECK(dspengine_state(&g_engine) == DSPENGINE_RUN);

    CHECK(all_zero(0U, PRIME));
    const double amp = peak(g_cap[0], CAP_FRAMES - STEADY_FRAMES, CAP_FRAMES);
    CHECK(amp > 0.0);
    size_t rise = 0U;
    CHECK(check_ramp_up(g_cap[0], PRIME, 0U, amp, &rise) == 0);
    printf("  activate: zero frames >= %u, steady peak %.6f, 1%%->99%% rise %u frames\n",
           (unsigned)PRIME, amp, (unsigned)rise);
    CHECK(rise >= MIN_RISE_FRAMES);
    CHECK(dspengine_fault_count(&g_engine) == 0U);
    return 0;
}

/* 2: swap A -> B (B is A at half amplitude). */
static int test_swap(void)
{
    uint8_t a = 0U;
    uint8_t b = 0U;
    CHECK(setup(&a, &b) == 0);
    CHECK(dspengine_request_activate(&g_engine, g_arenas.chain[a]) == DSPCHAIN_OK);
    CHECK(run(40U, 1) == 0);
    CHECK(dspengine_state(&g_engine) == DSPENGINE_RUN);
    const double amp_a = peak(g_cap[0], 40U * DSPFEED_FRAMES - STEADY_FRAMES, 40U * DSPFEED_FRAMES);

    CHECK(dspengine_request_activate(&g_engine, g_arenas.chain[b]) == DSPCHAIN_OK);
    CHECK(run(CAP_BLOCKS, 1) == 0);
    CHECK(dspengine_state(&g_engine) == DSPENGINE_RUN);
    CHECK(dspengine_take_retired(&g_engine) == g_arenas.chain[a]);
    const double amp_b = peak(g_cap[0], CAP_FRAMES - STEADY_FRAMES, CAP_FRAMES);
    CHECK(fabs(amp_b / amp_a - 0.5) <= 0.01);

    /* Ramp-down: gain 1 - (k + 1) / RAMP_DOWN on frame k. */
    for (size_t k = 0U; k < RAMP_DOWN; ++k) {
        const double g = 1.0 - (double)(k + 1U) / (double)RAMP_DOWN;
        CHECK(fabs((double)g_cap[0][k]) <= amp_a * g + amp_a * REL_EPS);
    }
    /* Then silence on every slot for at least the lookahead: no old-chain tail. */
    size_t n1 = RAMP_DOWN;
    while (n1 < CAP_FRAMES && g_cap[0][n1] == 0.0f) {
        ++n1;
    }
    CHECK(n1 < CAP_FRAMES);
    CHECK(all_zero(RAMP_DOWN - 1U, n1));
    printf("  swap: silent frames after ramp-down %u (need >= %u)\n",
           (unsigned)(n1 - RAMP_DOWN), (unsigned)PRIME);
    CHECK(n1 - RAMP_DOWN >= PRIME);
    /* n1 is the first non-zero sample, so the ramp began at n1 or one frame earlier (a
     * zero crossing of the tone): one frame of slack. Old-chain audio (2x amp_b) breaks it. */
    size_t rise = 0U;
    CHECK(check_ramp_up(g_cap[0], n1, 1U, amp_b, &rise) == 0);
    printf("  swap: steady A %.6f B %.6f, 1%%->99%% rise %u frames\n", amp_a, amp_b,
           (unsigned)rise);
    CHECK(rise >= MIN_RISE_FRAMES);
    CHECK(dspengine_fault_count(&g_engine) == 0U);
    return 0;
}

/* 3: stop during PRIME ends MUTED with every output zero. */
static int test_stop_in_prime(void)
{
    uint8_t a = 0U;
    CHECK(setup(&a, NULL) == 0);
    CHECK(dspengine_request_activate(&g_engine, g_arenas.chain[a]) == DSPCHAIN_OK);
    CHECK(run(2U, 1) == 0);
    CHECK(dspengine_state(&g_engine) == DSPENGINE_RAMP_UP); /* PRIME reports RAMP_UP */
    CHECK(dspengine_request_stop(&g_engine) == DSPCHAIN_OK);
    CHECK(run(1U, 0) == 0);
    CHECK(dspengine_state(&g_engine) == DSPENGINE_MUTED);
    CHECK(dspengine_take_retired(&g_engine) == g_arenas.chain[a]);
    CHECK(run(CAP_BLOCKS, 1) == 0);
    CHECK(all_zero(0U, CAP_FRAMES));
    CHECK(dspengine_fault_count(&g_engine) == 0U);
    return 0;
}

/* 3b: stop during the PRIME of a swap while the old chain still sits in `retired`: the engine
 * stays silent until core 0 took it, then mutes; no retired pointer is lost. */
static int test_stop_in_swap_prime(void)
{
    uint8_t a = 0U;
    uint8_t b = 0U;
    CHECK(setup(&a, &b) == 0);
    CHECK(dspengine_request_activate(&g_engine, g_arenas.chain[a]) == DSPCHAIN_OK);
    CHECK(run(40U, 0) == 0);
    CHECK(dspengine_request_activate(&g_engine, g_arenas.chain[b]) == DSPCHAIN_OK);
    const size_t down_blocks = (RAMP_DOWN + DSPFEED_FRAMES - 1U) / DSPFEED_FRAMES;
    CHECK(run(down_blocks + 1U, 0) == 0); /* ramp-down done, one block into B's prime */
    CHECK(dspengine_state(&g_engine) == DSPENGINE_RAMP_UP);
    CHECK(dspengine_request_stop(&g_engine) == DSPCHAIN_OK);
    CHECK(run(3U, 1) == 0);
    CHECK(dspengine_state(&g_engine) == DSPENGINE_RAMP_UP);
    CHECK(all_zero(0U, 3U * DSPFEED_FRAMES));
    CHECK(dspengine_take_retired(&g_engine) == g_arenas.chain[a]);
    CHECK(run(1U, 1) == 0);
    CHECK(all_zero(0U, DSPFEED_FRAMES));
    CHECK(dspengine_state(&g_engine) == DSPENGINE_MUTED);
    CHECK(dspengine_take_retired(&g_engine) == g_arenas.chain[b]);
    return 0;
}

/* 4: a NaN that enters during PRIME takes the fault path; no output sample is non-zero.
 * It leaves the protection lookahead PRIME frames later, so the engine faults then. */
static int test_nan_in_prime(void)
{
    uint8_t a = 0U;
    CHECK(setup(&a, NULL) == 0);
    CHECK(dspengine_request_activate(&g_engine, g_arenas.chain[a]) == DSPCHAIN_OK);

    /* Silent input except one NaN in the third PRIME block. */
    float inb[DSPCHAIN_MAX_INPUTS][DSPCHAIN_BLOCK_FRAMES];
    float outb[DSPCHAIN_NUM_SLOTS][DSPCHAIN_BLOCK_FRAMES];
    const float *in[DSPCHAIN_MAX_INPUTS] = { inb[0], inb[1], inb[2], inb[3], inb[4], inb[5] };
    float *out[DSPCHAIN_NUM_SLOTS] = { outb[0], outb[1], outb[2], outb[3], outb[4], outb[5] };
    const size_t nan_block = 2U;
    const size_t max_blocks = nan_block + PRIME / DSPCHAIN_BLOCK_FRAMES + 2U;
    for (size_t b = 0U; b < max_blocks && dspengine_state(&g_engine) != DSPENGINE_FAULT; ++b) {
        memset(inb, 0, sizeof(inb));
        if (b == nan_block) {
            CHECK(dspengine_state(&g_engine) == DSPENGINE_RAMP_UP);
            inb[0][5] = NAN;
        }
        dspengine_process(&g_engine, in, out, DSPCHAIN_BLOCK_FRAMES);
        for (uint32_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
            for (size_t i = 0U; i < DSPCHAIN_BLOCK_FRAMES; ++i) {
                CHECK(outb[s][i] == 0.0f);
            }
        }
    }
    CHECK(dspengine_state(&g_engine) == DSPENGINE_FAULT);
    CHECK(dspengine_fault_count(&g_engine) == 1U);
    return 0;
}

int main(void)
{
    size_t len = 0U;
    char *json = read_fixture(&len);
    CHECK(json != NULL);
    CHECK(xocfg_validate(json, len, NULL, XOCFG_MODE_ADMIN, &g_cand) == XO_OK);
    free(json);
    g_cand_b = g_cand;
    for (uint32_t o = 0U; o < g_cand_b.chain.n_outputs; ++o) {
        g_cand_b.chain.out[o].gain_db += B_GAIN_DB;
    }

    int fails = 0;
    fails += test_activate();
    fails += test_swap();
    fails += test_stop_in_prime();
    fails += test_stop_in_swap_prime();
    fails += test_nan_in_prime();
    if (fails != 0) {
        fprintf(stderr, "FAIL: test_dspengine_prime (%d)\n", fails);
        return 1;
    }
    printf("PASS: test_dspengine_prime\n");
    return 0;
}
