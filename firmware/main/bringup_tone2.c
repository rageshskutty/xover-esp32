#include "bringup_tone2.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define BRINGUP_TONE2_LANE0_CHANNELS 4U
#define BRINGUP_TONE2_LANE1_CHANNELS 2U

static void bringup_tone2_zero(bringup_tone2_block_t *b)
{
    (void)memset(b, 0, sizeof *b);
}

int bringup_tone2_block(bringup_tone2_block_t *b, float level_dbfs, float cap_dbfs, uint32_t start_frame)
{
    if (b == NULL) {
        return -1;
    }

    bringup_tone2_zero(b);

    int32_t *chp[BRINGUP_TONE_CHANNELS];
    for (size_t ch = 0U; ch < BRINGUP_TONE_CHANNELS; ch++) {
        chp[ch] = b->ch[ch];
    }
    if (bringup_tone_fill(level_dbfs, cap_dbfs, start_frame, BRINGUP_TONE2_FRAMES, chp) != 0) {
        bringup_tone2_zero(b);
        return -1;
    }

    /* S7 ramp: frame n < 960 is scaled by n / 960, truncated toward zero. */
    for (size_t ch = 0U; ch < BRINGUP_TONE_CHANNELS; ch++) {
        for (size_t i = 0U; i < BRINGUP_TONE2_FRAMES; i++) {
            const uint64_t n = (uint64_t)start_frame + (uint64_t)i;
            if (n < (uint64_t)BRINGUP_TONE2_RAMP_FRAMES) {
                const int64_t x = (int64_t)b->ch[ch][i];
                b->ch[ch][i] = (int32_t)((x * (int64_t)n) / (int64_t)BRINGUP_TONE2_RAMP_FRAMES);
            }
        }
    }

    const int32_t *const lane0_src[BRINGUP_TONE2_LANE0_CHANNELS] = {
        b->ch[0], b->ch[1], b->ch[2], b->ch[3]
    };
    const int32_t *const lane1_src[BRINGUP_TONE2_LANE1_CHANNELS] = {
        b->ch[4], b->ch[5]
    };
    if (tdm_pack_4slot(lane0_src, BRINGUP_TONE2_LANE0_CHANNELS, BRINGUP_TONE2_FRAMES,
                       b->lane0, sizeof b->lane0 / sizeof b->lane0[0]) != 0) {
        bringup_tone2_zero(b);
        return -1;
    }
    if (tdm_pack_2slot(lane1_src, BRINGUP_TONE2_LANE1_CHANNELS, BRINGUP_TONE2_FRAMES,
                       b->lane1, sizeof b->lane1 / sizeof b->lane1[0]) != 0) {
        bringup_tone2_zero(b);
        return -1;
    }

    return 0;
}
