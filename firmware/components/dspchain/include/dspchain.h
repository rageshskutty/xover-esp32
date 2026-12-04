#ifndef DSPCHAIN_H
#define DSPCHAIN_H

/*
 * dspchain public contract (ADR 0019). No ESP-IDF includes.
 * Core 0 functions may use double; RT functions are float only and run in
 * the DSP task (dspchain_rt.c, dspengine_rt.c).
 */

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdatomic.h>

#include "dspblocks.h"

#define DSPCHAIN_FS_HZ          48000U
#define DSPCHAIN_BLOCK_FRAMES   64U   /* max frames per process call */
#define DSPCHAIN_MAX_INPUTS     6U    /* L0 R1 C2 LFE3 SL4 SR5 */
#define DSPCHAIN_NUM_SLOTS      6U    /* lane 0 slots 0-3, lane 1 slots 4-5 */
#define DSPCHAIN_MAX_OUTPUTS    6U
#define DSPCHAIN_MAX_MIX        8U
#define DSPCHAIN_MAX_FILTERS    16U   /* per list */
#define DSPCHAIN_MAX_SECTIONS   96U   /* pre + output filters, one section each */

typedef enum {
    DSPCHAIN_OK = 0,
    DSPCHAIN_E_PARAM,     /* NULL, structural violation, misaligned arena */
    DSPCHAIN_E_RANGE,     /* numeric field out of bounds */
    DSPCHAIN_E_UNSTABLE,  /* designed section failed dsp_check_stable */
    DSPCHAIN_E_RESOURCE,  /* more than DSPCHAIN_MAX_SECTIONS filters */
    DSPCHAIN_E_NOMEM,     /* arena too small */
    DSPCHAIN_E_STATE,     /* call not allowed in the current engine state */
    DSPCHAIN_E_PROTECT,   /* chain uses a slot the protection hook does not cover */
    DSPCHAIN_E_BUSY       /* request pending, or engine in FAULT */
} dspchain_err_t;

typedef enum {
    DSPCHAIN_F_LP1 = 0,
    DSPCHAIN_F_HP1,
    DSPCHAIN_F_LP2,
    DSPCHAIN_F_HP2,
    DSPCHAIN_F_PEQ,
    DSPCHAIN_F_LSHELF,
    DSPCHAIN_F_HSHELF,
    DSPCHAIN_F_AP1,
    DSPCHAIN_F_AP2,
    DSPCHAIN_F_NOTCH,
    DSPCHAIN_F_LT     /* Linkwitz transform (ADR 0036); never in protection weighting */
} dspchain_ftype_t;

typedef struct {
    dspchain_ftype_t type;
    double f_hz;      /* [20, 21600); LT: box resonance f0 */
    double q;         /* [0.1, 20]; LT: box Q0; LSHELF/HSHELF: shelf Q (0.7071 = S 1) */
    double gain_db;   /* [-24, 12]; exactly 0 unless PEQ, LSHELF, HSHELF */
    double fp_hz;     /* LT only: target fp, [20, 21600); ignored by other types */
    double qp;        /* LT only: target Qp, [0.1, 20]; ignored by other types */
} dspchain_filter_t;

typedef struct {
    uint8_t channel;  /* input channel index 0..5 */
    uint8_t n;
    dspchain_filter_t f[DSPCHAIN_MAX_FILTERS];
} dspchain_pre_t;

typedef struct {
    uint8_t channel;
    double weight;    /* finite, non-zero, |w| <= 4 */
} dspchain_mix_t;

typedef struct {
    uint8_t slot;     /* 0..DSPCHAIN_NUM_SLOTS-1, unique across outputs */
    uint8_t n_in;
    dspchain_mix_t in[DSPCHAIN_MAX_MIX];
    uint8_t n_filters;
    dspchain_filter_t filters[DSPCHAIN_MAX_FILTERS];
    double gain_db;   /* [-60, 12] */
    int8_t polarity;  /* +1 or -1 */
    uint16_t delay_samples; /* 0..960 */
} dspchain_out_cfg_t;

typedef struct {
    uint8_t n_inputs;
    uint8_t inputs[DSPCHAIN_MAX_INPUTS];
    uint8_t n_pre;
    dspchain_pre_t pre[DSPCHAIN_MAX_INPUTS];
    uint8_t n_outputs;
    dspchain_out_cfg_t out[DSPCHAIN_MAX_OUTPUTS];
} dspchain_cfg_t;

typedef struct dspchain dspchain_t; /* opaque, lives in the caller arena */

/* Core 0 */
dspchain_err_t dspchain_design_filter(const dspchain_filter_t *f, dsp_sos_t *out);
dspchain_err_t dspchain_size(const dspchain_cfg_t *cfg, size_t *bytes);
/* All-or-nothing; arena must be 8-byte aligned; *used == size. */
dspchain_err_t dspchain_build(const dspchain_cfg_t *cfg, void *arena,
                              size_t arena_bytes, dspchain_t **out,
                              size_t *used);
uint32_t dspchain_slot_mask(const dspchain_t *c);
size_t dspchain_section_count(const dspchain_t *c);

/* RT. n_frames 1..DSPCHAIN_BLOCK_FRAMES. in[] indexed by input channel,
 * out[] indexed by slot; out[] of unconfigured slots is untouched. */
dspchain_err_t dspchain_process(dspchain_t *c,
                                const float *const in[DSPCHAIN_MAX_INPUTS],
                                float *const out[DSPCHAIN_NUM_SLOTS],
                                size_t n_frames);

/*
 * Block-level protection hook: called once per block after the chain of all
 * configured slots is complete, so it sees every configured slot's
 * pre-protection signal (needed for link-group minimum gain). In place,
 * gain-only.
 */
typedef void (*dspengine_protect_fn)(void *ctx,
                                     float *const buf[DSPCHAIN_NUM_SLOTS],
                                     uint32_t slot_mask, size_t n_frames);

/* RAMP_UP covers two phases (ADR 0026): PRIME, the hook latency in frames with the system
 * gain held at 0 (every output exactly 0), then the S7 ramp itself. PRIME is not reported
 * separately; it is at most DSPENGINE_PRIME_MAX_FRAMES long. */
typedef enum {
    DSPENGINE_MUTED = 0,
    DSPENGINE_RAMP_UP,
    DSPENGINE_RUN,
    DSPENGINE_RAMP_DOWN,
    DSPENGINE_FAULT
} dspengine_state_t;

#define DSPENGINE_RAMP_UP_FRAMES    1000U
#define DSPENGINE_RAMP_DOWN_FRAMES  1000U
/* Listener volume ramp (V2-07v): about 20.8 ms at 48 kHz, so both directions meet S7
 * (>= 5 ms down, >= 20 ms up). */
#define DSPENGINE_VOL_RAMP_FRAMES   1000U
/* Upper bound of a hook latency (100 ms at 48 kHz); dspprot needs
 * XOVER_LIMITER_LOOKAHEAD_SAMPLES (576). */
#define DSPENGINE_PRIME_MAX_FRAMES  4800U

/* Listener EQ (V2-07c, ADR 0037): one cascade on input channels 0 (L) and 1 (R) before the chain,
 * designed on core 0 by usereq. */
#define DSPENGINE_EQ_SECTIONS       11U
#define DSPENGINE_EQ_CHANNELS       2U
/* Crossfade of an EQ change from the old to the new cascade, per sample, about 20.8 ms at 48 kHz
 * (S7). */
#define DSPENGINE_EQ_FADE_FRAMES    1000U
#define DSPENGINE_EQ_SUB_MAX_LIN    1.4125376f  /* +3 dB, Q29 */

typedef struct {
    dsp_sos_t sos[DSPENGINE_EQ_SECTIONS]; /* each stable; identity is b0 = 1, the rest 0 */
    float prevol;      /* (0, 1]: pre-volume, every slot */
    float sub_lin;     /* [0, DSPENGINE_EQ_SUB_MAX_LIN]: Sub level on sub_mask; prevol * sub_lin <= 1 */
    uint32_t sub_mask; /* slots that get sub_lin, bits < DSPCHAIN_NUM_SLOTS */
} dspengine_eq_t;

/* Fields are private. One engine instance serves all six slots so that mute,
 * ramp and fault act on both lanes in the same block. */
typedef struct dspengine {
    _Atomic(const dspchain_t *) pending;
    _Atomic(const dspchain_t *) retired;
    _Atomic(const dspchain_t *) active;
    _Atomic(uint32_t) stop_req;
    _Atomic(uint32_t) state;
    _Atomic(uint32_t) fault_count;
    _Atomic(uint32_t) block_count;
    _Atomic(uint32_t) blocked_count;
    dsp_gain_t sys[DSPCHAIN_NUM_SLOTS];
    float ceiling_lin[DSPCHAIN_NUM_SLOTS];
    _Atomic(uint32_t) vol_bits;   /* requested listener volume, float bits; core 0 writes */
    uint32_t vol_applied;         /* DSP task only: the bits the vol ramps were last aimed at */
    dsp_gain_t vol[DSPCHAIN_NUM_SLOTS];
    dspengine_eq_t eq_mail;       /* core 0 writes it only while eq_req is 0; the DSP task's target */
    _Atomic(uint32_t) eq_req;     /* 1: eq_mail holds a request that is not fully applied yet */
    /* DSP task only from here to the hook: the listener EQ (ADR 0037) */
    dsp_sos_t eq_cur[DSPENGINE_EQ_SECTIONS];
    dsp_state_t eq_st[DSPENGINE_EQ_CHANNELS][DSPENGINE_EQ_SECTIONS];
    dsp_state_t eq_st_to[DSPENGINE_EQ_CHANNELS][DSPENGINE_EQ_SECTIONS];
    float eq_buf[DSPENGINE_EQ_CHANNELS][DSPCHAIN_BLOCK_FRAMES];
    float eq_buf_to[DSPCHAIN_BLOCK_FRAMES];
    uint32_t eq_phase;            /* idle, waiting for the volume ramps, or crossfading */
    uint32_t eq_fade_done;        /* frames of the crossfade done */
    bool eq_flat;                 /* eq_cur is all identity: the filter pass is skipped */
    float eq_prevol;              /* applied in the volume targets */
    float eq_sub_lin;
    uint32_t eq_sub_mask;
    dspengine_protect_fn hook;
    void *hook_ctx;
    uint32_t protected_mask;
    uint32_t prime_frames;  /* hook latency, set by dspengine_set_protect */
    uint32_t prime_left;    /* DSP task only: frames of PRIME still to run */
} dspengine_t;

/* Core 0 */
void dspengine_init(dspengine_t *e);
/* latency_frames: the hook's audio delay in frames (dspprot: XOVER_LIMITER_LOOKAHEAD_SAMPLES).
 * Before every RAMP_UP the engine runs the new chain and the hook for at least this many
 * frames with all outputs at exactly 0 (PRIME, ADR 0026), so the ramp never starts on
 * stale or missing hook history. E_PARAM: fn NULL, covered_mask 0 or with bits >=
 * DSPCHAIN_NUM_SLOTS, a covered slot's ceiling not in (0, 1], or latency_frames >
 * DSPENGINE_PRIME_MAX_FRAMES. E_STATE unless MUTED. */
dspchain_err_t dspengine_set_protect(dspengine_t *e, dspengine_protect_fn fn,
                                     void *ctx, uint32_t covered_mask,
                                     const float ceiling_lin[DSPCHAIN_NUM_SLOTS],
                                     uint32_t latency_frames);
/* E_PARAM NULL; E_PROTECT if the chain's slot mask is not covered; E_BUSY if
 * a request is pending or the engine is in FAULT. Acted on at block end. */
dspchain_err_t dspengine_request_activate(dspengine_t *e,
                                          const dspchain_t *next);
/* E_STATE if MUTED/FAULT. During PRIME the stop is immediate (MUTED at the end of the
 * block) once the retired slot is free; until then the engine stays in PRIME, silent. */
dspchain_err_t dspengine_request_stop(dspengine_t *e);
/* Listener volume (V2-07v, ADR 0028 decision 5): a linear gain in [0, 1], attenuation only,
 * applied to every slot right after the chain and before the protection hook and ceiling, so
 * protection still runs last (S5). Any state; dspengine_init sets 1. The DSP task ramps to it
 * over DSPENGINE_VOL_RAMP_FRAMES from wherever the gain is (S7). E_PARAM: e NULL, lin NaN or
 * outside [0, 1]. */
dspchain_err_t dspengine_set_volume(dspengine_t *e, float lin);
/* Listener EQ (V2-07c, ADR 0037). Any state; dspengine_init sets identity sections, prevol 1,
 * sub_lin 1 and sub_mask 0. The DSP task takes the request at a block start when no EQ change is in
 * progress. In MUTED and FAULT it applies at once. Otherwise it runs in this order, so the level is
 * never above the flat level at either end of the change:
 * - if the new prevol is lower, the per-slot volume ramps go first (DSPENGINE_VOL_RAMP_FRAMES), then
 *   the old cascade crossfades to the new one (DSPENGINE_EQ_FADE_FRAMES, per sample, the new cascade
 *   starting from the old one's state);
 * - otherwise the crossfade goes first, then the volume ramps.
 * A crossfade is a sum of the two responses weighted (1 - t) and t, so its level is never above the
 * larger of the two.
 * The per-slot volume target is vol * prevol * (slot in sub_mask ? sub_lin : 1), clamped to [0, 1].
 * Applied before the chain and the hook, so protection still runs last (S5).
 * E_PARAM: NULL, prevol not in (0, 1], sub_lin not in [0, DSPENGINE_EQ_SUB_MAX_LIN],
 * prevol * sub_lin > 1, sub_mask bits >= DSPCHAIN_NUM_SLOTS, or a section not finite or not stable.
 * E_BUSY: the previous request is not taken yet, or a change is still in progress. */
dspchain_err_t dspengine_set_eq(dspengine_t *e, const dspengine_eq_t *eq);
const dspchain_t *dspengine_take_retired(dspengine_t *e); /* atomic exchange */
dspchain_err_t dspengine_clear_fault(dspengine_t *e);    /* E_STATE unless FAULT */
dspengine_state_t dspengine_state(const dspengine_t *e);
uint32_t dspengine_fault_count(const dspengine_t *e);
uint32_t dspengine_block_count(const dspengine_t *e);
uint32_t dspengine_blocked_count(const dspengine_t *e);

/* RT, once per block, DSP task only. */
void dspengine_process(dspengine_t *e,
                       const float *const in[DSPCHAIN_MAX_INPUTS],
                       float *const out[DSPCHAIN_NUM_SLOTS],
                       size_t n_frames);
/* RT. x >= 1.0f -> INT32_MAX; x <= -1.0f -> INT32_MIN; else truncating
 * (int32_t)(x * 2147483648.0f). */
void dspengine_float_to_i32(const float *in, int32_t *out, size_t n);

#endif /* DSPCHAIN_H */
