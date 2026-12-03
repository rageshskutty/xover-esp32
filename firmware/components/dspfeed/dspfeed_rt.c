#include "dspfeed.h"

#include <string.h>

static void zero_lanes(dspfeed_t *f)
{
    memset(f->lane0, 0, sizeof(f->lane0));
    memset(f->lane1, 0, sizeof(f->lane1));
}

void dspfeed_init(dspfeed_t *f)
{
    if (f == NULL) {
        return;
    }
    memset(f->in, 0, sizeof(f->in));
    memset(f->out, 0, sizeof(f->out));
    memset(f->q31, 0, sizeof(f->q31));
    zero_lanes(f);
    atomic_store_explicit(&f->underrun_blocks, 0U, memory_order_relaxed);
}

dspchain_err_t dspfeed_process_block(dspfeed_t *f, dspengine_t *e,
                                     const dspfeed_frame_t *frames, size_t n_in)
{
    if (f == NULL) {
        return DSPCHAIN_E_PARAM;
    }
    if (e == NULL || n_in > DSPFEED_FRAMES || (frames == NULL && n_in != 0U)) {
        zero_lanes(f);
        return DSPCHAIN_E_PARAM;
    }

    if (n_in < DSPFEED_FRAMES) {
        (void)atomic_fetch_add_explicit(&f->underrun_blocks, 1U, memory_order_relaxed);
    }

    memset(f->in, 0, sizeof(f->in));
    for (size_t i = 0U; i < n_in; ++i) {
        f->in[0][i] = (float)frames[i].left * DSPFEED_S24_SCALE;
        f->in[1][i] = (float)frames[i].right * DSPFEED_S24_SCALE;
    }

    const float *in_ptr[DSPCHAIN_MAX_INPUTS];
    float *out_ptr[DSPCHAIN_NUM_SLOTS];
    for (size_t c = 0U; c < DSPCHAIN_MAX_INPUTS; ++c) {
        in_ptr[c] = f->in[c];
    }
    for (size_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
        out_ptr[s] = f->out[s];
    }

    dspengine_process(e, in_ptr, out_ptr, DSPFEED_FRAMES);

    for (size_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
        dspengine_float_to_i32(f->out[s], f->q31[s], DSPFEED_FRAMES);
    }

    const int32_t *l0[TDM_PACK_LANE0_SLOTS] = {f->q31[0], f->q31[1], f->q31[2], f->q31[3]};
    const int32_t *l1[TDM_PACK_LANE1_SLOTS] = {f->q31[4], f->q31[5]};
    if (tdm_pack_4slot(l0, TDM_PACK_LANE0_SLOTS, DSPFEED_FRAMES, f->lane0,
                       DSPFEED_LANE0_WORDS) != 0 ||
        tdm_pack_2slot(l1, TDM_PACK_LANE1_SLOTS, DSPFEED_FRAMES, f->lane1,
                       DSPFEED_LANE1_WORDS) != 0) {
        zero_lanes(f);
        return DSPCHAIN_E_PARAM;
    }
    return DSPCHAIN_OK;
}

uint32_t dspfeed_underruns(const dspfeed_t *f)
{
    if (f == NULL) {
        return 0U;
    }
    return atomic_load_explicit(&f->underrun_blocks, memory_order_relaxed);
}
