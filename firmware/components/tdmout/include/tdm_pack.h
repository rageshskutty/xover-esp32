#ifndef TDM_PACK_H
#define TDM_PACK_H

#include <stddef.h>
#include <stdint.h>

#define TDM_PACK_AUDIO_CHANNELS 6U
#define TDM_PACK_SLOTS_PER_LANE 4U

/*
 * Pack six interleaved-by-frame source channels into the two ADR 0015 lanes.
 * lane0 slots: DAC0 L/R, DAC1 L/R (channels 0..3).
 * lane1 slots: DAC2 L/R, then two zero-filled unused slots (channels 4..5).
 * Each output contains n_frames * 4 int32_t words.
 */
int tdm_pack_4slot(const int32_t *const channels[TDM_PACK_AUDIO_CHANNELS], size_t n_frames,
                   int32_t *lane0, size_t lane0_words, int32_t *lane1, size_t lane1_words);

#endif /* TDM_PACK_H */
