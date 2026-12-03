#ifndef BRINGUP_PASSTHRU_H
#define BRINGUP_PASSTHRU_H

#include <stddef.h>
#include <stdint.h>

#include "audiosrc_ring.h" /* audiosrc_frame_t: signed 24-bit samples sign-extended in int32_t */
#include "tdm_pack.h"

#define BRINGUP_PASSTHRU_FRAMES      64U
#define BRINGUP_PASSTHRU_CHANNELS    6U
#define BRINGUP_PASSTHRU_RAMP_FRAMES 960U /* 20 ms at 48 kHz, S7 ramp-up */
#define BRINGUP_PASSTHRU_DOWN_STEP   4U   /* ramp-down is 4x faster: 240 frames = 5 ms (S7) */
#define BRINGUP_PASSTHRU_MAX_DBFS    (-30.0f)
#define BRINGUP_PASSTHRU_MIN_DBFS    (-120.0f)

typedef struct {
    float gain;          /* fixed gain from 24-bit input to 32-bit TDM word, set by init */
    uint32_t pos;        /* ramp position 0..960; gain applied is gain * pos / 960 */
    int32_t last_l;      /* last received frame, used to pad an underrun */
    int32_t last_r;
    uint32_t underruns;  /* blocks with fewer frames than requested */
} bringup_passthru_state_t;

typedef struct {
    int32_t ch[BRINGUP_PASSTHRU_CHANNELS][BRINGUP_PASSTHRU_FRAMES];
    int32_t lane0[BRINGUP_PASSTHRU_FRAMES * TDM_PACK_LANE0_SLOTS]; /* 256 words, DAC0 + DAC1 */
    int32_t lane1[BRINGUP_PASSTHRU_FRAMES * TDM_PACK_LANE1_SLOTS]; /* 128 words, DAC2 */
} bringup_passthru_block_t;

/* Zero the state, ramp position 0, and compute the fixed gain so a full-scale 24-bit input peaks at
 * the effective cap min(-30, cap_dbfs) dBFS. Returns 0, or -1 if st is NULL or cap_dbfs is not
 * finite or below -120 (st is then zeroed, gain 0). */
int bringup_passthru_init(bringup_passthru_state_t *st, float cap_dbfs);

/* One block of n (1..64) frames. in[0..n_read) are valid (n_read <= n). Frame i < n_read uses input
 * in[i] and ramps up by 1/960 of the gain per frame (full gain after 960 frames). Frame i >= n_read
 * repeats the last received frame and ramps down by 4/960 per frame (0 after 240 frames); such a
 * block counts one underrun. L goes to slots 0, 2, 4 and R to slots 1, 3, 5: channels 0-3 to lane0
 * with tdm_pack_4slot, channels 4-5 to lane1 with tdm_pack_2slot. Returns 0, or -1 if st, b or in is
 * NULL, n is 0 or above 64, or n_read > n; on -1 lane0 and lane1 are all 0. */
int bringup_passthru_block(bringup_passthru_state_t *st, bringup_passthru_block_t *b,
                           const audiosrc_frame_t *in, size_t n, size_t n_read);

#ifdef ESP_PLATFORM
/* Bring-up PASSTHRU mode (target only). Never returns; mute stays low unless
 * CONFIG_XOVER_BRINGUP_PASSTHRU_UNMUTE=y (AGENTS S3: speakers and amps disconnected). */
void bringup_passthru_run(void);
#endif

#endif /* BRINGUP_PASSTHRU_H */
