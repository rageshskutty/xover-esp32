#ifndef DSPCHAIN_INTERNAL_H
#define DSPCHAIN_INTERNAL_H

/*
 * Private layout of a compiled chain (ADR 0019). Shared by dspchain_build.c
 * (core 0) and dspchain_rt.c (real-time). Not part of the public contract.
 * The whole object and everything it points to live in the caller arena.
 */

#include "dspchain.h"

typedef struct {
    uint32_t n;            /* number of sections */
    dsp_sos_t *sos;        /* n entries, NULL when n == 0 */
    dsp_state_t *st;       /* n entries, NULL when n == 0 */
} dspchain_list_t;

typedef struct {
    uint8_t channel;
    dspchain_list_t list;  /* n >= 1; a pre entry with no filters is not stored */
    float *buf;            /* DSPCHAIN_BLOCK_FRAMES floats, filtered input */
} dspchain_pre_rt_t;

typedef struct {
    uint8_t slot;
    uint8_t n_in;
    uint8_t in_ch[DSPCHAIN_MAX_MIX];
    float weight[DSPCHAIN_MAX_MIX];
    dspchain_list_t list;  /* user filters, n may be 0 */
    dsp_gain_t trim;       /* constant polarity * dsp_db_to_linear(gain_db) */
    dsp_delay_t delay;     /* valid only when delay_samples > 0 */
    uint32_t delay_samples;
} dspchain_out_rt_t;

struct dspchain {
    uint32_t slot_mask;      /* bit s set when slot s is configured */
    uint32_t section_count;  /* pre + output sections */
    uint32_t input_mask;     /* bit c set when input channel c is declared */
    int8_t pre_index[DSPCHAIN_MAX_INPUTS]; /* index into pre[], or -1 */
    uint8_t n_pre;
    dspchain_pre_rt_t pre[DSPCHAIN_MAX_INPUTS];
    uint8_t n_out;
    dspchain_out_rt_t out[DSPCHAIN_MAX_OUTPUTS]; /* in configuration order */
};

#endif /* DSPCHAIN_INTERNAL_H */
