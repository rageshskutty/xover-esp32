# ADR 0037: listener EQ design and engine stage

Status: Accepted 2026-12-05. It records the maintainer's answers to Q26 to Q29 (docs/questions.md)
as a contract. The filter frequencies and Qs are starting points; listening tests set the final
values without a contract change.

## Context
- The listener EQ (docs/requirements.md "Listener EQ") has eight named characters (Rumble, Punch,
  Body, Boxiness, Mids, Presence, Sibilance, Air), Sub level, and an "Advanced" panel with three
  parametric bands (Q27). Q26: at most 6 dB cut and 3 dB boost, five steps. Q28: plain fixed filters
  first. Q29: Sub level from Off up to +3 dB.
- The requirements say: no setting may make any frequency louder than with the EQ flat at the same
  volume (pre-volume), neighbours must not pile up (+3 dB on the combined curve), changes are
  smooth with no clicks (S7), the work is split between core 0 (design) and core 1 (filtering), and
  protection still runs last (S5).
- ADR 0028 decision 5 put the user EQ in the `pre` stage with seven bands of -12 to +6 dB. Its
  volume amendment (V2-07v) already moved the listener volume into the engine, after the chain.

## Decision
1. **Design on core 0 (`usereq` component, double precision, R4).** Eleven biquads: the eight
   characters in a fixed order, then the three bands. Fixed filters (Q28):

   | Character | Filter | f (Hz) | Q |
   |---|---|---|---|
   | Rumble | low shelf | 40 | 0.7071 |
   | Punch | peak | 60 | 1.0 |
   | Body | peak | 150 | 0.9 |
   | Boxiness | peak | 350 | 1.2 |
   | Mids | peak | 900 | 1.0 |
   | Presence | peak | 2500 | 0.9 |
   | Sibilance | peak | 6500 | 1.5 |
   | Air | high shelf | 10000 | 0.7071 |

   Steps -2..2 map to -6, -3, 0, +1.5, +3 dB. Bands: 20 Hz to 20 kHz, Q 0.5 to 4, -6 to +3 dB in
   0.5 dB steps, off by default. Sub level -3..2 maps to Off, -6, -3, 0, +1.5, +3 dB. A section at
   0 dB is an exact identity (b0 = 1, the rest 0), so a flat EQ costs no filtering. EQ off bypasses
   characters and bands and keeps the Sub level.
2. **Neighbour limit.** The combined curve is evaluated on the protection grid (ADR 0017, 983
   points, 20 Hz to Nyquist) from the float32 coefficients the DSP task runs. If it is above +3 dB
   (plus 0.001 dB for float32 rounding of a lone +3 dB filter), every boost is scaled by the same
   factor, found by bisection (20 steps). Cuts are never scaled.
3. **Pre-volume.** `prevol = -max(0, peak + max(0, sub_db))` dB, the peak taken from the same
   grid, rounded down in float so that `prevol * |H|` and `prevol * sub_lin * |H|` are at or below
   0 dB exactly. Cuts alone never raise it above 0 dB. A Sub boost lowers the whole system by the
   same amount, so the subs reach at most their flat level and the mains go down.
4. **Engine stage (`dspengine_set_eq`, `dspengine_eq_t`).** The DSP task filters input channels 0
   and 1 (L and R) through the eleven sections before the chain, so every output gets the same
   character and the crossover still splits it. The pre-volume and the Sub level (on `sub_mask`
   slots) are folded into the per-slot listener volume ramp:
   `vol * prevol * (sub slot ? sub_lin : 1)`, clamped to [0, 1]. The protection hook and ceiling
   still run after the chain (S5).
5. **Hand-over (R2).** A one-slot mailbox and an atomic flag: core 0 writes the mailbox only while
   the flag is 0 and then sets it; the DSP task takes the request at a block start, uses the
   mailbox itself as the target of the change (no second copy, internal RAM is short) and clears
   the flag only when the change is complete. A second request meanwhile gets `E_BUSY`; the app keeps
   the latest settings and retries (V2-07d).
6. **Change order and smoothing (S7).** A change of the cascade is a per-sample crossfade over
   `DSPENGINE_EQ_FADE_FRAMES` (1000 frames, 20.8 ms) from the old cascade to the new one, which
   starts from the old one's filter state. A crossfade is (1 - t) H_old + t H_new, so its level is
   never above the larger of the two. If the new pre-volume is lower, the volume ramps run first
   (1000 frames) and the crossfade follows; otherwise the crossfade runs first and the volume ramp
   starts at the next block. Neither end of a change is above the flat level. In MUTED and FAULT a
   request applies at once. A change that only moves the Sub level or the pre-volume skips the
   crossfade.
7. **Public header changes (C5).** `dspchain.h` gains `DSPENGINE_EQ_SECTIONS` (11),
   `DSPENGINE_EQ_CHANNELS` (2), `DSPENGINE_EQ_FADE_FRAMES` (1000), `DSPENGINE_EQ_SUB_MAX_LIN`
   (+3 dB), `dspengine_eq_t`, `dspengine_set_eq` and private EQ fields in `dspengine_t`. New
   `usereq.h`.

## Safety (S5, S6)
- Protection is untouched: the EQ runs before the chain, the hook and the ceiling clamp after it,
  and `dspengine_request_activate` still rejects a chain with an unprotected slot
  (`test_dspengine_eq`).
- `dspengine_set_eq` rejects a pre-volume outside (0, 1], a Sub level outside [0, +3 dB], a net
  boost `prevol * sub_lin > 1`, a slot mask outside the six slots and any section that is not
  finite or not stable. It cannot check the EQ peak itself; `usereq` guarantees it and
  `test_usereq` checks it independently on the grid for 300 seeded settings.
- NaN at an EQ channel reaches the chain output and latches FAULT as before (R6); the EQ filter
  state is cleared on the fault.
- The EQ curve is limited on 20 Hz to Nyquist, the same band as the protection cap (ADR 0014 P5).
  Below 20 Hz the EQ is not limited; the protection stage after the chain still is.

## Accuracy
- Each section equals its `dspblocks` designer bit for bit. Peak filters give their gain at their
  centre within 0.001 dB; the 40 Hz shelf at DC within 0.05 dB (float32 poles near z = 1; the
  pre-volume uses the same float coefficients, so it stays exact).
- Magnitude on the grid uses the RBJ form with sin^2(w/2), which keeps its precision at low
  frequencies (the cos w form was 2e-6 dB off at 20 Hz).

## Consequences
- Cost on core 1: 22 biquads per sample with any non-flat setting, 44 during a crossfade, none when
  flat (design.md section 8, UNVERIFIED until measured on the board).
- Cost on core 0: one grid pass per design, up to 22 with the neighbour limit; about 16 KB of
  caller scratch (`usereq_work_t`, may be in PSRAM). Timing UNVERIFIED on the board.
- The EQ acts on input channels 0 and 1 only. A future multichannel input needs its own decision.
- Adaptive shapes and helpers (Q28) come later as their own card; they change only `usereq`.
- V2-07d adds the settings to `/api/user`, NVS and the EQ page, and decides how outputs are marked
  as subs (`sub_mask`).

## Alternatives considered
- **EQ in the config's `pre` stage (ADR 0028 as written).** Needs a chain rebuild and a full swap
  ramp for every slider move; rejected.
- **Per-block coefficient interpolation.** Cheaper, but a 64-frame step of the coefficients gives
  level steps of about -42 dBFS (S7 asks for none above -60 dBFS), and intermediate coefficient
  sets have no bound on their peak. Rejected for the crossfade.
- **Neighbour limit by trimming only the largest boost.** Changes the balance the listener chose;
  a common scale keeps it.
