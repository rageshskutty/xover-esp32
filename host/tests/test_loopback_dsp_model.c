/* V1-31 LOOPBACK-DSP: host model of the DSP chain with the loopback fixture (D4, D5). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audiosrc_tone.h"
#include "dspfeed.h"
#include "dspprot_static.h"
#include "loopback_dsp_meter.h"
#include "xocfg_build.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

#define N_FREQ 3U
#define TONE_DBFS (-30.0)
#define SETTLE_BLOCKS 375U
#define MEASURE_BLOCKS 750U
#define LEVEL_FLOOR_DB (-90.0)
#define TOL_DB 0.1
#define LANE0_SLOTS 4U

static const uint32_t k_freq[N_FREQ] = {100U, 1000U, 5000U};

static xocfg_arenas_t g_arenas;
static xocfg_candidate_t g_cand;
static xocfg_candidate_t g_net;
static dspengine_t g_engine;
static dspfeed_t g_feed;
static audiosrc_frame_t g_tone[DSPFEED_FRAMES];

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

int main(void)
{
    size_t len = 0U;
    char *json = read_fixture(&len);
    CHECK(json != NULL);
    CHECK(xocfg_validate(json, len, NULL, XOCFG_MODE_ADMIN, &g_cand) == XO_OK);
    CHECK(xocfg_validate(json, len, &g_cand.block, XOCFG_MODE_NETWORK, &g_net) == XO_OK);
    free(json);
    CHECK(g_cand.chain.n_outputs == 6U);

    xocfg_arenas_init(&g_arenas);
    dspengine_init(&g_engine);
    dspfeed_init(&g_feed);
    uint8_t idx = 99U;
    CHECK(xocfg_build(&g_arenas, &g_cand, &idx) == XO_OK);
    CHECK(xocfg_build_protect(&g_arenas, &g_cand) == XO_OK);
    CHECK(xocfg_install_protect(&g_arenas, &g_engine) == XO_OK);
    CHECK(dspengine_request_activate(&g_engine, g_arenas.chain[idx]) == DSPCHAIN_OK);

    double want[DSPCHAIN_NUM_SLOTS][N_FREQ];
    for (uint32_t o = 0U; o < g_cand.chain.n_outputs; o++) {
        const uint8_t slot = g_cand.chain.out[o].slot;
        for (uint32_t k = 0U; k < N_FREQ; k++) {
            const double f = (double)k_freq[k];
            double b = 0.0;
            CHECK(dspprot_static_bound_db(&g_cand.chain, o, &f, 1U, &b) == DSPPROT_STATIC_OK);
            want[slot][k] = TONE_DBFS + b;
        }
    }

    uint32_t frame = 0U;
    for (uint32_t k = 0U; k < N_FREQ; k++) {
        lbdsp_meter_t m0;
        lbdsp_meter_t m1;
        lbdsp_meter_reset(&m0);
        lbdsp_meter_reset(&m1);
        for (uint32_t blk = 0U; blk < SETTLE_BLOCKS + MEASURE_BLOCKS; blk++) {
            CHECK(audiosrc_tone_fill(g_tone, DSPFEED_FRAMES, k_freq[k], (float)TONE_DBFS, frame) == 0);
            frame += DSPFEED_FRAMES;
            CHECK(dspfeed_process_block(&g_feed, &g_engine, (const dspfeed_frame_t *)g_tone, DSPFEED_FRAMES) ==
                  DSPCHAIN_OK);
            if (blk >= SETTLE_BLOCKS) {
                lbdsp_meter_add(&m0, 0U, g_feed.lane0, DSPFEED_FRAMES);
                lbdsp_meter_add(&m1, 1U, g_feed.lane1, DSPFEED_FRAMES);
            }
        }
        for (uint32_t s = 0U; s < DSPCHAIN_NUM_SLOTS; s++) {
            const double got = (s < LANE0_SLOTS) ? lbdsp_meter_level_db(&m0, s) : lbdsp_meter_level_db(&m1, s);
            printf("  slot=%u f=%u want=%.2f got=%.2f\n", (unsigned)s, (unsigned)k_freq[k], want[s][k], got);
            if (want[s][k] >= LEVEL_FLOOR_DB) {
                CHECK(fabs(got - want[s][k]) <= TOL_DB);
            }
        }
    }
    CHECK(dspengine_fault_count(&g_engine) == 0U);
    CHECK(dspfeed_underruns(&g_feed) == 0U);
    printf("PASS: test_loopback_dsp_model\n");
    return 0;
}
