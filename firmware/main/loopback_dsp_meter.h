/* V1-31 LOOPBACK-DSP: level meter and ramp envelope (pure C, host-tested, core 0 only). */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define LBDSP_SLOTS 6U
#define LBDSP_LANE0_SLOTS 4U
#define LBDSP_LANE1_SLOTS 2U

/* One instance per lane in the run: `frames` counts the frames of the lane that was added. */
typedef struct {
    double sumsq[LBDSP_SLOTS];
    uint32_t frames;
    int32_t peak[LBDSP_SLOTS];
} lbdsp_meter_t;

void lbdsp_meter_reset(lbdsp_meter_t *m);

/* words: lane 0 frames are 4 words (slots 0-3), lane 1 frames are 2 words (slots 4-5).
 * Adds n_frames of one lane; lane 0 -> slots 0-3, lane 1 -> slots 4-5. */
void lbdsp_meter_add(lbdsp_meter_t *m, uint32_t lane, const int32_t *words, size_t n_frames);

/* 20*log10(sqrt(2*sumsq/frames)/2^31); -200.0 if sumsq is 0 or frames 0. */
double lbdsp_meter_level_db(const lbdsp_meter_t *m, uint32_t slot);

/* Ramp length in ms from 1 ms window peaks (48 frames each): from the first window whose peak
 * exceeds 1 % of `steady` to the first window that reaches 99 % of it (up), or from the last
 * window >= 99 % to the first window below 1 % (down). -1 if not found. For up the first
 * window must be at or below 1 % (the start of the ramp has to be inside the record). */
int32_t lbdsp_ramp_ms(const int32_t *win_peak, size_t n_win, int32_t steady, bool up);

#ifdef __cplusplus
}
#endif
