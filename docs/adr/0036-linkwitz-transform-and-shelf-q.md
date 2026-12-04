# ADR 0036: Linkwitz transform filter type and shelf Q

Status: Accepted. The maintainer answered Q3 on 2026-12-04: "Q is cheap add it LT is required /
FIR not required may implement small once if required in future / LR4 stacking is ok no need to
do it but it has to be mentioned in the JSON".

## Context
- Every box in this build is sealed. A Linkwitz transform (LT) is the standard way to move a sealed
  box's resonance (f0, Q0) to a lower, better-damped target (fp, Qp). It needs four numbers, the
  existing filter object has three.
- Shelves were fixed at Q = 1/sqrt(2) (`dsp_design_shelf`), although every config carries `q`.
  All committed configs use q 0.7071 on shelves.
- FIR is out of scope for v1 (AGENTS section 1); the maintainer may want small FIRs later.
- LR4 is already reachable as two `lp2`/`hp2` at Q 0.7071, but nothing told a config author so.

## Decision
1. New filter type `lt`. `f_hz` and `q` are the box f0 and Q0; new fields `fp_hz` and `qp` are the
   target. `fp_hz` and `qp` take the `f_hz` and `q` bounds, are required for `lt` and rejected on
   every other type. `gain_db` stays 0. `lt` is allowed in `pre` and output filter lists, never in
   protection weighting (the detector shape is the designer's, ADR 0014).
2. Design: H(z) = N(z)/D(z), each P(z) = (1 - z^-1)^2 + (k/Q)(1 - z^-2) + k^2 (1 + z^-1)^2 with
   k = tan(pi f / fs) of its own corner (per-polynomial prewarp). Both corners land exactly; the
   gain is 1 at Nyquist and (k0/kp)^2 toward DC. The numerator is stored float32, the
   denominator in the split hi/lo form of lp2/hp2 (`da1`, `da2`). One biquad, no RT change.
3. Shelves use `q`: RBJ shelf with Q (`dsp_design_shelf_q`, 2 sqrt(A) alpha = sqrt(A) sin(w0)/Q).
   q 0.7071 reproduces the old shape (coefficients within 1e-6), so committed configs keep their
   response. `dsp_design_shelf` stays for the golden vectors.
4. No Linkwitz-Riley macro type. The schema prose, the generated config template and
   `configs/example_lr4_lowpass.json` / `configs/example_sealed_lt.json` show LR4 as two stacked
   second-order sections (LR8: four).
5. Public header changes: `dspchain_ftype_t` gains `DSPCHAIN_F_LT` at the end (existing indices,
   and the protection parsers' type tables, are unchanged); `dspchain_filter_t` gains `fp_hz` and
   `qp`; `dspblocks.h` gains `dsp_design_shelf_q`.

## Safety (S5, S6)
- An LT is a bass boost of up to (f0/fp)^2. The ADR 0017 static peak-gain cap evaluates the chain
  through `dspchain_design_filter`, so the boost counts like any PEQ or shelf boost. Tested: a
  100 Hz box pushed to 20 Hz (about +22 dB on the cap grid) is rejected, in C
  (`test_dspprot_static`) and in the oracle and config fixtures (`lt_boost_above_cap.json`).
- `lt` is rejected in protection weighting by the schema, the C parser and the oracle, and the
  protection parsers (`dspprot_cfg.c`, `prot_block.c`) do not know the type at all.
- Config authors must put a subsonic high pass below fp; the template says so. The firmware does
  not enforce it (the static cap is the enforced limit).

## Accuracy
- `lt` float32 response against the analytic bilinear reference: worst 0.022 dB over the V2-15
  cases, inside the ADR 0016 EQ limit of 0.26 dB, which is the gate the tests use.
- Shelf with Q, 30 Hz to 8 kHz, q 0.3 to 2, -24 to +12 dB: worst 0.119 dB, inside the same 0.26 dB limit.
- SciPy golden: `scipy.signal.bilinear_zpk` (lt) and `scipy.signal.bilinear` (shelf) in
  `tools/test_protection_oracle.py`.

## Consequences
- Example values in the template and `configs/example_sealed_lt.json` are placeholders; the real
  box f0/Q0 are measurements (Q35, S1).
- `tools/test_protection_oracle.py` keeps example outputs within their mix and gain ceiling; an
  output with an `lt` is allowed only the LT's designed DC gain on top.
- FIR stays out; a later ADR is needed for it.
