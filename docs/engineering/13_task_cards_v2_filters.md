# V2 task cards: filter types (Q3, ADR 0036)

The maintainer answered Q3 on 2026-12-04: add shelf Q and a Linkwitz transform, keep FIR out of
v1, and document LR4 as two stacked second-order sections instead of adding a macro type.

## V2-15 FILTER-LT: Linkwitz transform and shelf Q
- **Opus, ADR 0036. Branch `task/V2-15-filter-lt-shelfq`.**
- **Read only:** ADR 0019 (chain contract), ADR 0016 (EQ float32 limit), ADR 0017 (static peak-gain cap); `dspblocks.c` (RBJ designs); `dsp_sos_rt.c` (how the split denominator is used).
- **Create / change:**
  - filter type `lt` with the extra fields `fp_hz` and `qp` (target), where `f_hz` and `q` are the box resonance f0 and Q0; the extra fields are required for `lt` and rejected on every other type;
  - `lt` is allowed in `pre` and output filter lists, never in protection weighting;
  - `lshelf`/`hshelf` use `q` (RBJ shelf with Q; 0.7071 gives the old shape);
  - `dspchain_filter_t` gains `fp_hz` and `qp`; `dspblocks` gains `dsp_design_shelf_q`;
  - schema, config parser, protection oracle, config template and example configs follow;
  - the schema, template and examples state that LR4 is two cascaded `lp2`/`hp2` sections at Q 0.7071 (LR8: four sections; Butterworth orders use the Butterworth Q list).
- **Tests (host):**
  - `lt` coefficients against an analytic bilinear reference (per-polynomial prewarp) over 20 Hz to 20 kHz, and the float32 response inside the ADR 0016 limit (0.26 dB);
  - `lt` DC gain (k0/kp)^2 and unity at Nyquist; with fp = f0 and qp = q0 the section is unity;
  - shelf with q against the analytic RBJ shelf; at q = 0.7071 it matches the old fixed shelf;
  - SciPy golden for both in `tools/test_protection_oracle.py` (`bilinear_zpk`);
  - S6: an `lt` boost over the +18 dB static cap is rejected, `lt` in protection weighting is rejected, `fp_hz`/`qp` out of range or on another type are rejected.
- **Docs:** api.md, ADR 0036, gen_config_template.py comments; LT needs a subsonic high-pass below fp (the boost grows toward DC).
- **Rules:** S5, S6, R1, R3, R4, C2, C5, C7, V1, V2.
