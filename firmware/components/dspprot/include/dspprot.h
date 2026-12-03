#ifndef DSPPROT_H
#define DSPPROT_H

/*
 * dspprot public contract (ADR 0021): output protection DSP of ADR 0014
 * section 3. No ESP-IDF includes.
 *
 * The parameters are abstract, designer-exported values (dBFS thresholds,
 * millisecond times, detector weighting filters). Nothing here knows about a
 * driver, an amplifier or a supply (ADR 0014 section 1). How a designer derives
 * them: docs/protection-parameters.md.
 *
 * Core 0 (dspprot_build.c, double allowed): size, build, reset, ceilings.
 * RT (dspprot_rt.c, float only, DSP task): dspprot_process, which has the
 * signature of dspengine_protect_fn and is installed with
 * dspengine_set_protect(e, dspprot_process, prot, dspprot_slot_mask(prot), ceil,
 *                       XOVER_LIMITER_LOOKAHEAD_SAMPLES)  (the engine primes the lookahead, ADR 0026).
 *
 * Per covered slot and sample (normative reference: tools/protection_dsp_ref.py):
 *   detector copy -> weighting biquads -> |w| -> peak hold -> r_peak = min(1, T/held)
 *   unweighted x^2 -> 1..2 one-pole mean-square stages  -> r_th = min(1, T_rms/rms)
 *   r = min(r_peak, r_th) -> minimum over ATTACK samples -> moving average over
 *   ATTACK samples -> one-pole release (instant attack) -> g
 *   link groups: each member takes the group minimum of g
 *   y[n] = clamp(x[n - LOOKAHEAD] * g[n], -ceiling, +ceiling)
 * The audio latency is XOVER_LIMITER_LOOKAHEAD_SAMPLES on every covered slot.
 */

#include <stddef.h>
#include <stdint.h>

#include "dspchain.h"

/* ADR 0014 section 3: fixed lookahead 12 ms and attack 2 ms at 48 kHz.
 * Compile-time only, never JSON fields; every test derives from these. */
#define XOVER_LIMITER_LOOKAHEAD_SAMPLES 576U
#define XOVER_LIMITER_ATTACK_SAMPLES    96U

/* The peak hold is at least LOOKAHEAD - ATTACK + 1 samples so that every
 * sample still in the delay line stays under the gain it caused (ADR 0021). */
#define DSPPROT_HOLD_MIN_SAMPLES \
    (XOVER_LIMITER_LOOKAHEAD_SAMPLES - XOVER_LIMITER_ATTACK_SAMPLES + 1U)
/* Peak hold = sliding maximum over this many completed buckets plus the
 * current one; bucket = ceil(hold / DSPPROT_HOLD_BUCKETS) samples. */
#define DSPPROT_HOLD_BUCKETS            8U
/* Thermal stages update once per this many samples from the mean of x^2. */
#define DSPPROT_RMS_DECIM               64U
/* Release ends exactly at the target once the gap is at most this. */
#define DSPPROT_RELEASE_SNAP            (1e-6f)

#define DSPPROT_MAX_WEIGHTING           4U   /* schema weighting maxItems */
#define DSPPROT_MAX_THERMAL             2U   /* schema thermal maxItems */
#define DSPPROT_MAX_LINKS               4U   /* schema links maxItems */

/* Ranges (configs/schema.json protectedOutput and thermalStage). */
#define DSPPROT_DBFS_MIN                (-120.0)
#define DSPPROT_DBFS_MAX                (0.0)
#define DSPPROT_HOLD_MS_MAX             (100.0)
#define DSPPROT_RELEASE_MS_MIN          (20.0)
#define DSPPROT_RELEASE_MS_MAX          (5000.0)
#define DSPPROT_TAU_MS_MIN              (100.0)
#define DSPPROT_TAU_MS_MAX              (60000.0)

typedef enum {
    DSPPROT_OK = 0,
    DSPPROT_E_PARAM,    /* NULL, counts, duplicate or unknown slot, bad link, misaligned arena */
    DSPPROT_E_RANGE,    /* numeric field out of range or not finite, thermal tau not increasing */
    DSPPROT_E_UNSTABLE, /* a weighting filter failed dsp_check_stable */
    DSPPROT_E_NOMEM     /* arena too small */
} dspprot_err_t;

typedef struct {
    double rms_threshold_dbfs; /* [-120, 0]; RMS of samples, full scale 1.0 */
    double rms_tau_ms;         /* [100, 60000]; strictly increasing across stages */
} dspprot_thermal_t;

/* One protectedOutput record of configs/schema.json, joined to its slot.
 * peak_gain_cap_db is a static check (PROT-STATIC) and is not carried here. */
typedef struct {
    uint8_t slot;                 /* 0..DSPCHAIN_NUM_SLOTS-1, unique */
    uint8_t n_weighting;          /* 0..4; 0 is flat peak weighting */
    dspchain_filter_t weighting[DSPPROT_MAX_WEIGHTING];
    double peak_threshold_dbfs;   /* [-120, 0], weighted peak */
    double hold_ms;               /* [0, 100] */
    uint8_t n_thermal;            /* 1..2 */
    dspprot_thermal_t thermal[DSPPROT_MAX_THERMAL];
    double release_ms;            /* [20, 5000] */
    double ceiling_dbfs;          /* [-120, 0] */
} dspprot_out_cfg_t;

typedef struct {
    uint8_t n;                            /* 2..DSPCHAIN_NUM_SLOTS */
    uint8_t slots[DSPCHAIN_NUM_SLOTS];    /* configured slots, each in at most one group */
} dspprot_link_t;

typedef struct {
    uint8_t n_outputs;                    /* 1..DSPCHAIN_MAX_OUTPUTS */
    dspprot_out_cfg_t out[DSPCHAIN_MAX_OUTPUTS];
    uint8_t n_links;                      /* 0..DSPPROT_MAX_LINKS */
    dspprot_link_t links[DSPPROT_MAX_LINKS];
} dspprot_cfg_t;

typedef struct dspprot dspprot_t; /* opaque, lives in the caller arena */

/* Core 0. */
dspprot_err_t dspprot_size(const dspprot_cfg_t *cfg, size_t *bytes);
/* Arena bytes for DSPCHAIN_MAX_OUTPUTS covered slots (the worst case). */
size_t dspprot_size_max(void);
/* All-or-nothing; arena 8-byte aligned and untouched on failure; *used equals
 * dspprot_size. Validates every field, designs the weighting filters with
 * dspchain_design_filter and converts dB / ms to linear / per-sample values. */
dspprot_err_t dspprot_build(const dspprot_cfg_t *cfg, void *arena,
                            size_t arena_bytes, dspprot_t **out, size_t *used);
uint32_t dspprot_slot_mask(const dspprot_t *p);
/* Linear ceiling per covered slot, 1.0f for the others (for dspengine_set_protect). */
dspprot_err_t dspprot_ceilings(const dspprot_t *p,
                               float ceiling_lin[DSPCHAIN_NUM_SLOTS]);
/* Back to the freshly built state (delay lines zero, gain 1). Only while the
 * hook cannot run (engine MUTED or FAULT), e.g. after dspengine_clear_fault. */
dspprot_err_t dspprot_reset(dspprot_t *p);

/* RT, dspengine_protect_fn. ctx is the dspprot_t. Processes the covered slots
 * that are also in slot_mask, in place; other buffers are not touched.
 * n_frames 1..DSPCHAIN_BLOCK_FRAMES, otherwise the covered buffers are zeroed. */
void dspprot_process(void *ctx, float *const buf[DSPCHAIN_NUM_SLOTS],
                     uint32_t slot_mask, size_t n_frames);

#endif /* DSPPROT_H */
