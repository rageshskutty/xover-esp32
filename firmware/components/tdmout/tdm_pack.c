#include "tdm_pack.h"

#include <stdint.h>

int tdm_pack_4slot(const int32_t *const channels[TDM_PACK_AUDIO_CHANNELS], size_t n_frames,
                   int32_t *lane0, size_t lane0_words, int32_t *lane1, size_t lane1_words)
{
    if (n_frames == 0U) {
        return 0;
    }
    if (channels == NULL || lane0 == NULL || lane1 == NULL) {
        return -1;
    }
    for (size_t ch = 0U; ch < TDM_PACK_AUDIO_CHANNELS; ch++) {
        if (channels[ch] == NULL) {
            return -1;
        }
    }
    if (n_frames > SIZE_MAX / TDM_PACK_SLOTS_PER_LANE) {
        return -1;
    }
    const size_t words = n_frames * TDM_PACK_SLOTS_PER_LANE;
    if (lane0_words < words || lane1_words < words) {
        return -1;
    }

    for (size_t f = 0U; f < n_frames; f++) {
        int32_t *const f0 = &lane0[f * TDM_PACK_SLOTS_PER_LANE];
        int32_t *const f1 = &lane1[f * TDM_PACK_SLOTS_PER_LANE];
        f0[0] = channels[0][f];
        f0[1] = channels[1][f];
        f0[2] = channels[2][f];
        f0[3] = channels[3][f];
        f1[0] = channels[4][f];
        f1[1] = channels[5][f];
        f1[2] = 0;
        f1[3] = 0;
    }
    return 0;
}
