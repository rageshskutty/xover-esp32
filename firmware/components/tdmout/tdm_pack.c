#include "tdm_pack.h"

static int pack_lane(const int32_t *const *channels, size_t n_channels, size_t slots,
                     size_t n_frames, int32_t *interleaved, size_t out_words)
{
    if (n_channels == 0U || n_channels > slots) {
        return -1;
    }
    if (n_frames == 0U) {
        return 0;
    }
    if (channels == NULL || interleaved == NULL) {
        return -1;
    }
    for (size_t ch = 0U; ch < n_channels; ch++) {
        if (channels[ch] == NULL) {
            return -1;
        }
    }
    if (n_frames > SIZE_MAX / slots) {
        return -1;
    }
    if (out_words < n_frames * slots) {
        return -1;
    }
    for (size_t f = 0U; f < n_frames; f++) {
        int32_t *frame = &interleaved[f * slots];
        for (size_t ch = 0U; ch < n_channels; ch++) {
            frame[ch] = channels[ch][f];
        }
        for (size_t ch = n_channels; ch < slots; ch++) {
            frame[ch] = 0;
        }
    }
    return 0;
}

int tdm_pack_4slot(const int32_t *const *channels, size_t n_channels, size_t n_frames,
                   int32_t *interleaved, size_t out_words)
{
    return pack_lane(channels, n_channels, TDM_PACK_LANE0_SLOTS, n_frames, interleaved, out_words);
}

int tdm_pack_2slot(const int32_t *const *channels, size_t n_channels, size_t n_frames,
                   int32_t *interleaved, size_t out_words)
{
    return pack_lane(channels, n_channels, TDM_PACK_LANE1_SLOTS, n_frames, interleaved, out_words);
}
