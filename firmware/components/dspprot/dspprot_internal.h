#ifndef DSPPROT_INTERNAL_H
#define DSPPROT_INTERNAL_H

/* Private layout of dspprot (ADR 0021), shared by the core-0 builder and the
 * RT processor. Everything lives in the caller arena (R3). */

#include <stdint.h>

#include "dspblocks.h"
#include "dspprot.h"

#define DSPPROT_Q24_ONE     16777216U /* 2^24: moving-average samples are Q24 */
#define DSPPROT_MA_FULL     (XOVER_LIMITER_ATTACK_SAMPLES * DSPPROT_Q24_ONE)

/* Values derived once on core 0. */
typedef struct {
    dsp_sos_t w[DSPPROT_MAX_WEIGHTING];
    float thr_peak;                    /* linear weighted-peak threshold */
    float rel_a;                       /* 1 - exp(-1 / (release_ms fs)) */
    float ceiling;                     /* linear, (0, 1] */
    float th_c[DSPPROT_MAX_THERMAL];   /* 1 - exp(-RMS_DECIM / (tau fs)) */
    float th_ms[DSPPROT_MAX_THERMAL];  /* threshold as mean square */
    float th_rms[DSPPROT_MAX_THERMAL]; /* threshold as RMS */
    uint32_t bucket;                   /* peak-hold bucket length in samples */
    uint8_t slot;
    uint8_t n_w;
    uint8_t n_th;
} dspprot_slot_cfg_t;

/* Sliding-window minimum over the last XOVER_LIMITER_ATTACK_SAMPLES samples:
 * monotonic queue in a ring, amortised O(1) per sample, never more than
 * XOVER_LIMITER_ATTACK_SAMPLES entries. */
typedef struct {
    float val[XOVER_LIMITER_ATTACK_SAMPLES];
    uint32_t t[XOVER_LIMITER_ATTACK_SAMPLES];
    uint32_t head;
    uint32_t count;
} dspprot_minq_t;

typedef struct {
    dsp_state_t wst[DSPPROT_MAX_WEIGHTING];
    float hold_ring[DSPPROT_HOLD_BUCKETS];
    float hold_max;   /* maximum of hold_ring */
    float hold_cur;   /* maximum of the current bucket */
    uint32_t hold_cnt;
    uint32_t hold_pos;
    float ms[DSPPROT_MAX_THERMAL];
    float rms_acc;
    uint32_t rms_cnt;
    float r_th;
    dspprot_minq_t minq;
    uint32_t ma_ring[XOVER_LIMITER_ATTACK_SAMPLES];
    uint32_t ma_sum;
    uint32_t ma_pos;
    float e;          /* attenuation depth 1 - g; 0 is unity gain */
    uint32_t t;       /* sample counter, wraps; only differences are used */
    float delay[XOVER_LIMITER_LOOKAHEAD_SAMPLES];
    uint32_t d_pos;
    float det[DSPCHAIN_BLOCK_FRAMES];   /* detector copy of the block */
    float gain[DSPCHAIN_BLOCK_FRAMES];  /* gain of the block before linking */
} dspprot_slot_state_t;

typedef struct {
    dspprot_slot_cfg_t cfg;
    dspprot_slot_state_t st;
} dspprot_slot_t;

struct dspprot {
    uint32_t mask;
    uint8_t n_slots;
    uint8_t n_links;
    uint8_t link_n[DSPPROT_MAX_LINKS];
    uint8_t link_idx[DSPPROT_MAX_LINKS][DSPCHAIN_NUM_SLOTS]; /* indices into slots[] */
    dspprot_slot_t *slots;
};

/* Fresh state: delay line and detectors zero, gain and windows at 1. */
void dspprot_slot_reset(dspprot_slot_t *s);

#endif /* DSPPROT_INTERNAL_H */
