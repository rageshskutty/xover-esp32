#ifndef DSPFEED_H
#define DSPFEED_H

#include <stddef.h>
#include <stdint.h>
#include <stdatomic.h>
#include "dspchain.h"
#include "tdm_pack.h"

#define DSPFEED_FRAMES      DSPCHAIN_BLOCK_FRAMES                 /* 64 */
#define DSPFEED_S24_SCALE   (1.0f / 8388608.0f)
#define DSPFEED_LANE0_WORDS (DSPFEED_FRAMES * TDM_PACK_LANE0_SLOTS) /* 256 */
#define DSPFEED_LANE1_WORDS (DSPFEED_FRAMES * TDM_PACK_LANE1_SLOTS) /* 128 */

typedef struct { int32_t left, right; } dspfeed_frame_t; /* layout of audiosrc_frame_t */

typedef struct {
    float in[DSPCHAIN_MAX_INPUTS][DSPFEED_FRAMES];
    float out[DSPCHAIN_NUM_SLOTS][DSPFEED_FRAMES];
    int32_t q31[DSPCHAIN_NUM_SLOTS][DSPFEED_FRAMES];
    int32_t lane0[DSPFEED_LANE0_WORDS];
    int32_t lane1[DSPFEED_LANE1_WORDS];
    _Atomic(uint32_t) underrun_blocks;
} dspfeed_t;

void dspfeed_init(dspfeed_t *f);          /* all buffers 0, counter 0 */

/* RT. frames may be NULL only if n_in == 0. n_in > 64 or f/e NULL -> DSPCHAIN_E_PARAM and
 * lane0/lane1 all zero. n_in < 64 counts one underrun; missing frames are zero. */
dspchain_err_t dspfeed_process_block(dspfeed_t *f, dspengine_t *e,
                                     const dspfeed_frame_t *frames, size_t n_in);

uint32_t dspfeed_underruns(const dspfeed_t *f);

#endif /* DSPFEED_H */
