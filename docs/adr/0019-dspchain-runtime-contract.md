# ADR 0019: dspchain runtime contract (filter expansion, chain builder, RT processor, engine)
- Status: accepted
- Date: 2026-12-02
- Task: CHAIN-RT

## Context
`03_task_catalog.md` ("Chain runtime contract") says the chain-per-output executor, its memory ownership and the DSP-task processing contract need their own reviewed contract. ADR 0012 chose chain-per-output but its block JSON shapes are superseded by `configs/schema.json` (parametric `filters[]`: `lp1 hp1 lp2 hp2 peq lshelf hshelf ap1 ap2 notch`; per output `gain_db`, `polarity`, `delay_samples`). No C filter expansion exists. `dspblocks.h` (frozen) has `dsp_design_peq/shelf/allpass/notch` and a Butterworth-only `dsp_design_xo`; it has no `lp2/hp2` with arbitrary Q and no first-order allpass. `tools/protection_oracle.py` is the numerical reference for the filter formulas.

## Decision
New component `firmware/components/dspchain` (no ESP-IDF includes, host-testable, `REQUIRES dspblocks`). Files: `include/dspchain.h`, `dspchain_design.c` and `dspchain_build.c` (core 0, double allowed), `dspchain_rt.c` and `dspengine_rt.c` (real-time, scanned by `tools/check.py`).

### Constants
`DSPCHAIN_FS_HZ 48000U`, `DSPCHAIN_BLOCK_FRAMES 64U` (max frames per call), `DSPCHAIN_MAX_INPUTS 6U`, `DSPCHAIN_NUM_SLOTS 6U` (lane 0 slots 0-3, lane 1 slots 4-5; ADR 0018), `DSPCHAIN_MAX_OUTPUTS 6U`, `DSPCHAIN_MAX_MIX 8U`, `DSPCHAIN_MAX_FILTERS 16U` per list, `DSPCHAIN_MAX_SECTIONS 96U` (pre plus output filters; one filter is exactly one section). `DSPENGINE_RAMP_UP_FRAMES 1000U`, `DSPENGINE_RAMP_DOWN_FRAMES 1000U` (1.0 / 0.001 step; S7 minima 960 up and 240 down; a host test asserts equality with `dsp_s7_ramp_frames`).

### Types (core 0)
```c
typedef enum { DSPCHAIN_OK=0, DSPCHAIN_E_PARAM, DSPCHAIN_E_RANGE, DSPCHAIN_E_UNSTABLE,
               DSPCHAIN_E_RESOURCE, DSPCHAIN_E_NOMEM, DSPCHAIN_E_STATE,
               DSPCHAIN_E_PROTECT, DSPCHAIN_E_BUSY } dspchain_err_t;
typedef enum { DSPCHAIN_F_LP1=0, DSPCHAIN_F_HP1, DSPCHAIN_F_LP2, DSPCHAIN_F_HP2, DSPCHAIN_F_PEQ,
               DSPCHAIN_F_LSHELF, DSPCHAIN_F_HSHELF, DSPCHAIN_F_AP1, DSPCHAIN_F_AP2,
               DSPCHAIN_F_NOTCH } dspchain_ftype_t;
typedef struct { dspchain_ftype_t type; double f_hz, q, gain_db; } dspchain_filter_t;
typedef struct { uint8_t channel; uint8_t n; dspchain_filter_t f[16]; } dspchain_pre_t;
typedef struct { uint8_t channel; double weight; } dspchain_mix_t;
typedef struct { uint8_t slot; uint8_t n_in; dspchain_mix_t in[8];
                 uint8_t n_filters; dspchain_filter_t filters[16];
                 double gain_db; int8_t polarity; uint16_t delay_samples; } dspchain_out_cfg_t;
typedef struct { uint8_t n_inputs; uint8_t inputs[6]; uint8_t n_pre; dspchain_pre_t pre[6];
                 uint8_t n_outputs; dspchain_out_cfg_t out[6]; } dspchain_cfg_t;
```
Channel index: L0 R1 C2 LFE3 SL4 SR5. The config struct carries no protection data.

### API
Core 0: `dspchain_design_filter(const dspchain_filter_t*, dsp_sos_t*)`, `dspchain_size(cfg, size_t *bytes)`, `dspchain_build(cfg, arena, arena_bytes, dspchain_t **out, size_t *used)`, `dspchain_slot_mask(c)`, `dspchain_section_count(c)`.
RT: `dspchain_process(dspchain_t*, const float *const in[6], float *const out[6], size_t n_frames)`.
Engine (public struct `dspengine_t`, private fields, `<stdatomic.h>`): `dspengine_init`, `dspengine_set_protect`, `dspengine_request_activate`, `dspengine_request_stop`, `dspengine_take_retired`, `dspengine_clear_fault`, `dspengine_state`, `dspengine_fault_count`, `dspengine_block_count`, `dspengine_blocked_count`, RT `dspengine_process(e, in[6], out[6], n_frames)`, RT `dspengine_float_to_i32(in, out, n)` (x>=1.0f gives INT32_MAX, x<=-1.0f gives INT32_MIN, else truncating `(int32_t)(x*2147483648.0f)`).

Protection hook: ONE block-level callback so that linked outputs can share a limiter gain (ADR 0014 link groups):
```c
typedef void (*dspengine_protect_fn)(void *ctx, float *const buf[DSPCHAIN_NUM_SLOTS],
                                     uint32_t slot_mask, size_t n_frames); /* in place, gain-only */
dspchain_err_t dspengine_set_protect(dspengine_t*, dspengine_protect_fn fn, void *ctx,
                                     uint32_t covered_mask, const float ceiling_lin[DSPCHAIN_NUM_SLOTS]);
```
`set_protect`: E_PARAM if fn NULL, `covered_mask` 0 or with bits >= 6, or a covered slot's ceiling not in (0,1]; E_STATE unless the engine is MUTED. `covered_mask` becomes the protected mask. The hook runs once per block, after the chain for all slots is complete, so it sees every configured slot's pre-protection signal. This ADR defines no limiter or detector (Step 4 stays gated by ADR 0014).

### Filter expansion (`dspchain_design_filter`, fs 48000)
Validate first: f finite in [20, 21600) (upper bound excluded), q finite in [0.1, 20], gain_db finite in [-24, 12], gain_db exactly 0 unless PEQ/LSHELF/HSHELF; else E_RANGE (NULL gives E_PARAM). PEQ, LSHELF, HSHELF, AP2, NOTCH call the matching `dsp_design_*`. New formulas, K = tan(pi f / fs):
- LP2: n = 1 + K/q + K^2; b0 = K^2/n; b1 = 2 b0; b2 = b0; a1 = 2(K^2-1)/n; a2 = (1 - K/q + K^2)/n. HP2: b0 = 1/n; b1 = -2 b0; b2 = b0; same a1, a2.
- LP1: n = 1+K; b0 = b1 = K/n; b2 = 0; a1 = (K-1)/n; a2 = 0. HP1: b0 = 1/n; b1 = -1/n; b2 = 0; same a.
- LP1, HP1, LP2, HP2 split the denominator: `a1f=(float)a1; da1=(float)(a1-(double)a1f)`, same for a2 (matches the hi/lo convention of `tools/protection_oracle.py`).
- AP1: a = (K-1)/(K+1); b0 = a; b1 = 1; b2 = 0; a1 = a; a2 = 0; da1 = da2 = 0.
Every result passes `dsp_check_stable`, failure gives E_UNSTABLE.

### Build rules
All-or-nothing; the arena is untouched on failure. Structural violations (NULL, counts out of 1..6, duplicate or undeclared channel, duplicate slot, slot >= 6, arena not 8-byte aligned) return E_PARAM. Numeric violations (weight not finite, zero or above 4 in magnitude; polarity not +1/-1; `gain_db` outside [-60, 12]; delay above 960; filter ranges) return E_RANGE. More than 96 filters across pre and outputs returns E_RESOURCE. Arena too small returns E_NOMEM. `dspchain_size` equals the `used` value of `dspchain_build`. All state is zeroed and lives in the caller arena (no heap).

### Fixed stage order per output
mix (`dsp_mix_process`, float weights) -> filters (`dsp_sos_process`) -> trim (one `dsp_gain_t`, constant `polarity * dsp_db_to_linear(gain_db)`, no ramp) -> delay (`dsp_delay_t`, capacity equals `delay_samples`, omitted when 0). Pre-chains run per input channel before the mix; an input without a pre-chain is read directly. Outputs have independent state. Input buffers are never written.

### Engine state machine (block boundaries only)
States MUTED, RAMP_UP, RUN, RAMP_DOWN, FAULT. One `dsp_gain_t` per slot in lockstep. MUTED: all six outputs exactly 0; a pending chain whose slot mask is not covered by `protected_mask` is rejected (blocked count +1, chain handed back through `take_retired`), otherwise activated with a 0 to 1 ramp over 1000 frames. RUN: a stop request or a pending chain starts a 1 to 0 ramp over 1000 frames; at its end the old chain is retired and either the engine goes MUTED (stop) or the new chain starts its ramp up. Per block: chain, hook, NaN/Inf check on configured slots, clamp to the per-slot ceiling by compare/select, then the system ramp. Output order is protection, clamp, ramp/mute (ADR 0014).

### Fault
A NaN or Inf in any configured slot after the hook zeroes ALL six outputs of that block, forces every system gain to 0, increments the fault count and latches FAULT until `dspengine_clear_fault` (then MUTED). This is an immediate step, not a ramp, because corrupt samples must not reach the DAC (R6); it is the one deviation from S7 and is question Q3.

## Alternatives considered
- Add `lp2/hp2/ap1` designs to `dspblocks.h`: rejected, frozen API and a C5 change with a wider blast radius.
- Per-slot protection hooks: rejected, they cannot compute a group minimum gain for linked outputs.
- Ramp to zero on NaN: rejected, the corrupt block cannot be passed through a gain ramp.
- Heap allocation for chains: rejected (R1, no heap in the signal path); the caller owns the arena.

## Consequences (include measured data when changing a gate)
- Worst-case delay memory is 6 x 960 floats = 23 KB; the chain arena stays below 64 KB for the 96-section cap. Must live in internal SRAM (R3). The 96-section total is not yet re-derived for this runtime: WCET of a worst-case chain at 64 frames against the 1.333 ms deadline is UNMEASURED (HW).
- `dspchain_cfg_t` is about 3 KB of core 0 stack or static storage; it is not RT data.
- Filter formulas are checked against analytic magnitude and phase on the host, not against hardware.

## Open questions for the maintainer (answer before accepting)
- Q1: fixed stage order mix, filters, gain x polarity, delay (the schema does not fix an order).
- Q2: slot to lane map: slots 0-3 on lane 0 (DAC0 L/R, DAC1 L/R), slots 4-5 on lane 1 (DAC2 L/R). Confirm against `board_config.h` and ADR 0018.
- Q3: immediate mute step on NaN/Inf (deviation from S7).
- Q4: `tools/check.py` counts detector weighting filters in the 96 budget. The builder counts chain filters only; PROT-STATIC must enforce the combined bound.
- Q5: `DSPCHAIN_NUM_SLOTS` as a constant 6 in the public header instead of derived from `board_config.h` (the component must stay host-testable and cannot include it).

## Maintainer decision (2026-12-05)
Q1 to Q5 accepted.
- Q1: the stage order is fixed in firmware; the JSON orders only the filters within a list.
- Q2: slot map as confirmed by ADR 0023 D3.
- Q3: all outputs mute at once on NaN or Inf. At application level the fault stays latched until
  reboot (ADR 0023); there is no automatic unmute.
- Q4: the 96 budget includes detector weighting filters; the configuration parser and
  `tools/check.py` enforce the combined count.
- Q5: six slots as a constant in the public header.

This accepts the design. It is not a hardware verification; timing and behaviour on the board keep
their own labels.
