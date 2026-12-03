/*
 * V1-31 LOOPBACK-DSP: tone source for the DSP loopback self-test (ADR 0024
 * amendment). audiosrc_tone_fill is pure C and host-tested. audiosrc_tone_set
 * exists only in CONFIG_XOVER_BRINGUP_MODE_LOOPBACK_DSP builds, where the
 * audiosrc producer task plays this tone instead of reading the PCM1808.
 * Hardware behaviour is UNVERIFIED.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "audiosrc_ring.h" /* audiosrc_frame_t */

#ifdef __cplusplus
extern "C" {
#endif

#define AUDIOSRC_TONE_FILL 768U
#define AUDIOSRC_TONE_MAX_DBFS (-30.0f)

/* Fills n frames, left == right, sample k = start + i:
 * lrintf(A * sinf(2*pi*((k*freq_hz) % 48000) / 48000)), A = 10^(level/20) * 8388607.
 * freq_hz 0 -> all zero. Returns -1 (frames untouched) if f NULL with n > 0, freq_hz > 20000,
 * level not finite, level > AUDIOSRC_TONE_MAX_DBFS or < -120. */
int audiosrc_tone_fill(audiosrc_frame_t *f, size_t n, uint32_t freq_hz, float level_dbfs, uint32_t start);

/* LOOPBACK_DSP builds only (target): set the producer's tone; atomic, any task. Same limits; -1 on bad args. */
int audiosrc_tone_set(uint32_t freq_hz, float level_dbfs);

#ifdef __cplusplus
}
#endif
