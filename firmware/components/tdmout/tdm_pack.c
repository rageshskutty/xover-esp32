#include "tdm_pack.h"

int tdm_pack_4slot(const int32_t *const *channels, size_t n_channels, size_t n_frames,
                   int32_t *interleaved, size_t out_words)
{
    if (n_frames == 0U) {
        return 0;
    }
    if (channels == NULL || interleaved == NULL) {
        return -1;
    }
    if (n_channels == 0U || n_channels > TDM_PACK_SLOTS_PER_FRAME) {
        return -1;
    }
    for (size_t ch = 0U; ch < n_channels; ch++) {
        if (channels[ch] == NULL) {
            return -1;
        }
    }
    if (n_frames > SIZE_MAX / TDM_PACK_SLOTS_PER_FRAME) {
        return -1;
    }
    if (out_words < n_frames * TDM_PACK_SLOTS_PER_FRAME) {
        return -1;
    }
    for (size_t f = 0U; f < n_frames; f++) {
        int32_t *frame = &interleaved[f * TDM_PACK_SLOTS_PER_FRAME];
        for (size_t ch = 0U; ch < n_channels; ch++) {
            frame[ch] = channels[ch][f];
        }
        for (size_t ch = n_channels; ch < TDM_PACK_SLOTS_PER_FRAME; ch++) {
            frame[ch] = 0;
        }
    }
    return 0;
}
