#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TDM_PACK_SLOTS_PER_LANE 4U
#define TDM_PACK_AUDIO_CHANNELS 6U

/*
 * Channels 0..3 map to I2S0 slots 0..3 (DAC0 then DAC1).
 * Channels 4..5 map to I2S1 slots 0..1 (DAC2); lane1 slots 2..3 are zero.
 * Each output has n_frames * 4 words. On invalid input output is untouched.
 */
int tdm_pack_4slot(const int32_t *const channels[TDM_PACK_AUDIO_CHANNELS], size_t n_frames,
                   int32_t *lane0, size_t lane0_words, int32_t *lane1, size_t lane1_words);

#ifdef __cplusplus
}
#endif
