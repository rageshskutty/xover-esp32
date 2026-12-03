#ifndef BRINGUP_TONE2_H
#define BRINGUP_TONE2_H

#include <stdint.h>

#include "bringup_tone.h"
#include "tdm_pack.h"

#define BRINGUP_TONE2_FRAMES     64U
#define BRINGUP_TONE2_RAMP_FRAMES 960U  /* 20 ms at 48 kHz, S7 ramp-up */

typedef struct {
    int32_t ch[BRINGUP_TONE_CHANNELS][BRINGUP_TONE2_FRAMES];
    int32_t lane0[BRINGUP_TONE2_FRAMES * TDM_PACK_LANE0_SLOTS]; /* 256 words */
    int32_t lane1[BRINGUP_TONE2_FRAMES * TDM_PACK_LANE1_SLOTS]; /* 128 words */
} bringup_tone2_block_t;

/* One block starting at start_frame: bringup_tone_fill(level_dbfs, cap_dbfs, start_frame, 64, ch),
 * then each sample of frame n = start_frame + i with n < 960 is scaled by n / 960
 * ((int32_t)(((int64_t)x * n) / 960), truncation toward zero), then channels 0-3 -> lane0 with
 * tdm_pack_4slot and channels 4-5 -> lane1 with tdm_pack_2slot.
 * Returns 0, or -1 if b is NULL or bringup_tone_fill / tdm_pack fails; on -1 lane0 and lane1 are all 0. */
int bringup_tone2_block(bringup_tone2_block_t *b, float level_dbfs, float cap_dbfs, uint32_t start_frame);

#ifdef ESP_PLATFORM
/* Bring-up TONE mode (target only). Never returns; mute stays low unless
 * CONFIG_XOVER_BRINGUP_TONE_UNMUTE=y (AGENTS S3: speakers and amps disconnected). */
void bringup_tone2_run(void);
#endif

#endif /* BRINGUP_TONE2_H */
