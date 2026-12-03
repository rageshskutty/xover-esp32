# PROT-DSP: protection detectors, thermal stages, limiter, link-min (ADR 0021)

## Task
- Task card: PROT-DSP in `docs/engineering/07_task_cards_chain_runtime_v1.md`. Unblocked on 2026-12-03 by the maintainer: generic protection blocks driven only by abstract designer-exported JSON parameters (ADR 0014 section 1); the card and `task_state.json` now say so.
- Scope: ADR 0014 section 3 behind the ADR 0019 block-level hook `dspengine_protect_fn`. New component `firmware/components/dspprot`, NumPy reference model and golden vectors, host test, designer guide, ADR 0021. No change to `dspblocks` or the `dspchain` API.

## Summary
- `dspprot.h` (C5, ADR 0021): `dspprot_out_cfg_t` mirrors schema `protectedOutput` (weighting `dspchain_filter_t[4]`, peak threshold, hold, 1-2 thermal stages, release, ceiling), `dspprot_link_t` groups of slots, `dspprot_size/size_max/build/slot_mask/ceilings/reset` (core 0) and `dspprot_process` (RT, a `dspengine_protect_fn`). `XOVER_LIMITER_LOOKAHEAD_SAMPLES` 576 and `XOVER_LIMITER_ATTACK_SAMPLES` 96 are defined once there.
- `dspprot_build.c` (core 0): validation against the schema ranges, filter design with `dspchain_design_filter`, dB/ms to linear/per-sample conversion in double, all-or-nothing arena build.
- `dspprot_rt.c` (RT, float only, no heap/log/locks/libm): weighting biquads on a detector copy, bucketed peak hold, decimated one-pole mean-square stages with a Newton reciprocal square root, attack-window minimum (monotonic queue) and exact Q24 moving average, one-pole release on the attenuation depth, link-group minimum, 576-sample delay line, ceiling clamp.
- `dspprot_cfg.h` / `dspprot_cfg.c` (core 0): `dspprot_cfg_from_json` runs `dspchain_cfg_parse` (ADR 0020), then joins each `protection.outputs[]` record to its output by id (slot) and turns `links` ids into slots; `E_UNPROVISIONED` without a protection block, `E_PROTECT` for the check.py protection/link rules. `host/tests/test_dspprot_cfg.c` checks `configs/example_2way_sub.json` field by field and builds it, a two-filter/two-stage body, the three unprovisioned examples, and all 33 invalid fixtures against their `_expect` code (the two peak-gain-cap fixtures are PROT-STATIC and skipped).
- `tools/protection_dsp_ref.py`: float64 model of the same algorithm; `--write` regenerates `tools/protection_dsp_vectors.json` (6 vectors: sine below threshold, LP2-weighted burst, DC, two-stage RMS long tone, linked pair plus independent slot, impulse hold/release). `tools/test_protection_dsp_ref.py` (11 tests) checks analytic properties, header constants and that the committed vectors reproduce; added to CI.
- `host/tests/test_dspprot.c` (16 groups): validation codes and arena rules, worst-case size, exact identity below threshold, flat weighting never above threshold, never above ceiling, DC and thermal steady state, hold time, release time constant, 5 s release back to exactly unity, link minimum, slot-mask and bad-call behaviour, NaN/Inf then reset, segmentation invariance, engine integration, golden vectors.
- Docs: ADR 0021, `docs/api.md` section 2.2b, `docs/design.md` section 8 budget row, `docs/protection-parameters.md` (designer guide), `docs/questions.md` Q16 to Q18.
- ESP-IDF: `firmware/components/dspprot/CMakeLists.txt` (`REQUIRES dspblocks dspchain`, `PRIV_REQUIRES cjson`), added to the `XOVER_WERROR` list.

## Acceptance criteria and evidence
| Criterion | Evidence | Status |
|---|---|---|
| Tests first | Before the sources existed: `cmake -S host ...` gave `CMake Error at CMakeLists.txt:272 (add_library): Cannot find source file` | HOST-VERIFIED |
| Host suite green | `ctest --test-dir host/build-gcc`: `100% tests passed out of 22` on the rebased branch (MinGW gcc, Ninja, local `-Wno-error=float-conversion` for the MinGW isfinite quirk only) | HOST-VERIFIED |
| Golden vectors within tolerance | see `test_dspprot` output below; worst 4.610e-05 against 1e-4 | HOST-VERIFIED |
| JSON converter | `test_dspprot_cfg`: `33 invalid fixtures, 7 of them E_PROTECT` ... `ALL PASS (0 failed)` | HOST-VERIFIED |
| Reference model tests | `python tools/test_protection_dsp_ref.py`: `Ran 11 tests ... OK` | HOST-VERIFIED |
| `python tools/check.py` | `scanned 5 real-time file(s)` ... `PASS` | HOST-VERIFIED |
| Target build | ESP-IDF 5.5.6 esp32s3 mode none, -Werror: `EXIT 0` (see Evidence) | HOST-VERIFIED (compile only) |
| Arena (R3) | worst case 25584 bytes for 6 slots on the x86-64 host build (target size not printed) | HOST-VERIFIED |
| WCET (R5) | not measured; budget 200 us per block recorded in design.md section 8 | UNVERIFIED |
| Protection on real drivers | none | UNVERIFIED |

## Evidence
`./host/build-gcc/test_dspprot.exe`:
```
PASS constants
PASS build_rejects
  worst-case arena (6 slots): 25584 bytes
PASS size_and_ceilings
PASS below_threshold_exact_delay
  flat weighting: max |y| 0.501187265, threshold 0.501187234
PASS flat_never_exceeds_threshold
PASS never_exceeds_ceiling
PASS dc_steady_state
  thermal: output RMS -14.9709 dBFS, stage-2 threshold -15 dBFS
PASS thermal_steady_state
  hold 0 ms: reduced 620 samples, release ratio 0.367880 (exp(-1) 0.367879)
  hold 20 ms: reduced 1135 samples, release ratio 0.367880 (exp(-1) 0.367879)
PASS hold_and_release
PASS long_release_reaches_unity
PASS link_dc
PASS slot_mask_and_bad_calls
PASS nan_then_reset
PASS segmentation_invariant
PASS engine_hook
  golden sine_below_threshold           max |C - ref| 1.204e-10 (tolerance 1e-04)
  golden sine_burst_above_threshold     max |C - ref| 4.610e-05 (tolerance 1e-04)
  golden dc_above_threshold             max |C - ref| 7.174e-09 (tolerance 1e-04)
  golden rms_long_tone_two_stages       max |C - ref| 1.484e-07 (tolerance 1e-04)
  golden linked_pair_and_independent    max |C - ref| 3.259e-05 (tolerance 1e-04)
  golden impulse_hold_release           max |C - ref| 3.129e-08 (tolerance 1e-04)
PASS golden
ALL PASS (0 failed)
```
Tolerance origin: replacing the float64 biquad of the reference by an emulation of the float32 `dsp_sos_process` recursion moves the `sine_burst_above_threshold` output (lp2 weighting at 50 Hz) by `4.617887210045524e-05`, the same as the C difference; flat-weighting vectors agree to 1e-10..1e-7.

`python tools/check.py`: `[real-time scan] scanned 5 real-time file(s)`, `[todo task ids] scanned 49 firmware source file(s)`, `PASS`.

Target build (ESP-IDF 5.5.6, esp32s3, mode none, `-DXOVER_WERROR=ON`): `EXIT 0`; log shows `Building C object esp-idf/dspprot/CMakeFiles/__idf_dspprot.dir/dspprot_build.c.obj`, `.../dspprot_rt.c.obj`, `.../dspprot_cfg.c.obj`, `xover_esp32.bin binary size 0x30180 bytes`, `Project build complete`. (dspprot is compiled with -Werror; no firmware code calls it yet, so it is not linked into the image.)

## Safety and hard-rule review
- [x] No hardware facts guessed (the designer guide uses symbols and a labelled synthetic example only)
- [x] Outputs remain fail-closed: the engine still mutes until a covering hook is installed; NaN in r maps to zero gain; a bad frame count zeroes covered buffers; non-finite thermal input gives zero thermal gain for that period
- [x] Protection limits are not network-writable through this code (it consumes a validated struct; P1/P3 are CFG-LIFECYCLE/CTRL-API)
- [ ] CODEOWNERS paths: `docs/api.md`, `docs/design.md`, `docs/adr/`, `.github/workflows/ci.yml` changed (docs and one CI step); rejecting tests: `build_rejects` covers every range and structure rule of the record (S6)
- [x] RT rules: `dspprot_rt.c` passes the check.py scan; no heap, logging, locks, double, libm, recursion; loops bounded by 64 frames, 8 buckets, 96 queue entries
- [x] No secrets, no new dependency (cJSON already pinned, used by the host test only)

## Deviations / questions
- **Minimum hold L - A + 1 = 481 samples (ADR 0021, Q16).** ADR 0014's algorithm as written releases while the last 10 ms of a burst are still in the delay line when `hold_ms` < 10 ms (reference model: +0.4 dB over threshold for a 200 Hz burst with 5 ms hold). PROT-DSP enforces the minimum hold; it only adds attenuation.
- **Release runs on the attenuation depth e = 1 - g.** A float32 one-pole on g stalls up to 0.7 % short of unity for a 5 s release; the depth form is the same recursion and returns exactly to 1 (`long_release_reaches_unity`).
- **Thermal shares the gain computer and release (Q17).** ADR 0014 says thermal has no separate release; here it gets the common release (longer attenuation only).
- **Bucketed peak hold.** Sliding maximum over 8 buckets: never shorter than the configured hold, at most 1/8 longer.
- **Link groups hold at most 6 slots** (6 outputs exist; the schema allows 8 ids, Q18). Links name slots; `dspprot_cfg_from_json` maps JSON ids to slots.
- **Golden tolerance 1e-4** chosen with the measurement above (no earlier gate existed).
- **Rebased onto `main` 0e963a6** (CFG-PARSE, T29c and T33 merged meanwhile). `dspchain` already has its ESP-IDF CMakeLists there, so this branch only adds `dspprot` to the component and `XOVER_WERROR` lists. `docs/questions.md` uses Q16 to Q18 (Q14 and Q15 came from T29c and T33). The JSON to `dspprot_cfg_t` converter is included (`dspprot_cfg_from_json`); the peak-gain cap check and the P1 comparison with the committed block are still PROT-STATIC and CFG-LIFECYCLE.
- **CI fix after the first PR run:** host-tests (Release, -O3) failed with `dspprot_cfg.c:60:25: error: writing 1 byte into a region of size 0 [-Werror=stringop-overflow=]`: the converter relied on the parser having bounded the array counts. Every array fill now checks its bound; reproduced and verified locally with Release, RelWithDebInfo and Debug builds (22/22 each) and the target build (EXIT 0).
- **Not run locally:** sanitizer and coverage builds (MinGW has no ASan); CI runs them.

🤖 Generated with [Claude Code](https://claude.com/claude-code)
