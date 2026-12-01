#include "tdm_pack.h"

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
    const size_t required_words = n_frames * TDM_PACK_SLOTS_PER_LANE;
    if (lane0_words < required_words || lane1_words < required_words) {
        return -1;
    }

    for (size_t frame_index = 0U; frame_index < n_frames; frame_index++) {
        int32_t *const frame0 = &lane0[frame_index * TDM_PACK_SLOTS_PER_LANE];
        int32_t *const frame1 = &lane1[frame_index * TDM_PACK_SLOTS_PER_LANE];

        frame0[0] = channels[0][frame_index];
        frame0[1] = channels[1][frame_index];
        frame0[2] = channels[2][frame_index];
        frame0[3] = channels[3][frame_index];

        frame1[0] = channels[4][frame_index];
        frame1[1] = channels[5][frame_index];
        frame1[2] = 0;
        frame1[3] = 0;
    }
    return 0;
}
