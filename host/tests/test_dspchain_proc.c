#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdint.h>
#include "dspchain.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)
#define QB 0.7071067811865476

static _Alignas(8) uint8_t arena[65536];
static _Alignas(8) uint8_t arena2[65536];

static int build(const dspchain_cfg_t *cfg, uint8_t *ar, size_t n, dspchain_t **ch)
{
    size_t need = 0U;
    size_t used = 0U;
    dspchain_err_t e = dspchain_size(cfg, &need);
    if (e != DSPCHAIN_OK) {
        return 1;
    }
    if (need > n) {
        return 2;
    }
    e = dspchain_build(cfg, ar, n, ch, &used);
    if (e != DSPCHAIN_OK) {
        return 3;
    }
    if (used != need) {
        return 4;
    }
    return 0;
}

static void set_filter(dspchain_filter_t *f, dspchain_ftype_t type,
                       double hz, double q, double gain)
{
    f->type = type;
    f->f_hz = hz;
    f->q = q;
    f->gain_db = gain;
}

static void out_one(dspchain_out_cfg_t *o, uint8_t slot, uint8_t ch, double weight)
{
    memset(o, 0, sizeof(*o));
    o->slot = slot;
    o->n_in = (uint8_t)1U;
    o->in[0].channel = ch;
    o->in[0].weight = weight;
    o->gain_db = 0.0;
    o->polarity = (int8_t)1;
    o->delay_samples = (uint16_t)0U;
}

static void fill_noise(float *buf, size_t n, uint32_t *state)
{
    for (size_t i = 0U; i < n; ++i) {
        *state = *state * 1664525U + 1013904223U;
        float v = ((float)(*state >> 8U) / 8388608.0f) - 1.0f;
        v *= 0.9f;
        buf[i] = v;
    }
}

static void fill_noise_nz(float *buf, size_t n, uint32_t *state)
{
    fill_noise(buf, n, state);
    for (size_t i = 0U; i < n; ++i) {
        if (buf[i] > -0.01f && buf[i] < 0.01f) {
            buf[i] += 0.01f;
        }
    }
}

static void fill_const(float *buf, size_t n, float v)
{
    for (size_t i = 0U; i < n; ++i) {
        buf[i] = v;
    }
}

static int buffer_close(const float *a, const float *b, size_t n, float tol)
{
    for (size_t i = 0U; i < n; ++i) {
        if (fabsf(a[i] - b[i]) > tol) {
            return 0;
        }
    }
    return 1;
}

static int buffer_finite(const float *b, size_t n)
{
    for (size_t i = 0U; i < n; ++i) {
        if (dsp_is_nan_or_inf(b[i])) {
            return 0;
        }
    }
    return 1;
}

static void fill_all_outputs(float out[DSPCHAIN_NUM_SLOTS][256], size_t n, float v)
{
    for (uint32_t s = 0U; s < (uint32_t)DSPCHAIN_NUM_SLOTS; ++s) {
        fill_const(out[s], n, v);
    }
}

static int outputs_are_sentinel(float out[DSPCHAIN_NUM_SLOTS][256], size_t n, float v)
{
    for (uint32_t s = 0U; s < (uint32_t)DSPCHAIN_NUM_SLOTS; ++s) {
        for (size_t i = 0U; i < n; ++i) {
            if (out[s][i] != v) {
                return 0;
            }
        }
    }
    return 1;
}

int main(void)
{
    CHECK(dsp_db_to_linear(0.0f) == 1.0f);

    float in_l[256];
    float in_r[256];
    float out[DSPCHAIN_NUM_SLOTS][256];
    float outx[DSPCHAIN_NUM_SLOTS][256];
    float outy[DSPCHAIN_NUM_SLOTS][256];
    const float *in_ptr[DSPCHAIN_MAX_INPUTS] = {0};
    float *out_ptr[DSPCHAIN_NUM_SLOTS] = {0};
    dspchain_cfg_t cfg;
    dspchain_t *chain = NULL;
    uint32_t seed = 1U;

    /* 2. Identity, slot 0. */
    memset(&cfg, 0, sizeof(cfg));
    cfg.n_inputs = (uint8_t)2U;
    cfg.inputs[0] = (uint8_t)0U;
    cfg.inputs[1] = (uint8_t)1U;
    cfg.n_outputs = (uint8_t)1U;
    out_one(&cfg.out[0], (uint8_t)0U, (uint8_t)0U, 1.0);
    CHECK(build(&cfg, arena, sizeof(arena), &chain) == 0);
    fill_noise_nz(in_l, 64U, &seed);
    fill_noise_nz(in_r, 64U, &seed);
    fill_all_outputs(out, 64U, 123.0f);
    memset(in_ptr, 0, sizeof(in_ptr));
    memset(out_ptr, 0, sizeof(out_ptr));
    in_ptr[0] = in_l;
    in_ptr[1] = in_r;
    out_ptr[0] = out[0];
    CHECK(dspchain_process(chain, in_ptr, out_ptr, 64U) == DSPCHAIN_OK);
    CHECK(memcmp(out[0], in_l, 64U * sizeof(float)) == 0);

    /* 2. Identity, slot 5, unconfigured slots untouched. */
    memset(&cfg, 0, sizeof(cfg));
    cfg.n_inputs = (uint8_t)2U;
    cfg.inputs[0] = (uint8_t)0U;
    cfg.inputs[1] = (uint8_t)1U;
    cfg.n_outputs = (uint8_t)1U;
    out_one(&cfg.out[0], (uint8_t)5U, (uint8_t)0U, 1.0);
    CHECK(build(&cfg, arena, sizeof(arena), &chain) == 0);
    fill_noise_nz(in_l, 64U, &seed);
    fill_noise_nz(in_r, 64U, &seed);
    fill_all_outputs(out, 64U, 123.0f);
    memset(in_ptr, 0, sizeof(in_ptr));
    memset(out_ptr, 0, sizeof(out_ptr));
    in_ptr[0] = in_l;
    in_ptr[1] = in_r;
    out_ptr[5] = out[5];
    CHECK(dspchain_process(chain, in_ptr, out_ptr, 64U) == DSPCHAIN_OK);
    CHECK(memcmp(out[5], in_l, 64U * sizeof(float)) == 0);
    for (uint32_t s = 0U; s < (uint32_t)DSPCHAIN_NUM_SLOTS; ++s) {
        if (s != 5U) {
            for (size_t i = 0U; i < 64U; ++i) {
                CHECK(out[s][i] == 123.0f);
            }
        }
    }

    /* 3. Mix weights. */
    memset(&cfg, 0, sizeof(cfg));
    cfg.n_inputs = (uint8_t)2U;
    cfg.inputs[0] = (uint8_t)0U;
    cfg.inputs[1] = (uint8_t)1U;
    cfg.n_outputs = (uint8_t)1U;
    memset(&cfg.out[0], 0, sizeof(cfg.out[0]));
    cfg.out[0].slot = (uint8_t)2U;
    cfg.out[0].n_in = (uint8_t)2U;
    cfg.out[0].in[0].channel = (uint8_t)0U;
    cfg.out[0].in[0].weight = 0.5;
    cfg.out[0].in[1].channel = (uint8_t)1U;
    cfg.out[0].in[1].weight = -0.25;
    cfg.out[0].gain_db = 0.0;
    cfg.out[0].polarity = (int8_t)1;
    cfg.out[0].delay_samples = (uint16_t)0U;
    CHECK(build(&cfg, arena, sizeof(arena), &chain) == 0);
    fill_noise(in_l, 64U, &seed);
    fill_noise(in_r, 64U, &seed);
    fill_all_outputs(out, 64U, 123.0f);
    memset(in_ptr, 0, sizeof(in_ptr));
    memset(out_ptr, 0, sizeof(out_ptr));
    in_ptr[0] = in_l;
    in_ptr[1] = in_r;
    out_ptr[2] = out[2];
    CHECK(dspchain_process(chain, in_ptr, out_ptr, 64U) == DSPCHAIN_OK);
    for (size_t i = 0U; i < 64U; ++i) {
        const float expected = 0.5f * in_l[i] - 0.25f * in_r[i];
        CHECK(fabsf(out[2][i] - expected) <= 1e-7f);
    }

    /* 4. Trim gain. */
    memset(&cfg, 0, sizeof(cfg));
    cfg.n_inputs = (uint8_t)1U;
    cfg.inputs[0] = (uint8_t)0U;
    cfg.n_outputs = (uint8_t)1U;
    out_one(&cfg.out[0], (uint8_t)0U, (uint8_t)0U, 1.0);
    cfg.out[0].gain_db = -6.0206;
    CHECK(build(&cfg, arena, sizeof(arena), &chain) == 0);
    fill_const(in_l, 64U, 1.0f);
    fill_all_outputs(out, 64U, 123.0f);
    memset(in_ptr, 0, sizeof(in_ptr));
    memset(out_ptr, 0, sizeof(out_ptr));
    in_ptr[0] = in_l;
    out_ptr[0] = out[0];
    CHECK(dspchain_process(chain, in_ptr, out_ptr, 64U) == DSPCHAIN_OK);
    for (size_t i = 0U; i < 64U; ++i) {
        CHECK(fabsf(out[0][i] - 0.5f) <= 1e-4f);
    }

    /* 5. Polarity. */
    memset(&cfg, 0, sizeof(cfg));
    cfg.n_inputs = (uint8_t)1U;
    cfg.inputs[0] = (uint8_t)0U;
    cfg.n_outputs = (uint8_t)1U;
    out_one(&cfg.out[0], (uint8_t)0U, (uint8_t)0U, 1.0);
    cfg.out[0].polarity = (int8_t)-1;
    CHECK(build(&cfg, arena, sizeof(arena), &chain) == 0);
    fill_noise(in_l, 64U, &seed);
    fill_all_outputs(out, 64U, 123.0f);
    memset(in_ptr, 0, sizeof(in_ptr));
    memset(out_ptr, 0, sizeof(out_ptr));
    in_ptr[0] = in_l;
    out_ptr[0] = out[0];
    CHECK(dspchain_process(chain, in_ptr, out_ptr, 64U) == DSPCHAIN_OK);
    for (size_t i = 0U; i < 64U; ++i) {
        CHECK(out[0][i] == -in_l[i]);
    }

    /* 6. Delay. */
    memset(&cfg, 0, sizeof(cfg));
    cfg.n_inputs = (uint8_t)1U;
    cfg.inputs[0] = (uint8_t)0U;
    cfg.n_outputs = (uint8_t)1U;
    out_one(&cfg.out[0], (uint8_t)0U, (uint8_t)0U, 1.0);
    cfg.out[0].delay_samples = (uint16_t)10U;
    CHECK(build(&cfg, arena, sizeof(arena), &chain) == 0);
    fill_const(in_l, 64U, 0.0f);
    in_l[60] = 1.0f;
    fill_all_outputs(out, 64U, 123.0f);
    memset(in_ptr, 0, sizeof(in_ptr));
    memset(out_ptr, 0, sizeof(out_ptr));
    in_ptr[0] = in_l;
    out_ptr[0] = out[0];
    CHECK(dspchain_process(chain, in_ptr, out_ptr, 64U) == DSPCHAIN_OK);
    for (size_t i = 0U; i < 64U; ++i) {
        CHECK(out[0][i] == 0.0f);
    }
    fill_const(in_l, 64U, 0.0f);
    CHECK(dspchain_process(chain, in_ptr, out_ptr, 64U) == DSPCHAIN_OK);
    for (size_t i = 0U; i < 64U; ++i) {
        if (i == 6U) {
            CHECK(out[0][i] == 1.0f);
        } else {
            CHECK(out[0][i] == 0.0f);
        }
    }

    /* 7. Shared pre-chain. */
    {
        memset(&cfg, 0, sizeof(cfg));
        cfg.n_inputs = (uint8_t)1U;
        cfg.inputs[0] = (uint8_t)0U;
        cfg.n_pre = (uint8_t)1U;
        cfg.pre[0].channel = (uint8_t)0U;
        cfg.pre[0].n = (uint8_t)1U;
        set_filter(&cfg.pre[0].f[0], DSPCHAIN_F_LP1, 1000.0, QB, 0.0);
        cfg.n_outputs = (uint8_t)2U;
        out_one(&cfg.out[0], (uint8_t)1U, (uint8_t)0U, 1.0);
        out_one(&cfg.out[1], (uint8_t)3U, (uint8_t)0U, 1.0);
        CHECK(build(&cfg, arena, sizeof(arena), &chain) == 0);

        dsp_sos_t ref_sos;
        CHECK(dspchain_design_filter(&cfg.pre[0].f[0], &ref_sos) == DSPCHAIN_OK);
        dsp_state_t ref_st = {0.0f, 0.0f};
        float ref_buf[DSPCHAIN_BLOCK_FRAMES];

        memset(in_ptr, 0, sizeof(in_ptr));
        memset(out_ptr, 0, sizeof(out_ptr));
        in_ptr[0] = in_l;
        out_ptr[1] = out[1];
        out_ptr[3] = out[3];

        for (uint32_t b = 0U; b < 4U; ++b) {
            fill_noise(in_l, 64U, &seed);
            fill_all_outputs(out, 64U, 123.0f);
            CHECK(dspchain_process(chain, in_ptr, out_ptr, 64U) == DSPCHAIN_OK);
            dsp_sos_process(&ref_sos, &ref_st, 1U, in_l, ref_buf, 64U);
            CHECK(buffer_close(out[1], ref_buf, 64U, 1e-6f));
            CHECK(buffer_close(out[3], ref_buf, 64U, 1e-6f));
            CHECK(memcmp(out[1], out[3], 64U * sizeof(float)) == 0);
            CHECK(buffer_finite(out[1], 64U));
            CHECK(buffer_finite(out[3], 64U));
        }
    }

    /* 8. Output filters, identical outputs. */
    {
        memset(&cfg, 0, sizeof(cfg));
        cfg.n_inputs = (uint8_t)1U;
        cfg.inputs[0] = (uint8_t)0U;
        cfg.n_outputs = (uint8_t)2U;
        out_one(&cfg.out[0], (uint8_t)0U, (uint8_t)0U, 1.0);
        cfg.out[0].n_filters = (uint8_t)2U;
        set_filter(&cfg.out[0].filters[0], DSPCHAIN_F_PEQ, 1000.0, 1.0, 6.0);
        set_filter(&cfg.out[0].filters[1], DSPCHAIN_F_HP2, 80.0, QB, 0.0);
        out_one(&cfg.out[1], (uint8_t)5U, (uint8_t)0U, 1.0);
        cfg.out[1].n_filters = (uint8_t)2U;
        cfg.out[1].filters[0] = cfg.out[0].filters[0];
        cfg.out[1].filters[1] = cfg.out[0].filters[1];
        CHECK(build(&cfg, arena, sizeof(arena), &chain) == 0);

        dsp_sos_t sos0;
        dsp_sos_t sos1;
        dsp_state_t st0 = {0.0f, 0.0f};
        dsp_state_t st1 = {0.0f, 0.0f};
        CHECK(dspchain_design_filter(&cfg.out[0].filters[0], &sos0) == DSPCHAIN_OK);
        CHECK(dspchain_design_filter(&cfg.out[0].filters[1], &sos1) == DSPCHAIN_OK);
        float tmp[DSPCHAIN_BLOCK_FRAMES];
        float ref[DSPCHAIN_BLOCK_FRAMES];

        memset(in_ptr, 0, sizeof(in_ptr));
        memset(out_ptr, 0, sizeof(out_ptr));
        in_ptr[0] = in_l;
        out_ptr[0] = out[0];
        out_ptr[5] = out[5];

        for (uint32_t b = 0U; b < 4U; ++b) {
            fill_noise(in_l, 64U, &seed);
            fill_all_outputs(out, 64U, 123.0f);
            CHECK(dspchain_process(chain, in_ptr, out_ptr, 64U) == DSPCHAIN_OK);
            dsp_sos_process(&sos0, &st0, 1U, in_l, tmp, 64U);
            dsp_sos_process(&sos1, &st1, 1U, tmp, ref, 64U);
            CHECK(buffer_close(out[0], ref, 64U, 1e-6f));
            CHECK(memcmp(out[0], out[5], 64U * sizeof(float)) == 0);
            CHECK(buffer_finite(out[0], 64U));
            CHECK(buffer_finite(out[5], 64U));
        }
    }

    /* 9. Block-size independence. */
    {
        memset(&cfg, 0, sizeof(cfg));
        cfg.n_inputs = (uint8_t)2U;
        cfg.inputs[0] = (uint8_t)0U;
        cfg.inputs[1] = (uint8_t)1U;
        cfg.n_pre = (uint8_t)1U;
        cfg.pre[0].channel = (uint8_t)0U;
        cfg.pre[0].n = (uint8_t)1U;
        set_filter(&cfg.pre[0].f[0], DSPCHAIN_F_LP1, 1000.0, QB, 0.0);
        cfg.n_outputs = (uint8_t)2U;

        dspchain_out_cfg_t *o = &cfg.out[0];
        memset(o, 0, sizeof(*o));
        o->slot = (uint8_t)1U;
        o->n_in = (uint8_t)2U;
        o->in[0].channel = (uint8_t)0U;
        o->in[0].weight = 0.8;
        o->in[1].channel = (uint8_t)1U;
        o->in[1].weight = 0.3;
        o->n_filters = (uint8_t)2U;
        set_filter(&o->filters[0], DSPCHAIN_F_PEQ, 500.0, 1.0, -4.0);
        set_filter(&o->filters[1], DSPCHAIN_F_LP2, 2000.0, QB, 0.0);
        o->gain_db = -3.0;
        o->polarity = (int8_t)-1;
        o->delay_samples = (uint16_t)7U;

        out_one(&cfg.out[1], (uint8_t)4U, (uint8_t)1U, 1.0);

        dspchain_t *chain_a = NULL;
        dspchain_t *chain_b = NULL;
        CHECK(build(&cfg, arena, sizeof(arena), &chain_a) == 0);
        CHECK(build(&cfg, arena2, sizeof(arena2), &chain_b) == 0);

        fill_noise(in_l, 256U, &seed);
        fill_noise(in_r, 256U, &seed);
        float in_l_copy[256];
        float in_r_copy[256];
        memcpy(in_l_copy, in_l, sizeof(in_l));
        memcpy(in_r_copy, in_r, sizeof(in_r));

        float a1[256];
        float a4[256];
        float b1[256];
        float b4[256];

        for (size_t off = 0U; off < 256U; off += (size_t)64U) {
            memset(in_ptr, 0, sizeof(in_ptr));
            memset(out_ptr, 0, sizeof(out_ptr));
            in_ptr[0] = in_l + off;
            in_ptr[1] = in_r + off;
            out_ptr[1] = a1 + off;
            out_ptr[4] = a4 + off;
            CHECK(dspchain_process(chain_a, in_ptr, out_ptr, 64U) == DSPCHAIN_OK);
        }
        for (size_t off = 0U; off < 256U; off += (size_t)32U) {
            memset(in_ptr, 0, sizeof(in_ptr));
            memset(out_ptr, 0, sizeof(out_ptr));
            in_ptr[0] = in_l + off;
            in_ptr[1] = in_r + off;
            out_ptr[1] = b1 + off;
            out_ptr[4] = b4 + off;
            CHECK(dspchain_process(chain_b, in_ptr, out_ptr, 32U) == DSPCHAIN_OK);
        }

        CHECK(memcmp(a1, b1, sizeof(a1)) == 0);
        CHECK(memcmp(a4, b4, sizeof(a4)) == 0);
        CHECK(buffer_finite(a1, 256U));
        CHECK(buffer_finite(a4, 256U));
        CHECK(buffer_finite(b1, 256U));
        CHECK(buffer_finite(b4, 256U));
        CHECK(memcmp(in_l, in_l_copy, sizeof(in_l)) == 0);
        CHECK(memcmp(in_r, in_r_copy, sizeof(in_r)) == 0);
    }

    /* 10. Validation and no side effects. */
    {
        memset(&cfg, 0, sizeof(cfg));
        cfg.n_inputs = (uint8_t)2U;
        cfg.inputs[0] = (uint8_t)0U;
        cfg.inputs[1] = (uint8_t)1U;
        cfg.n_outputs = (uint8_t)2U;
        out_one(&cfg.out[0], (uint8_t)0U, (uint8_t)0U, 1.0);
        cfg.out[0].n_filters = (uint8_t)1U;
        set_filter(&cfg.out[0].filters[0], DSPCHAIN_F_LP1, 1000.0, QB, 0.0);
        cfg.out[0].delay_samples = (uint16_t)5U;
        out_one(&cfg.out[1], (uint8_t)3U, (uint8_t)1U, 1.0);
        cfg.out[1].n_filters = (uint8_t)1U;
        set_filter(&cfg.out[1].filters[0], DSPCHAIN_F_HP1, 500.0, QB, 0.0);
        cfg.out[1].delay_samples = (uint16_t)3U;
        CHECK(build(&cfg, arena, sizeof(arena), &chain) == 0);

        fill_noise(in_l, 64U, &seed);
        fill_noise(in_r, 64U, &seed);
        memset(in_ptr, 0, sizeof(in_ptr));
        memset(out_ptr, 0, sizeof(out_ptr));
        in_ptr[0] = in_l;
        in_ptr[1] = in_r;
        out_ptr[0] = out[0];
        out_ptr[3] = out[3];

        fill_all_outputs(out, 64U, 123.0f);
        CHECK(dspchain_process(NULL, in_ptr, out_ptr, 64U) == DSPCHAIN_E_PARAM);
        CHECK(outputs_are_sentinel(out, 64U, 123.0f));

        const float *const *in_null = NULL;
        fill_all_outputs(out, 64U, 123.0f);
        CHECK(dspchain_process(chain, in_null, out_ptr, 64U) == DSPCHAIN_E_PARAM);
        CHECK(outputs_are_sentinel(out, 64U, 123.0f));

        float *const *out_null = NULL;
        fill_all_outputs(out, 64U, 123.0f);
        CHECK(dspchain_process(chain, in_ptr, out_null, 64U) == DSPCHAIN_E_PARAM);
        CHECK(outputs_are_sentinel(out, 64U, 123.0f));

        in_ptr[0] = NULL;
        fill_all_outputs(out, 64U, 123.0f);
        CHECK(dspchain_process(chain, in_ptr, out_ptr, 64U) == DSPCHAIN_E_PARAM);
        CHECK(outputs_are_sentinel(out, 64U, 123.0f));
        in_ptr[0] = in_l;

        out_ptr[3] = NULL;
        fill_all_outputs(out, 64U, 123.0f);
        CHECK(dspchain_process(chain, in_ptr, out_ptr, 64U) == DSPCHAIN_E_PARAM);
        CHECK(outputs_are_sentinel(out, 64U, 123.0f));
        out_ptr[3] = out[3];

        fill_all_outputs(out, 64U, 123.0f);
        CHECK(dspchain_process(chain, in_ptr, out_ptr, 0U) == DSPCHAIN_E_PARAM);
        CHECK(outputs_are_sentinel(out, 64U, 123.0f));

        fill_all_outputs(out, 64U, 123.0f);
        CHECK(dspchain_process(chain, in_ptr, out_ptr, 65U) == DSPCHAIN_E_PARAM);
        CHECK(outputs_are_sentinel(out, 64U, 123.0f));

        dspchain_t *x = NULL;
        dspchain_t *y = NULL;
        CHECK(build(&cfg, arena, sizeof(arena), &x) == 0);
        CHECK(build(&cfg, arena2, sizeof(arena2), &y) == 0);
        fill_noise(in_l, 64U, &seed);
        fill_noise(in_r, 64U, &seed);
        memset(in_ptr, 0, sizeof(in_ptr));
        in_ptr[0] = in_l;
        in_ptr[1] = in_r;

        float *out_ptr_x[DSPCHAIN_NUM_SLOTS] = {0};
        float *out_ptr_y[DSPCHAIN_NUM_SLOTS] = {0};
        out_ptr_x[0] = outx[0];
        out_ptr_x[3] = outx[3];
        out_ptr_y[0] = outy[0];
        out_ptr_y[3] = outy[3];

        fill_all_outputs(outx, 64U, 123.0f);
        fill_all_outputs(outy, 64U, 123.0f);
        CHECK(dspchain_process(x, in_ptr, out_ptr_x, 0U) == DSPCHAIN_E_PARAM);
        CHECK(dspchain_process(x, in_ptr, out_ptr_x, 64U) == DSPCHAIN_OK);
        CHECK(dspchain_process(y, in_ptr, out_ptr_y, 64U) == DSPCHAIN_OK);
        CHECK(memcmp(outx[0], outy[0], 64U * sizeof(float)) == 0);
        CHECK(memcmp(outx[3], outy[3], 64U * sizeof(float)) == 0);
    }

    /* 11. Undeclared inputs and unconfigured slots are ignored. */
    {
        memset(&cfg, 0, sizeof(cfg));
        cfg.n_inputs = (uint8_t)1U;
        cfg.inputs[0] = (uint8_t)0U;
        cfg.n_outputs = (uint8_t)1U;
        out_one(&cfg.out[0], (uint8_t)2U, (uint8_t)0U, 1.0);
        CHECK(build(&cfg, arena, sizeof(arena), &chain) == 0);

        fill_noise(in_l, 64U, &seed);
        memset(in_ptr, 0, sizeof(in_ptr));
        in_ptr[0] = in_l;
        memset(out_ptr, 0, sizeof(out_ptr));
        out_ptr[2] = out[2];
        fill_all_outputs(out, 64U, 123.0f);
        CHECK(dspchain_process(chain, in_ptr, out_ptr, 64U) == DSPCHAIN_OK);
        CHECK(memcmp(out[2], in_l, 64U * sizeof(float)) == 0);

        fill_all_outputs(out, 64U, 123.0f);
        for (uint32_t s = 0U; s < (uint32_t)DSPCHAIN_NUM_SLOTS; ++s) {
            out_ptr[s] = out[s];
        }
        CHECK(dspchain_process(chain, in_ptr, out_ptr, 64U) == DSPCHAIN_OK);
        for (uint32_t s = 0U; s < (uint32_t)DSPCHAIN_NUM_SLOTS; ++s) {
            if (s != 2U) {
                for (size_t i = 0U; i < 64U; ++i) {
                    CHECK(out[s][i] == 123.0f);
                }
            }
        }
    }

    /* 13. Boundary frame counts. */
    {
        memset(&cfg, 0, sizeof(cfg));
        cfg.n_inputs = (uint8_t)1U;
        cfg.inputs[0] = (uint8_t)0U;
        cfg.n_outputs = (uint8_t)1U;
        out_one(&cfg.out[0], (uint8_t)0U, (uint8_t)0U, 1.0);
        cfg.out[0].n_filters = (uint8_t)1U;
        set_filter(&cfg.out[0].filters[0], DSPCHAIN_F_LP1, 1000.0, QB, 0.0);

        dspchain_t *x = NULL;
        dspchain_t *y = NULL;
        CHECK(build(&cfg, arena, sizeof(arena), &x) == 0);
        CHECK(build(&cfg, arena2, sizeof(arena2), &y) == 0);

        fill_noise(in_l, 64U, &seed);
        memset(in_ptr, 0, sizeof(in_ptr));
        in_ptr[0] = in_l;

        float *out_ptr_x[DSPCHAIN_NUM_SLOTS] = {0};
        float *out_ptr_y[DSPCHAIN_NUM_SLOTS] = {0};
        out_ptr_x[0] = outx[0];
        out_ptr_y[0] = outy[0];

        CHECK(dspchain_process(x, in_ptr, out_ptr_x, 1U) == DSPCHAIN_OK);
        in_ptr[0] = in_l + 1;
        out_ptr_x[0] = outx[0] + 1;
        CHECK(dspchain_process(x, in_ptr, out_ptr_x, 63U) == DSPCHAIN_OK);

        in_ptr[0] = in_l;
        CHECK(dspchain_process(y, in_ptr, out_ptr_y, 64U) == DSPCHAIN_OK);
        CHECK(memcmp(outx[0], outy[0], 64U * sizeof(float)) == 0);
    }

    printf("PASS: test_dspchain_proc\n");
    return 0;
}
