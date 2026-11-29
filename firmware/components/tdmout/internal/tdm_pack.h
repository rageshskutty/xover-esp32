#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Number of 32-bit words in one lane frame (4 slots x 32 bit, 128 BCK; ADR 0015). */
#define TDM_PACK_SLOTS_PER_FRAME 4U

/*
 * Pack n_channels (1..4) planar channels into frame-major 4-slot TDM frames, one call per lane.
 * Slot i (i < n_channels) takes channels[i]; the remaining slots are zero. No scaling or byte swap.
 * Lane A passes the four channels of DAC0 and DAC1; lane B passes the two channels of DAC2.
 * Only channels[0..n_channels-1] are read and must be non-NULL.
 * Returns 0 on success (including n_frames == 0, which touches nothing) and -1 on any invalid
 * argument; on -1 the output buffer is not modified.
 */
int tdm_pack_4slot(const int32_t *const *channels, size_t n_channels, size_t n_frames,
                   int32_t *interleaved, size_t out_words);

#ifdef __cplusplus
}
#endif
