# ADR 0021: dspprot, the output protection DSP (detectors, thermal stages, limiter, link-min)
- Status: proposed
- Date: 2026-12-03
- Task: PROT-DSP

## Context
ADR 0014 section 3 fixes the protection signal path and the reference limiter (lookahead L = 12 ms = 576 samples, attack A = 2 ms = 96 samples, configurable release, final ceiling clamp) and section 2 the per-output record (`weighting`, `peak_threshold_dbfs`, `hold_ms`, `thermal[1..2]`, `release_ms`, `ceiling_dbfs`, optional `links`). ADR 0019 gives one block-level hook, `dspengine_protect_fn(ctx, buf[6], slot_mask, n_frames)`, in place and gain-only, so a link group can take the minimum gain of its members. On 2026-12-03 the maintainer confirmed the trust boundary of ADR 0014 section 1 for this card: the ESP implements generic blocks driven only by abstract designer-exported parameters (weighting filters and peak threshold model Xmax, RMS stages model thermal limits, the ceiling models clipping); nothing speaker-specific is in firmware. A new public header is needed (C5).

## Decision
New component `firmware/components/dspprot` (`REQUIRES dspblocks dspchain`, no ESP-IDF includes): `include/dspprot.h`, `include/dspprot_cfg.h`, `dspprot_build.c` and `dspprot_cfg.c` (core 0, double allowed), `dspprot_rt.c` (DSP task, scanned by `tools/check.py`), private `dspprot_internal.h`. No change to `dspblocks` or to the `dspchain` API.

### Constants (`dspprot.h`, defined once)
`XOVER_LIMITER_LOOKAHEAD_SAMPLES 576U`, `XOVER_LIMITER_ATTACK_SAMPLES 96U` (ADR 0014), `DSPPROT_HOLD_MIN_SAMPLES` = L - A + 1 = 481, `DSPPROT_HOLD_BUCKETS 8U`, `DSPPROT_RMS_DECIM 64U`, `DSPPROT_RELEASE_SNAP 1e-6f`, and the schema ranges (dBFS [-120, 0], hold [0, 100] ms, release [20, 5000] ms, tau [100, 60000] ms).

### Types and API
`dspprot_out_cfg_t` mirrors one schema `protectedOutput` joined to its slot: `slot`, `n_weighting` and `weighting[4]` (`dspchain_filter_t`, designed with `dspchain_design_filter`), `peak_threshold_dbfs`, `hold_ms`, `n_thermal` and `thermal[2]` (`rms_threshold_dbfs`, `rms_tau_ms`), `release_ms`, `ceiling_dbfs`. `peak_gain_cap_db` is a static check (PROT-STATIC) and is not carried. `dspprot_link_t {n, slots[6]}`, `dspprot_cfg_t {n_outputs, out[6], n_links, links[4]}`. Links name slots, not ids; `dspprot_cfg_from_json` maps JSON ids to slots.

Core 0: `dspprot_size(cfg, &bytes)`, `dspprot_size_max()`, `dspprot_build(cfg, arena, bytes, &p, &used)` (all-or-nothing, 8-byte aligned caller arena untouched on failure, `used == size`), `dspprot_slot_mask(p)`, `dspprot_ceilings(p, ceil[6])` (covered slots linear, others 1.0f; feeds `dspengine_set_protect`), `dspprot_reset(p)` (only while the hook cannot run). RT: `dspprot_process`, which is a `dspengine_protect_fn` with ctx = `dspprot_t *`. Error enum `dspprot_err_t`: `OK`, `E_PARAM` (NULL, counts, duplicate/unknown slot, bad link, misaligned arena), `E_RANGE` (any number out of range or non-finite, thermal tau not strictly increasing, weighting filter range), `E_UNSTABLE`, `E_NOMEM`.

### Algorithm (normative model: `tools/protection_dsp_ref.py`)
Per covered slot and sample, on the undelayed post-chain signal x:
1. weighting biquads on a detector copy (empty list = flat); `a = |w|`;
2. peak hold: maximum over 8 completed buckets of B = ceil(H/8) samples plus the current bucket, H = max(round(hold_ms fs), L - A + 1); window K B + 1 .. (K+1) B samples, never shorter than H; `r_peak = 1` if held <= T else `T / held`;
3. thermal: mean of x^2 over 64 samples, then per stage `ms += c (mean - ms)`, `c = 1 - exp(-64 / (tau fs))`; `r_th` = min over stages of `T_rms / sqrt(ms)` where `ms > T_rms^2`, else 1 (square root by Newton iteration, no libm in RT); a non-finite mean gives `r_th = 0` for that period and leaves `ms` unchanged;
4. `r = clamp(min(r_peak, r_th), 0, 1)` (NaN maps to 0);
5. minimum of r over the last A samples (monotonic queue), moving average of that over A samples (exact integer Q24 sum, no drift);
6. release: instant decrease, rise by one pole `a = 1 - exp(-1 / (release fs))`, end exactly at the target once the gap is at most 1e-6. The recursion runs on the depth `e = 1 - g`;
7. link groups: per sample every processed member takes the group minimum gain;
8. `y[n] = clamp(x[n - L] g[n], -ceiling, +ceiling)`.
Thermal reduction enters the same gain computer as the peak path (it shares attack smoothing and release). Memory: 25584 bytes for 6 slots on the host (x86-64 gcc; dominated by 576 floats of delay per slot), in the caller arena (R3).

### JSON conversion (`dspprot_cfg.h`, core 0)
`dspprot_cfg_from_json(json, len, &cfg)` first runs `dspchain_cfg_parse` (ADR 0020), so only bodies the schema and chain rules accept get through, then joins every `protection.outputs[]` record to its output by `id` (taking that output's `slot`) and turns `links` ids into slots. It checks the protection and link rules of `tools/check.py` that give `E_PROTECT` (unique protection ids, ids equal to the output ids exactly, link ids known and used once, thermal tau strictly increasing). A body without `protection` returns `E_UNPROVISIONED` and the outputs stay muted (S2). The static peak-gain cap (ADR 0017) stays with PROT-STATIC. Errors: `dspprot_cfg_err_t` {`OK`, `E_PARAM`, `E_SCHEMA`, `E_RESOURCE`, `E_UNPROVISIONED`, `E_PROTECT`}, `dspprot_cfg_err_str`. Uses the pinned cJSON and the heap during the call (core 0 only, like ADR 0020).

### Decisions beyond ADR 0014 (maintainer to confirm, docs/questions.md Q16 to Q18)
- **Minimum hold L - A + 1.** ADR 0014's algorithm takes the minimum of r over the last A samples only. With a configured hold shorter than L - A the gain starts releasing while the last 10 ms of a burst are still in the delay line, so they pass partly unattenuated (reference model, flat weighting, 200 Hz burst 0.8 against a -6 dBFS threshold, hold 5 ms: 0.524 peak against 0.501 allowed, +0.4 dB). Holding at least L - A + 1 samples keeps every delayed sample under the gain it caused; with flat weighting the output never exceeds the threshold (host test, max 0.501187265 against 0.501187234, float rounding). It only adds attenuation.
- **Release on the depth.** In float32 `g += a (1 - g)` stalls when `a (1 - g)` is below half an ulp of 1, about 0.7 % short of unity for a 5 s release, so the gain never returns to 1. The depth form is the same recursion in exact arithmetic and reaches exactly 1 (host test `long_release_reaches_unity`).
- **Thermal through the common gain computer.** ADR 0014 says thermal has no separate release; here it shares the peak path's release. It can only hold attenuation longer.
- **Bucketed hold.** An exact sliding maximum over up to 4800 samples is too costly per sample; the bucketed hold is never shorter than the configured hold and at most 1/8 longer.

## Alternatives considered
- Per-slot hook (rejected in ADR 0019: links need all slots at once).
- Float running sum for the moving average (drifts over hours; Q24 integer sum is exact).
- Recomputing the attack minimum naively (96 compares per sample per slot; the monotonic queue is amortised O(1)).
- Literal ADR 0014 algorithm without the minimum hold (tail overshoot above, rejected as unsafe).

## Consequences
- Every covered output is delayed by 12 ms; relative alignment is unchanged.
- The weighting runs in float32: with an lp2 at 50 Hz the output differs from the float64 model by up to 4.6e-5 of full scale (the float32 emulation of `dsp_sos_process` in the model reproduces 4.618e-5), so the golden tolerance is 1e-4 absolute.
- R5: the RT cost is not measured on target yet; `docs/design.md` section 8 records a budget to be checked by the timing assertions (T40/bench). All behaviour is HOST-VERIFIED only; no HW result exists.
- The P1 comparison of an uploaded protection block with the committed one (ADR 0014 section 6) is not part of this ADR; it can compare two `dspprot_cfg_t` values field by field (CFG-LIFECYCLE).
