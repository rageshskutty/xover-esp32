/* V1-13 CFG-BUILD (ADR 0025): chain arenas, dedicated protection instance, release and swap. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "xocfg_build.h"

/* Blocks until RUN after an activation (PRIME of the protection lookahead, ADR 0026, then the
 * ramp-up) and after a swap request (ramp-down, PRIME, ramp-up), with one block of margin. */
#define BLK(frames) (((frames) + DSPCHAIN_BLOCK_FRAMES - 1U) / DSPCHAIN_BLOCK_FRAMES)
#define ACTIVATE_BLOCKS (BLK(XOVER_LIMITER_LOOKAHEAD_SAMPLES) + BLK(DSPENGINE_RAMP_UP_FRAMES) + 1U)
#define SWAP_BLOCKS (BLK(DSPENGINE_RAMP_DOWN_FRAMES) + ACTIVATE_BLOCKS)

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

static xocfg_arenas_t g_arenas;
static xocfg_candidate_t g_cand;
static xocfg_candidate_t g_cand2;
static dspengine_t g_engine;

static char *read_file(const char *name, size_t *len)
{
    char path[512];
    (void)snprintf(path, sizeof(path), "%s/%s", CONFIGS_DIR, name);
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

static void fill_worst_case(xocfg_candidate_t *c)
{
    (void)memset(c, 0, sizeof(*c));
    c->chain.n_inputs = DSPCHAIN_MAX_INPUTS;
    for (uint8_t i = 0U; i < DSPCHAIN_MAX_INPUTS; ++i) {
        c->chain.inputs[i] = i;
    }
    c->chain.n_outputs = DSPCHAIN_MAX_OUTPUTS;
    for (uint8_t o = 0U; o < DSPCHAIN_MAX_OUTPUTS; ++o) {
        dspchain_out_cfg_t *out = &c->chain.out[o];
        out->slot = o;
        out->n_in = DSPCHAIN_MAX_INPUTS;
        for (uint8_t i = 0U; i < DSPCHAIN_MAX_INPUTS; ++i) {
            out->in[i].channel = i;
            out->in[i].weight = 0.5;
        }
        out->n_filters = DSPCHAIN_MAX_FILTERS;
        for (uint8_t k = 0U; k < DSPCHAIN_MAX_FILTERS; ++k) {
            out->filters[k].type = DSPCHAIN_F_PEQ;
            out->filters[k].f_hz = 100.0 * (double)(k + 1U);
            out->filters[k].q = 1.0;
            out->filters[k].gain_db = 1.0;
        }
        out->gain_db = -6.0;
        out->polarity = 1;
        out->delay_samples = 960U;
    }
    c->prot.n_outputs = DSPCHAIN_MAX_OUTPUTS;
    for (uint8_t o = 0U; o < DSPCHAIN_MAX_OUTPUTS; ++o) {
        dspprot_out_cfg_t *p = &c->prot.out[o];
        p->slot = o;
        p->n_weighting = DSPPROT_MAX_WEIGHTING;
        for (uint8_t k = 0U; k < DSPPROT_MAX_WEIGHTING; ++k) {
            p->weighting[k].type = DSPCHAIN_F_PEQ;
            p->weighting[k].f_hz = 200.0 * (double)(k + 1U);
            p->weighting[k].q = 1.0;
            p->weighting[k].gain_db = 0.0;
        }
        p->peak_threshold_dbfs = -6.0;
        p->hold_ms = 10.0;
        p->n_thermal = DSPPROT_MAX_THERMAL;
        p->thermal[0].rms_threshold_dbfs = -12.0;
        p->thermal[0].rms_tau_ms = 200.0;
        p->thermal[1].rms_threshold_dbfs = -15.0;
        p->thermal[1].rms_tau_ms = 2000.0;
        p->release_ms = 200.0;
        p->ceiling_dbfs = -3.0;
    }
    c->slot_mask = 0x3FU;
}

static int test_worst_case_size(void)
{
    fill_worst_case(&g_cand);
    size_t cb = 0U;
    CHECK(dspchain_size(&g_cand.chain, &cb) == DSPCHAIN_OK);
    const size_t pb = dspprot_size_max();
    const size_t chain_rounded = (cb + 7U) & ~(size_t)7U;
    printf("  worst case: chain %zu (arena %u), prot %zu (instance %u)\n", chain_rounded,
           (unsigned)XOCFG_ARENA_BYTES, pb, (unsigned)XOCFG_PROT_BYTES);
    CHECK(chain_rounded <= XOCFG_ARENA_BYTES);
    CHECK(pb <= XOCFG_PROT_BYTES);
    CHECK(XOCFG_ARENA_BYTES % 8U == 0U && XOCFG_PROT_BYTES % 8U == 0U);
    CHECK(2U * XOCFG_ARENA_BYTES + XOCFG_PROT_BYTES <= 98304U);

    xocfg_arenas_init(&g_arenas);
    uint8_t idx = 99U;
    CHECK(xocfg_build(&g_arenas, &g_cand, &idx) == XO_OK);
    CHECK(idx == 0U);
    CHECK(xocfg_build_protect(&g_arenas, &g_cand) == XO_OK);
    CHECK(g_arenas.prot != NULL);
    return 0;
}

static int test_busy_release(void)
{
    fill_worst_case(&g_cand);
    xocfg_arenas_init(&g_arenas);
    uint8_t a = 99U;
    uint8_t b = 99U;
    uint8_t c = 99U;
    CHECK(xocfg_build(&g_arenas, &g_cand, &a) == XO_OK);
    CHECK(xocfg_build(&g_arenas, &g_cand, &b) == XO_OK);
    CHECK(a == 0U && b == 1U);
    CHECK(xocfg_build(&g_arenas, &g_cand, &c) == XO_E_BUSY);
    CHECK(xocfg_release(&g_arenas, NULL) == XO_E_PARAM);
    CHECK(xocfg_release(&g_arenas, (const dspchain_t *)&g_cand) == XO_E_PARAM);
    CHECK(g_arenas.busy[0] && g_arenas.busy[1]);
    CHECK(xocfg_release(&g_arenas, g_arenas.chain[0]) == XO_OK);
    CHECK(!g_arenas.busy[0] && g_arenas.busy[1]);
    CHECK(xocfg_build(&g_arenas, &g_cand, &c) == XO_OK);
    CHECK(c == 0U);
    CHECK(xocfg_discard(&g_arenas, 1U) == XO_OK);
    CHECK(!g_arenas.busy[1]);
    CHECK(xocfg_discard(&g_arenas, 1U) == XO_E_PARAM);
    CHECK(xocfg_discard(&g_arenas, 2U) == XO_E_PARAM);
    CHECK(xocfg_build(NULL, &g_cand, &c) == XO_E_PARAM);
    CHECK(xocfg_build(&g_arenas, NULL, &c) == XO_E_PARAM);
    CHECK(xocfg_build(&g_arenas, &g_cand, NULL) == XO_E_PARAM);
    return 0;
}

/* No filter in the documented ranges fails dsp_check_stable (probed over all types at
 * f 20/21000/21599, q 0.1/20, gain -24/12), so the E_UNSTABLE row is skipped; the
 * failure path is covered with E_RANGE from the chain and from the protection. */
static int test_build_failure_frees_arena(void)
{
    xocfg_arenas_init(&g_arenas);
    uint8_t idx = 99U;

    fill_worst_case(&g_cand);
    g_cand.chain.out[0].gain_db = 100.0;
    CHECK(xocfg_build(&g_arenas, &g_cand, &idx) == XO_E_RANGE);
    CHECK(!g_arenas.busy[0] && !g_arenas.busy[1]);

    fill_worst_case(&g_cand);
    g_cand.prot.out[0].ceiling_dbfs = 5.0;
    CHECK(xocfg_build_protect(&g_arenas, &g_cand) == XO_E_RANGE);
    CHECK(g_arenas.prot == NULL);
    CHECK(xocfg_install_protect(&g_arenas, &g_engine) == XO_E_PARAM);
    CHECK(xocfg_build_protect(NULL, &g_cand) == XO_E_PARAM);
    CHECK(xocfg_build_protect(&g_arenas, NULL) == XO_E_PARAM);

    fill_worst_case(&g_cand);
    g_cand.chain.n_outputs = 0U;
    CHECK(xocfg_build(&g_arenas, &g_cand, &idx) == XO_E_PARAM);
    CHECK(!g_arenas.busy[0] && !g_arenas.busy[1]);

    fill_worst_case(&g_cand);
    CHECK(xocfg_build(&g_arenas, &g_cand, &idx) == XO_OK);
    CHECK(idx == 0U);
    return 0;
}

static void run_blocks(dspengine_t *e, size_t nblocks, float dc)
{
    float inbuf[DSPCHAIN_BLOCK_FRAMES];
    float outbuf[DSPCHAIN_NUM_SLOTS][DSPCHAIN_BLOCK_FRAMES];
    const float *in[DSPCHAIN_MAX_INPUTS] = { inbuf, inbuf, inbuf, inbuf, inbuf, inbuf };
    float *out[DSPCHAIN_NUM_SLOTS] = { outbuf[0], outbuf[1], outbuf[2],
                                       outbuf[3], outbuf[4], outbuf[5] };
    for (size_t b = 0U; b < nblocks; ++b) {
        for (size_t i = 0U; i < DSPCHAIN_BLOCK_FRAMES; ++i) {
            inbuf[i] = dc;
        }
        dspengine_process(e, in, out, DSPCHAIN_BLOCK_FRAMES);
    }
}

static int test_engine_swap(void)
{
    size_t len = 0U;
    char *raw = read_file("example_2way_sub.json", &len);
    CHECK(raw != NULL);
    CHECK(xocfg_validate(raw, len, NULL, XOCFG_MODE_ADMIN, &g_cand) == XO_OK);
    CHECK(xocfg_validate(raw, len, NULL, XOCFG_MODE_ADMIN, &g_cand2) == XO_OK);
    free(raw);

    xocfg_arenas_init(&g_arenas);
    dspengine_init(&g_engine);
    uint8_t i0 = 99U;
    uint8_t i1 = 99U;
    CHECK(xocfg_build(&g_arenas, &g_cand, &i0) == XO_OK);
    CHECK(i0 == 0U);
    CHECK(xocfg_build_protect(&g_arenas, &g_cand) == XO_OK);
    CHECK(xocfg_install_protect(&g_arenas, &g_engine) == XO_OK);
    CHECK(xocfg_install_protect(&g_arenas, NULL) == XO_E_PARAM);
    CHECK(dspengine_request_activate(&g_engine, g_arenas.chain[i0]) == DSPCHAIN_OK);
    run_blocks(&g_engine, ACTIVATE_BLOCKS, 0.1f);
    printf("  state %d faults %u blocked %u\n", (int)dspengine_state(&g_engine),
           (unsigned)dspengine_fault_count(&g_engine), (unsigned)dspengine_blocked_count(&g_engine));
    CHECK(dspengine_state(&g_engine) == DSPENGINE_RUN);

    CHECK(xocfg_build(&g_arenas, &g_cand2, &i1) == XO_OK);
    CHECK(i1 == 1U);
    CHECK(dspengine_request_activate(&g_engine, g_arenas.chain[i1]) == DSPCHAIN_OK);
    run_blocks(&g_engine, SWAP_BLOCKS, 0.1f);
    CHECK(dspengine_state(&g_engine) == DSPENGINE_RUN);
    const dspchain_t *r = dspengine_take_retired(&g_engine);
    CHECK(r != NULL);
    CHECK(r == g_arenas.chain[0]);
    CHECK(xocfg_release(&g_arenas, r) == XO_OK);
    CHECK(!g_arenas.busy[0] && g_arenas.busy[1]);
    return 0;
}

static uint64_t g_prot_copy[XOCFG_PROT_BYTES / 8U];

/* ADR 0025: build protection, chain A, swap to chain B, release A, rebuild into A's slot:
 * the protection pointer, its memory (filter and limiter state) and the hook stay unchanged. */
static int test_protect_survives_swap_and_rebuild(void)
{
    size_t len = 0U;
    char *raw = read_file("example_2way_sub.json", &len);
    CHECK(raw != NULL);
    CHECK(xocfg_validate(raw, len, NULL, XOCFG_MODE_ADMIN, &g_cand) == XO_OK);
    free(raw);

    xocfg_arenas_init(&g_arenas);
    dspengine_init(&g_engine);
    uint8_t ia = 99U;
    uint8_t ib = 99U;
    uint8_t ic = 99U;
    CHECK(xocfg_build_protect(&g_arenas, &g_cand) == XO_OK);
    CHECK(xocfg_install_protect(&g_arenas, &g_engine) == XO_OK);
    const dspprot_t *prot = g_arenas.prot;
    CHECK(xocfg_build(&g_arenas, &g_cand, &ia) == XO_OK);
    CHECK(dspengine_request_activate(&g_engine, g_arenas.chain[ia]) == DSPCHAIN_OK);
    run_blocks(&g_engine, ACTIVATE_BLOCKS, 0.1f);
    CHECK(xocfg_build(&g_arenas, &g_cand, &ib) == XO_OK);
    CHECK(ia == 0U && ib == 1U);
    CHECK(dspengine_request_activate(&g_engine, g_arenas.chain[ib]) == DSPCHAIN_OK);
    run_blocks(&g_engine, SWAP_BLOCKS, 0.1f);
    CHECK(dspengine_state(&g_engine) == DSPENGINE_RUN);
    const dspchain_t *r = dspengine_take_retired(&g_engine);
    CHECK(r == g_arenas.chain[ia]);
    CHECK(xocfg_release(&g_arenas, r) == XO_OK);

    (void)memcpy(g_prot_copy, g_arenas.prot_mem, sizeof g_prot_copy);
    CHECK(xocfg_build(&g_arenas, &g_cand, &ic) == XO_OK);
    CHECK(ic == ia);
    CHECK(g_arenas.prot == prot);
    CHECK(memcmp(g_prot_copy, g_arenas.prot_mem, sizeof g_prot_copy) == 0);
    CHECK((const void *)g_arenas.prot >= (const void *)g_arenas.prot_mem);
    CHECK((const void *)g_arenas.prot < (const void *)(g_arenas.prot_mem + XOCFG_PROT_BYTES / 8U));
    CHECK(dspengine_state(&g_engine) == DSPENGINE_RUN);
    return 0;
}

int main(void)
{
    if (test_worst_case_size() != 0 || test_busy_release() != 0 || test_build_failure_frees_arena() != 0 ||
        test_engine_swap() != 0 || test_protect_survives_swap_and_rebuild() != 0) {
        return 1;
    }
    printf("PASS: test_xocfg_build\n");
    return 0;
}
