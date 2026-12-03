#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdint.h>
#include "dspchain.h"
#include "dsp_s7_ramp.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

static int close_to(float a, float b, double tol)
{
    return fabs((double)a - (double)b) <= tol;
}

static void fill_const(float *buf, size_t n, float v)
{
    for (size_t i = 0U; i < n; ++i) {
        buf[i] = v;
    }
}

static void prefill_sentinel(float out[DSPCHAIN_NUM_SLOTS][DSPCHAIN_BLOCK_FRAMES],
                             float sentinel)
{
    for (uint32_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
        fill_const(out[s], DSPCHAIN_BLOCK_FRAMES, sentinel);
    }
}

static int all_zero(const float *buf, size_t n)
{
    for (size_t i = 0U; i < n; ++i) {
        if (buf[i] != 0.0f) {
            return 0;
        }
    }
    return 1;
}

static int all_value(const float *buf, size_t n, float v)
{
    for (size_t i = 0U; i < n; ++i) {
        if (buf[i] != v) {
            return 0;
        }
    }
    return 1;
}

static int all_equal(const float *a, const float *b, size_t n)
{
    for (size_t i = 0U; i < n; ++i) {
        if (a[i] != b[i]) {
            return 0;
        }
    }
    return 1;
}

static int all_within(const float *buf, size_t n, float lo, float hi)
{
    for (size_t i = 0U; i < n; ++i) {
        if (!(buf[i] >= lo && buf[i] <= hi)) {
            return 0;
        }
    }
    return 1;
}

static void process_block(dspengine_t *e, float inbuf[DSPCHAIN_BLOCK_FRAMES],
                          float outbuf[DSPCHAIN_NUM_SLOTS][DSPCHAIN_BLOCK_FRAMES])
{
    const float *in[DSPCHAIN_MAX_INPUTS] = { inbuf, NULL, NULL, NULL, NULL, NULL };
    float *out[DSPCHAIN_NUM_SLOTS] = {
        outbuf[0], outbuf[1], outbuf[2], outbuf[3], outbuf[4], outbuf[5]
    };
    dspengine_process(e, in, out, DSPCHAIN_BLOCK_FRAMES);
}

static void run_blocks(dspengine_t *e, size_t nblocks, float dc,
                       float *capture, size_t cap)
{
    float inbuf[DSPCHAIN_BLOCK_FRAMES];
    float outbuf[DSPCHAIN_NUM_SLOTS][DSPCHAIN_BLOCK_FRAMES];
    size_t pos = 0U;

    for (size_t b = 0U; b < nblocks; ++b) {
        fill_const(inbuf, DSPCHAIN_BLOCK_FRAMES, dc);
        prefill_sentinel(outbuf, 123.0f);
        process_block(e, inbuf, outbuf);

        if (capture != NULL && pos + DSPCHAIN_BLOCK_FRAMES <= cap) {
            memcpy(capture + pos, outbuf[0],
                   DSPCHAIN_BLOCK_FRAMES * sizeof(float));
        }
        pos += DSPCHAIN_BLOCK_FRAMES;
    }
}

static int build(const dspchain_cfg_t *cfg, uint8_t *arena, size_t n,
                 dspchain_t **out)
{
    size_t bytes = 0U;
    size_t used = 0U;

    dspchain_err_t rc = dspchain_size(cfg, &bytes);
    CHECK(rc == DSPCHAIN_OK);
    CHECK(bytes <= n);

    rc = dspchain_build(cfg, arena, n, out, &used);
    CHECK(rc == DSPCHAIN_OK);
    CHECK(used <= n);

    return 0;
}

static void cfg_two_outputs(dspchain_cfg_t *cfg, double gain_db)
{
    memset(cfg, 0, sizeof(*cfg));

    cfg->n_inputs = 1U;
    cfg->inputs[0] = 0U;
    cfg->n_pre = 0U;
    cfg->n_outputs = 2U;

    cfg->out[0].slot = 0U;
    cfg->out[0].n_in = 1U;
    cfg->out[0].in[0].channel = 0U;
    cfg->out[0].in[0].weight = 1.0;
    cfg->out[0].n_filters = 0U;
    cfg->out[0].gain_db = gain_db;
    cfg->out[0].polarity = 1;
    cfg->out[0].delay_samples = 0U;

    cfg->out[1] = cfg->out[0];
    cfg->out[1].slot = 4U;
}

static void cfg_slot2(dspchain_cfg_t *cfg)
{
    memset(cfg, 0, sizeof(*cfg));

    cfg->n_inputs = 1U;
    cfg->inputs[0] = 0U;
    cfg->n_pre = 0U;
    cfg->n_outputs = 1U;

    cfg->out[0].slot = 2U;
    cfg->out[0].n_in = 1U;
    cfg->out[0].in[0].channel = 0U;
    cfg->out[0].in[0].weight = 1.0;
    cfg->out[0].n_filters = 0U;
    cfg->out[0].gain_db = 0.0;
    cfg->out[0].polarity = 1;
    cfg->out[0].delay_samples = 0U;
}

static void hook_nop(void *ctx, float *const buf[DSPCHAIN_NUM_SLOTS],
                     uint32_t slot_mask, size_t n_frames)
{
    (void)ctx;
    (void)buf;
    (void)slot_mask;
    (void)n_frames;
}

static void hook_half(void *ctx, float *const buf[DSPCHAIN_NUM_SLOTS],
                      uint32_t slot_mask, size_t n_frames)
{
    (void)ctx;

    for (uint32_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
        if ((slot_mask & (1U << s)) != 0U) {
            for (size_t i = 0U; i < n_frames; ++i) {
                buf[s][i] *= 0.5f;
            }
        }
    }
}

/* Writes NaN into slot 0 only once *(int *)ctx is nonzero. */
static void hook_poison(void *ctx, float *const buf[DSPCHAIN_NUM_SLOTS],
                        uint32_t slot_mask, size_t n_frames)
{
    if (ctx != NULL && *(const int *)ctx != 0 &&
        (slot_mask & 1U) != 0U && n_frames > 0U) {
        buf[0][0] = NAN;
    }
}

int main(void)
{
    static _Alignas(8) uint8_t arena_a[65536];
    static _Alignas(8) uint8_t arena_b[65536];

    dspchain_t *A = NULL;
    dspchain_t *B = NULL;
    dspchain_cfg_t cfg;
    dspengine_t e;

    const float ceil1[6] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
    const float ceil_half[6] = {0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f};

    cfg_two_outputs(&cfg, 0.0);
    CHECK(build(&cfg, arena_a, sizeof(arena_a), &A) == 0);

    cfg_two_outputs(&cfg, -6.0206);
    CHECK(build(&cfg, arena_b, sizeof(arena_b), &B) == 0);

    {
        uint32_t f = 0U;
        CHECK(dsp_s7_ramp_frames(0.0f, 1.0f, &f) == DSP_S7_OK);
        CHECK(f == DSPENGINE_RAMP_UP_FRAMES);
        CHECK(dsp_s7_ramp_frames(1.0f, 0.0f, &f) == DSP_S7_OK);
        CHECK(f == DSPENGINE_RAMP_DOWN_FRAMES);
        CHECK(DSPENGINE_RAMP_UP_FRAMES >= DSP_S7_MIN_UP_FRAMES);
        CHECK(DSPENGINE_RAMP_DOWN_FRAMES >= DSP_S7_MIN_DOWN_FRAMES);
    }

    {
        dspengine_init(&e);
        CHECK(dspengine_state(&e) == DSPENGINE_MUTED);
        CHECK(dspengine_fault_count(&e) == 0U);
        CHECK(dspengine_block_count(&e) == 0U);
        CHECK(dspengine_blocked_count(&e) == 0U);
        CHECK(dspengine_take_retired(&e) == NULL);

        float inbuf[DSPCHAIN_BLOCK_FRAMES];
        float outbuf[DSPCHAIN_NUM_SLOTS][DSPCHAIN_BLOCK_FRAMES];
        const float *in_ptr[DSPCHAIN_MAX_INPUTS] = {
            inbuf, NULL, NULL, NULL, NULL, NULL
        };
        float *out_ptr[DSPCHAIN_NUM_SLOTS] = {
            outbuf[0], outbuf[1], outbuf[2], outbuf[3], outbuf[4], outbuf[5]
        };

        fill_const(inbuf, DSPCHAIN_BLOCK_FRAMES, 1.0f);
        prefill_sentinel(outbuf, 123.0f);
        dspengine_process(&e, in_ptr, out_ptr, DSPCHAIN_BLOCK_FRAMES);
        CHECK(dspengine_block_count(&e) == 1U);
        for (uint32_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
            CHECK(all_zero(outbuf[s], DSPCHAIN_BLOCK_FRAMES));
        }

        prefill_sentinel(outbuf, 123.0f);
        dspengine_process(&e, in_ptr, out_ptr, 0U);
        CHECK(dspengine_block_count(&e) == 1U);
        for (uint32_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
            CHECK(all_value(outbuf[s], DSPCHAIN_BLOCK_FRAMES, 123.0f));
        }

        prefill_sentinel(outbuf, 123.0f);
        dspengine_process(&e, in_ptr, out_ptr, DSPCHAIN_BLOCK_FRAMES + 1U);
        CHECK(dspengine_block_count(&e) == 1U);
        for (uint32_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
            CHECK(all_value(outbuf[s], DSPCHAIN_BLOCK_FRAMES, 123.0f));
        }

        prefill_sentinel(outbuf, 123.0f);
        dspengine_process(&e, in_ptr, NULL, DSPCHAIN_BLOCK_FRAMES);
        CHECK(dspengine_block_count(&e) == 1U);
        for (uint32_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
            CHECK(all_value(outbuf[s], DSPCHAIN_BLOCK_FRAMES, 123.0f));
        }

        out_ptr[2] = NULL;
        prefill_sentinel(outbuf, 123.0f);
        dspengine_process(&e, in_ptr, out_ptr, DSPCHAIN_BLOCK_FRAMES);
        out_ptr[2] = outbuf[2];
        CHECK(dspengine_block_count(&e) == 1U);
        for (uint32_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
            CHECK(all_value(outbuf[s], DSPCHAIN_BLOCK_FRAMES, 123.0f));
        }

        const float *in_null[DSPCHAIN_MAX_INPUTS] = {0};
        prefill_sentinel(outbuf, 123.0f);
        dspengine_process(&e, in_null, out_ptr, DSPCHAIN_BLOCK_FRAMES);
        CHECK(dspengine_block_count(&e) == 2U);
        for (uint32_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
            CHECK(all_zero(outbuf[s], DSPCHAIN_BLOCK_FRAMES));
        }
    }

    {
        dspengine_init(&e);
        float ceil_bad[6];
        memcpy(ceil_bad, ceil1, sizeof(ceil_bad));

        CHECK(dspengine_set_protect(&e, NULL, NULL, 0x3FU, ceil1, 0U) ==
              DSPCHAIN_E_PARAM);
        CHECK(dspengine_set_protect(&e, hook_nop, NULL, 0U, ceil1, 0U) ==
              DSPCHAIN_E_PARAM);
        CHECK(dspengine_set_protect(&e, hook_nop, NULL, 0x40U, ceil1, 0U) ==
              DSPCHAIN_E_PARAM);

        ceil_bad[0] = 0.0f;
        CHECK(dspengine_set_protect(&e, hook_nop, NULL, 0x01U, ceil_bad, 0U) ==
              DSPCHAIN_E_PARAM);
        ceil_bad[0] = 1.01f;
        CHECK(dspengine_set_protect(&e, hook_nop, NULL, 0x01U, ceil_bad, 0U) ==
              DSPCHAIN_E_PARAM);
        ceil_bad[0] = -0.5f;
        CHECK(dspengine_set_protect(&e, hook_nop, NULL, 0x01U, ceil_bad, 0U) ==
              DSPCHAIN_E_PARAM);
        ceil_bad[0] = NAN;
        CHECK(dspengine_set_protect(&e, hook_nop, NULL, 0x01U, ceil_bad, 0U) ==
              DSPCHAIN_E_PARAM);

        CHECK(dspengine_set_protect(&e, hook_nop, NULL, 0x01U, ceil1,
                                    DSPENGINE_PRIME_MAX_FRAMES + 1U) == DSPCHAIN_E_PARAM);

        CHECK(dspengine_request_activate(&e, A) == DSPCHAIN_E_PROTECT);

        float ceil_garbage[6];
        memcpy(ceil_garbage, ceil1, sizeof(ceil_garbage));
        ceil_garbage[1] = 5.0f;
        CHECK(dspengine_set_protect(&e, hook_nop, NULL, 0x01U, ceil_garbage, 0U) ==
              DSPCHAIN_OK);
    }

    {
        dspengine_init(&e);
        CHECK(dspengine_request_activate(&e, A) == DSPCHAIN_E_PROTECT);
        CHECK(dspengine_set_protect(&e, hook_nop, NULL, 0x01U, ceil1, 0U) ==
              DSPCHAIN_OK);
        CHECK(dspengine_request_activate(&e, A) == DSPCHAIN_E_PROTECT);
        CHECK(dspengine_set_protect(&e, hook_nop, NULL, 0x11U, ceil1, 0U) ==
              DSPCHAIN_OK);
        CHECK(dspengine_request_activate(&e, A) == DSPCHAIN_OK);
        CHECK(dspengine_request_activate(&e, NULL) == DSPCHAIN_E_PARAM);
        CHECK(dspengine_request_activate(&e, A) == DSPCHAIN_E_BUSY);
        CHECK(dspengine_request_stop(&e) == DSPCHAIN_E_STATE);
    }

    {
        dspengine_init(&e);
        CHECK(dspengine_set_protect(&e, hook_nop, NULL, 0x11U, ceil1, 0U) ==
              DSPCHAIN_OK);
        CHECK(dspengine_request_activate(&e, A) == DSPCHAIN_OK);

        float capture[20U * DSPCHAIN_BLOCK_FRAMES];
        float inbuf[DSPCHAIN_BLOCK_FRAMES];
        float outbuf[DSPCHAIN_NUM_SLOTS][DSPCHAIN_BLOCK_FRAMES];
        size_t pos = 0U;

        for (size_t call = 0U; call < 20U; ++call) {
            fill_const(inbuf, DSPCHAIN_BLOCK_FRAMES, 0.5f);
            prefill_sentinel(outbuf, 123.0f);
            process_block(&e, inbuf, outbuf);

            if (call == 14U) {
                CHECK(dspengine_state(&e) == DSPENGINE_RAMP_UP);
            }
            if (call == 15U) {
                CHECK(dspengine_state(&e) == DSPENGINE_RUN);
            }

            CHECK(all_zero(outbuf[1], DSPCHAIN_BLOCK_FRAMES));
            CHECK(all_zero(outbuf[2], DSPCHAIN_BLOCK_FRAMES));
            CHECK(all_zero(outbuf[3], DSPCHAIN_BLOCK_FRAMES));
            CHECK(all_zero(outbuf[5], DSPCHAIN_BLOCK_FRAMES));
            CHECK(all_equal(outbuf[4], outbuf[0], DSPCHAIN_BLOCK_FRAMES));

            memcpy(capture + pos, outbuf[0],
                   DSPCHAIN_BLOCK_FRAMES * sizeof(float));
            pos += DSPCHAIN_BLOCK_FRAMES;
        }

        CHECK(dspengine_block_count(&e) == 20U);
        CHECK(close_to(capture[0], 0.0005f, 1e-6));
        CHECK(close_to(capture[499], 0.25f, 1e-4));
        for (size_t i = 16U * DSPCHAIN_BLOCK_FRAMES;
             i < 20U * DSPCHAIN_BLOCK_FRAMES; ++i) {
            CHECK(close_to(capture[i], 0.5f, 1e-6));
        }
    }

    {
        dspengine_init(&e);
        CHECK(dspengine_set_protect(&e, hook_half, NULL, 0x11U, ceil1, 0U) ==
              DSPCHAIN_OK);
        CHECK(dspengine_request_activate(&e, A) == DSPCHAIN_OK);

        float capture[20U * DSPCHAIN_BLOCK_FRAMES];
        run_blocks(&e, 20U, 0.5f, capture, sizeof(capture) / sizeof(capture[0]));
        CHECK(close_to(capture[20U * DSPCHAIN_BLOCK_FRAMES - 1U], 0.25f, 1e-6));
    }

    {
        dspengine_init(&e);
        CHECK(dspengine_set_protect(&e, hook_nop, NULL, 0x11U, ceil_half, 0U) ==
              DSPCHAIN_OK);
        CHECK(dspengine_request_activate(&e, A) == DSPCHAIN_OK);

        float inbuf[DSPCHAIN_BLOCK_FRAMES];
        float outbuf[DSPCHAIN_NUM_SLOTS][DSPCHAIN_BLOCK_FRAMES];

        for (size_t b = 0U; b < 40U; ++b) {
            fill_const(inbuf, DSPCHAIN_BLOCK_FRAMES, 2.0f);
            prefill_sentinel(outbuf, 123.0f);
            process_block(&e, inbuf, outbuf);
            CHECK(all_within(outbuf[0], DSPCHAIN_BLOCK_FRAMES, -0.5f, 0.5f));
            CHECK(all_within(outbuf[4], DSPCHAIN_BLOCK_FRAMES, -0.5f, 0.5f));
        }
        CHECK(close_to(outbuf[0][DSPCHAIN_BLOCK_FRAMES - 1U], 0.5f, 1e-6));
        CHECK(dspengine_state(&e) == DSPENGINE_RUN);

        for (size_t b = 0U; b < 10U; ++b) {
            fill_const(inbuf, DSPCHAIN_BLOCK_FRAMES, -2.0f);
            prefill_sentinel(outbuf, 123.0f);
            process_block(&e, inbuf, outbuf);
            CHECK(all_within(outbuf[0], DSPCHAIN_BLOCK_FRAMES, -0.5f, 0.5f));
            CHECK(all_within(outbuf[4], DSPCHAIN_BLOCK_FRAMES, -0.5f, 0.5f));
        }
        CHECK(close_to(outbuf[0][DSPCHAIN_BLOCK_FRAMES - 1U], -0.5f, 1e-6));
    }

    {
        dspengine_init(&e);
        CHECK(dspengine_set_protect(&e, hook_nop, NULL, 0x11U, ceil1, 0U) ==
              DSPCHAIN_OK);
        CHECK(dspengine_request_activate(&e, A) == DSPCHAIN_OK);
        run_blocks(&e, 20U, 0.5f, NULL, 0U);
        CHECK(dspengine_state(&e) == DSPENGINE_RUN);

        float inbuf[DSPCHAIN_BLOCK_FRAMES];
        float outbuf[DSPCHAIN_NUM_SLOTS][DSPCHAIN_BLOCK_FRAMES];

        fill_const(inbuf, DSPCHAIN_BLOCK_FRAMES, 0.5f);
        inbuf[10] = NAN;
        prefill_sentinel(outbuf, 123.0f);
        process_block(&e, inbuf, outbuf);
        CHECK(dspengine_state(&e) == DSPENGINE_FAULT);
        CHECK(dspengine_fault_count(&e) == 1U);
        for (uint32_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
            CHECK(all_zero(outbuf[s], DSPCHAIN_BLOCK_FRAMES));
        }

        for (size_t b = 0U; b < 3U; ++b) {
            fill_const(inbuf, DSPCHAIN_BLOCK_FRAMES, 0.5f);
            prefill_sentinel(outbuf, 123.0f);
            process_block(&e, inbuf, outbuf);
            for (uint32_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
                CHECK(all_zero(outbuf[s], DSPCHAIN_BLOCK_FRAMES));
            }
        }
        CHECK(dspengine_fault_count(&e) == 1U);
        CHECK(dspengine_request_activate(&e, A) == DSPCHAIN_E_BUSY);
        CHECK(dspengine_request_stop(&e) == DSPCHAIN_E_STATE);
        CHECK(dspengine_clear_fault(&e) == DSPCHAIN_OK);
        CHECK(dspengine_state(&e) == DSPENGINE_MUTED);
        CHECK(dspengine_clear_fault(&e) == DSPCHAIN_E_STATE);
        CHECK(dspengine_take_retired(&e) == A);
        CHECK(dspengine_take_retired(&e) == NULL);

        CHECK(dspengine_set_protect(&e, hook_nop, NULL, 0x11U, ceil1, 0U) ==
              DSPCHAIN_OK);
        CHECK(dspengine_request_activate(&e, B) == DSPCHAIN_OK);
        float capture[20U * DSPCHAIN_BLOCK_FRAMES];
        run_blocks(&e, 20U, 0.5f, capture, sizeof(capture) / sizeof(capture[0]));
        CHECK(close_to(capture[20U * DSPCHAIN_BLOCK_FRAMES - 1U], 0.25f, 1e-4));

        dspengine_init(&e);
        CHECK(dspengine_set_protect(&e, hook_nop, NULL, 0x11U, ceil1, 0U) ==
              DSPCHAIN_OK);
        CHECK(dspengine_request_activate(&e, A) == DSPCHAIN_OK);
        run_blocks(&e, 20U, 0.5f, NULL, 0U);
        fill_const(inbuf, DSPCHAIN_BLOCK_FRAMES, 0.5f);
        inbuf[20] = INFINITY;
        prefill_sentinel(outbuf, 123.0f);
        process_block(&e, inbuf, outbuf);
        CHECK(dspengine_state(&e) == DSPENGINE_FAULT);
        CHECK(dspengine_fault_count(&e) == 1U);
        for (uint32_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
            CHECK(all_zero(outbuf[s], DSPCHAIN_BLOCK_FRAMES));
        }
    }

    {
        int poison_on = 0;

        dspengine_init(&e);
        CHECK(dspengine_set_protect(&e, hook_poison, &poison_on, 0x11U, ceil1, 0U) ==
              DSPCHAIN_OK);
        CHECK(dspengine_request_activate(&e, A) == DSPCHAIN_OK);
        run_blocks(&e, 20U, 0.5f, NULL, 0U);
        CHECK(dspengine_state(&e) == DSPENGINE_RUN);
        CHECK(dspengine_fault_count(&e) == 0U);

        poison_on = 1;

        float inbuf[DSPCHAIN_BLOCK_FRAMES];
        float outbuf[DSPCHAIN_NUM_SLOTS][DSPCHAIN_BLOCK_FRAMES];
        fill_const(inbuf, DSPCHAIN_BLOCK_FRAMES, 0.5f);
        prefill_sentinel(outbuf, 123.0f);
        process_block(&e, inbuf, outbuf);
        CHECK(dspengine_state(&e) == DSPENGINE_FAULT);
        CHECK(dspengine_fault_count(&e) == 1U);
        for (uint32_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
            CHECK(all_zero(outbuf[s], DSPCHAIN_BLOCK_FRAMES));
        }
    }

    {
        dspengine_init(&e);
        CHECK(dspengine_set_protect(&e, hook_nop, NULL, 0x3FU, ceil1, 0U) ==
              DSPCHAIN_OK);
        CHECK(dspengine_request_activate(&e, A) == DSPCHAIN_OK);
        run_blocks(&e, 19U, 0.5f, NULL, 0U);
        CHECK(dspengine_state(&e) == DSPENGINE_RUN);

        float capture[41U * DSPCHAIN_BLOCK_FRAMES];
        float inbuf[DSPCHAIN_BLOCK_FRAMES];
        float outbuf[DSPCHAIN_NUM_SLOTS][DSPCHAIN_BLOCK_FRAMES];
        size_t pos = 0U;

        fill_const(inbuf, DSPCHAIN_BLOCK_FRAMES, 0.5f);
        prefill_sentinel(outbuf, 123.0f);
        process_block(&e, inbuf, outbuf);
        memcpy(capture + pos, outbuf[0], DSPCHAIN_BLOCK_FRAMES * sizeof(float));
        pos += DSPCHAIN_BLOCK_FRAMES;
        CHECK(close_to(capture[0], 0.5f, 1e-6));

        CHECK(dspengine_request_activate(&e, B) == DSPCHAIN_OK);

        for (size_t b = 0U; b < 40U; ++b) {
            fill_const(inbuf, DSPCHAIN_BLOCK_FRAMES, 0.5f);
            prefill_sentinel(outbuf, 123.0f);
            process_block(&e, inbuf, outbuf);
            memcpy(capture + pos, outbuf[0],
                   DSPCHAIN_BLOCK_FRAMES * sizeof(float));
            pos += DSPCHAIN_BLOCK_FRAMES;
        }

        double maxdiff = 0.0;
        for (size_t i = 1U; i < pos; ++i) {
            double d = fabs((double)capture[i] - (double)capture[i - 1U]);
            if (d > maxdiff) {
                maxdiff = d;
            }
        }
        CHECK(maxdiff <= 0.0005 + 1e-5);

        int saw_zero = 0;
        for (size_t i = 0U; i < pos; ++i) {
            if (capture[i] == 0.0f) {
                saw_zero = 1;
                break;
            }
        }
        CHECK(saw_zero);
        CHECK(close_to(capture[pos - 1U], 0.25f, 1e-4));
        CHECK(dspengine_state(&e) == DSPENGINE_RUN);
        CHECK(dspengine_take_retired(&e) == A);
        CHECK(dspengine_take_retired(&e) == NULL);
    }

    {
        dspengine_init(&e);
        CHECK(dspengine_set_protect(&e, hook_nop, NULL, 0x3FU, ceil1, 0U) ==
              DSPCHAIN_OK);
        CHECK(dspengine_request_activate(&e, A) == DSPCHAIN_OK);
        run_blocks(&e, 20U, 0.5f, NULL, 0U);
        CHECK(dspengine_state(&e) == DSPENGINE_RUN);

        CHECK(dspengine_request_stop(&e) == DSPCHAIN_OK);
        CHECK(dspengine_request_stop(&e) == DSPCHAIN_E_BUSY);
        CHECK(dspengine_request_activate(&e, A) == DSPCHAIN_E_BUSY);

        float capture[20U * DSPCHAIN_BLOCK_FRAMES];
        float inbuf[DSPCHAIN_BLOCK_FRAMES];
        float outbuf[DSPCHAIN_NUM_SLOTS][DSPCHAIN_BLOCK_FRAMES];
        size_t stop_calls = 0U;
        size_t cap_pos = 0U;

        for (size_t b = 0U; b < 20U; ++b) {
            fill_const(inbuf, DSPCHAIN_BLOCK_FRAMES, 0.5f);
            prefill_sentinel(outbuf, 123.0f);
            process_block(&e, inbuf, outbuf);
            memcpy(capture + cap_pos, outbuf[0],
                   DSPCHAIN_BLOCK_FRAMES * sizeof(float));
            cap_pos += DSPCHAIN_BLOCK_FRAMES;
            ++stop_calls;
            if (dspengine_state(&e) == DSPENGINE_MUTED) {
                break;
            }
        }

        CHECK(stop_calls == 16U);
        CHECK(dspengine_state(&e) == DSPENGINE_MUTED);

        double maxdiff = 0.0;
        for (size_t i = 1U; i < cap_pos; ++i) {
            double d = fabs((double)capture[i] - (double)capture[i - 1U]);
            if (d > maxdiff) {
                maxdiff = d;
            }
        }
        CHECK(maxdiff <= 0.0005 + 1e-5);

        CHECK(dspengine_take_retired(&e) == A);
        CHECK(dspengine_take_retired(&e) == NULL);

        fill_const(inbuf, DSPCHAIN_BLOCK_FRAMES, 0.5f);
        prefill_sentinel(outbuf, 123.0f);
        process_block(&e, inbuf, outbuf);
        for (uint32_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
            CHECK(all_zero(outbuf[s], DSPCHAIN_BLOCK_FRAMES));
        }

        dspengine_init(&e);
        CHECK(dspengine_set_protect(&e, hook_nop, NULL, 0x3FU, ceil1, 0U) ==
              DSPCHAIN_OK);
        CHECK(dspengine_request_activate(&e, A) == DSPCHAIN_OK);
        fill_const(inbuf, DSPCHAIN_BLOCK_FRAMES, 0.5f);
        prefill_sentinel(outbuf, 123.0f);
        process_block(&e, inbuf, outbuf);
        CHECK(dspengine_state(&e) == DSPENGINE_RAMP_UP);
        CHECK(dspengine_request_stop(&e) == DSPCHAIN_OK);

        int muted = 0;
        for (size_t b = 0U; b < 40U; ++b) {
            fill_const(inbuf, DSPCHAIN_BLOCK_FRAMES, 0.5f);
            prefill_sentinel(outbuf, 123.0f);
            process_block(&e, inbuf, outbuf);
            if (dspengine_state(&e) == DSPENGINE_MUTED) {
                muted = 1;
                break;
            }
        }
        CHECK(muted);
    }

    {
        dspengine_init(&e);
        CHECK(dspengine_set_protect(&e, hook_nop, NULL, 0x11U, ceil1, 0U) ==
              DSPCHAIN_OK);
        CHECK(dspengine_request_activate(&e, A) == DSPCHAIN_OK);
        CHECK(dspengine_set_protect(&e, hook_nop, NULL, 0x01U, ceil1, 0U) ==
              DSPCHAIN_OK);

        float inbuf[DSPCHAIN_BLOCK_FRAMES];
        float outbuf[DSPCHAIN_NUM_SLOTS][DSPCHAIN_BLOCK_FRAMES];
        fill_const(inbuf, DSPCHAIN_BLOCK_FRAMES, 0.5f);
        prefill_sentinel(outbuf, 123.0f);
        process_block(&e, inbuf, outbuf);

        CHECK(dspengine_blocked_count(&e) == 1U);
        CHECK(dspengine_state(&e) == DSPENGINE_MUTED);
        for (uint32_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
            CHECK(all_zero(outbuf[s], DSPCHAIN_BLOCK_FRAMES));
        }
        CHECK(dspengine_take_retired(&e) == A);
        CHECK(dspengine_take_retired(&e) == NULL);
    }

    {
        dspchain_cfg_t cfg_c;
        dspchain_t *C = NULL;
        cfg_slot2(&cfg_c);
        CHECK(build(&cfg_c, arena_b, sizeof(arena_b), &C) == 0);

        dspengine_init(&e);
        CHECK(dspengine_set_protect(&e, hook_nop, NULL, 0x3FU, ceil1, 0U) ==
              DSPCHAIN_OK);
        CHECK(dspengine_request_activate(&e, C) == DSPCHAIN_OK);

        float inbuf[DSPCHAIN_BLOCK_FRAMES];
        float outbuf[DSPCHAIN_NUM_SLOTS][DSPCHAIN_BLOCK_FRAMES];

        for (size_t b = 0U; b < 20U; ++b) {
            fill_const(inbuf, DSPCHAIN_BLOCK_FRAMES, 0.5f);
            prefill_sentinel(outbuf, 123.0f);
            process_block(&e, inbuf, outbuf);

            CHECK(all_zero(outbuf[0], DSPCHAIN_BLOCK_FRAMES));
            CHECK(all_zero(outbuf[1], DSPCHAIN_BLOCK_FRAMES));
            CHECK(all_zero(outbuf[3], DSPCHAIN_BLOCK_FRAMES));
            CHECK(all_zero(outbuf[4], DSPCHAIN_BLOCK_FRAMES));
            CHECK(all_zero(outbuf[5], DSPCHAIN_BLOCK_FRAMES));
        }
        CHECK(close_to(outbuf[2][DSPCHAIN_BLOCK_FRAMES - 1U], 0.5f, 1e-6));
    }

    {
        /* PRIME (ADR 0026): latency 100 frames = 2 blocks of 64 with outputs exactly 0,
         * then the ramp from 0.001. A NaN from the hook during PRIME faults. */
        const uint32_t lat = 100U;
        float capture[24U * DSPCHAIN_BLOCK_FRAMES];
        int poison_on = 0;

        dspengine_init(&e);
        CHECK(dspengine_set_protect(&e, hook_nop, NULL, 0x11U, ceil1, lat) ==
              DSPCHAIN_OK);
        CHECK(dspengine_request_activate(&e, A) == DSPCHAIN_OK);
        run_blocks(&e, 24U, 0.5f, capture, sizeof(capture) / sizeof(capture[0]));
        CHECK(all_zero(capture, 2U * DSPCHAIN_BLOCK_FRAMES));
        CHECK(close_to(capture[2U * DSPCHAIN_BLOCK_FRAMES], 0.0005f, 1e-6));
        CHECK(close_to(capture[2U * DSPCHAIN_BLOCK_FRAMES + 999U], 0.5f, 1e-4));
        CHECK(dspengine_state(&e) == DSPENGINE_RUN);

        dspengine_init(&e);
        CHECK(dspengine_set_protect(&e, hook_poison, &poison_on, 0x11U, ceil1, lat) ==
              DSPCHAIN_OK);
        CHECK(dspengine_request_activate(&e, A) == DSPCHAIN_OK);
        run_blocks(&e, 1U, 0.5f, capture, DSPCHAIN_BLOCK_FRAMES);
        CHECK(dspengine_state(&e) == DSPENGINE_RAMP_UP);
        poison_on = 1;
        run_blocks(&e, 1U, 0.5f, capture, DSPCHAIN_BLOCK_FRAMES);
        CHECK(dspengine_state(&e) == DSPENGINE_FAULT);
        CHECK(dspengine_fault_count(&e) == 1U);
        CHECK(all_zero(capture, DSPCHAIN_BLOCK_FRAMES));
    }

    {
        float fin[8] = {0.5f, 1.0f, -1.0f, -0.5f, 0.0f, 2.0f, -2.0f, NAN};
        int32_t iout[8] = {0};
        dspengine_float_to_i32(fin, iout, 8U);
        CHECK(iout[0] == 1073741824);
        CHECK(iout[1] == INT32_MAX);
        CHECK(iout[2] == INT32_MIN);
        CHECK(iout[3] == -1073741824);
        CHECK(iout[4] == 0);
        CHECK(iout[5] == INT32_MAX);
        CHECK(iout[6] == INT32_MIN);
        CHECK(iout[7] == 0);

        float edge[2] = {0.99999994f, -0.99999994f};
        int32_t eout[2] = {0};
        dspengine_float_to_i32(edge, eout, 2U);
        CHECK(eout[0] == 2147483520);
        CHECK(eout[1] == -2147483520);

        dspengine_float_to_i32(NULL, iout, 8U);
        dspengine_float_to_i32(fin, NULL, 8U);
        dspengine_float_to_i32(NULL, NULL, 0U);
    }

    {
        const float *in_null[DSPCHAIN_MAX_INPUTS] = {0};
        float outbuf[DSPCHAIN_NUM_SLOTS][DSPCHAIN_BLOCK_FRAMES];
        float *out_ptr[DSPCHAIN_NUM_SLOTS] = {
            outbuf[0], outbuf[1], outbuf[2], outbuf[3], outbuf[4], outbuf[5]
        };

        prefill_sentinel(outbuf, 123.0f);
        dspengine_init(NULL);
        dspengine_process(NULL, in_null, out_ptr, DSPCHAIN_BLOCK_FRAMES);
        CHECK(dspengine_take_retired(NULL) == NULL);
        CHECK(dspengine_state(NULL) == DSPENGINE_MUTED);
        CHECK(dspengine_request_activate(NULL, A) == DSPCHAIN_E_PARAM);
        CHECK(dspengine_request_stop(NULL) == DSPCHAIN_E_PARAM);
        CHECK(dspengine_clear_fault(NULL) == DSPCHAIN_E_PARAM);
        CHECK(dspengine_set_protect(NULL, hook_nop, NULL, 0x3FU, ceil1, 0U) ==
              DSPCHAIN_E_PARAM);
    }

    printf("PASS: test_dspengine\n");
    return 0;
}
