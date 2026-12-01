#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Number of 32-bit words in one lane 0 frame (I2S0, 4 slots x 32 bit, 128 BCK). */
#define TDM_PACK_LANE0_SLOTS 4U
/* Number of 32-bit words in one lane 1 frame (I2S1, 2 slots x 32 bit, 64 BCK). ADR 0018. */
#define TDM_PACK_LANE1_SLOTS 2U

/*
 * Pack n_channels planar channels into frame-major lane frames.
 * Slot i < n_channels takes channels[i]; the remaining slots are zero. No scaling or byte swap.
 * tdm_pack_4slot accepts 1 to 4 channels and writes 4 words per frame.
 * tdm_pack_2slot accepts 1 to 2 channels and writes 2 words per frame.
 * Returns 0 on success (including n_frames == 0) and -1 on any invalid argument:
 * n_channels out of range, NULL channels, NULL used channels[i], NULL output with
 * n_frames > 0, n_frames too large for the slot count, or out_words < n_frames * slots.
 * On -1 the output buffer is not modified.
 */
int tdm_pack_4slot(const int32_t *const *channels, size_t n_channels, size_t n_frames,
                   int32_t *interleaved, size_t out_words);
int tdm_pack_2slot(const int32_t *const *channels, size_t n_channels, size_t n_frames,
                   int32_t *interleaved, size_t out_words);

#ifdef __cplusplus
}
#endif
