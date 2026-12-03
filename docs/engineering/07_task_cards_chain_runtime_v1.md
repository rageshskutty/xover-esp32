# Task cards: chain runtime and remaining work to version 1 (authored 2026-12-02)

**Authority:** ADR 0019 (proposed; normative for CHAIN-RT), ADR 0012, ADR 0014, ADR 0018, `configs/schema.json`, `tools/check.py`, `tools/protection_oracle.py`, AGENTS rules C1 to C8, R1, R3, R6, S1, S2, S7, V1 to V4.

**Deviation from the card sizing rule (V4):** `03_task_catalog.md` targets 30 to 80 production LOC per card. The maintainer asked on 2026-12-02 for runs of about 1000 LOC or more, executed by a large model that cannot see the repository. CHAIN-RT and CFG-PARSE therefore exceed 80 LOC and are self-contained by design (the executor receives the existing signatures in its prompt). Sizes below are estimates, not measurements. The other execution criteria of the catalog still apply: tests first, exact values and tolerances, no deferred design choices, bounded retries.

**Honesty about gates:** cards that depend on STEP4, protected-block facts or the control-plane decisions are stubs. They record scope, inputs and what is missing. They are not executable work orders and must not be implemented until the missing facts are committed (S1, S4).

**Planning integrity:** new ids are in `task_state.json` with no owned tests. The implementing PR adds the test names to the owning task and registers them in `host/CMakeLists.txt` in the same change (`tools/check.py` fails on an orphan or an unregistered test). `basis_commit` and `repository_files.json` are not touched by the card PR.

| Card | State | Waits for | Est. prod LOC | Est. test LOC |
|---|---|---|---|---|
| STATE-SYNC | open | nothing | 0 (JSON/docs) | 0 |
| CHAIN-RT | blocked | ADR 0019 accepted | 930 | 700 |
| CFG-PARSE | blocked | CHAIN-RT merged | 600 | 500 |
| T41 (addendum) | blocked | T29b merged, CHAIN-RT merged, T40 result | 300 | 100 |
| PROT-STATIC | blocked | STEP4 gates, numerical contract | 500 | 400 |
| PROT-DSP | open (in review, branch `task/PROT-DSP`) | CHAIN-RT merged | 600 | 600 |
| PROT-STORE (T07b) | review | ADR 0022 (maintainer decision 2026-12-03) | 400 | 250 |
| CFG-LIFECYCLE | blocked | CHAIN-RT, CFG-PARSE, PROT-STORE | 500 | 400 |
| CTRL-API | blocked | CFG-LIFECYCLE, maintainer decisions | 800 | 400 |
| WEB-UI | blocked | CTRL-API | 600 | 0 |

Already carded elsewhere (not repeated): T29c, T33, T39 (`03_task_catalog.md`), T40, T42, T43 (same file).

## STATE-SYNC — reconcile `task_state.json` with `main`
**State:** open. No dependency.
**Objective:** states in `docs/engineering/task_state.json` match the code on `main`.
**Observed at `68b2780` (2026-12-02), to be verified by the agent, not assumed:** `tdm_pack_4slot` and `tdm_pack_2slot` exist in `firmware/components/tdmout/tdm_pack.c`, and `tdmout.c` is the two-master driver, while T29a is `open`, T29b `blocked` and T27 `needs_rework`. `firmware/components/wavdec` and `host/tests/test_wavdec.c` exist while WAVDEC is `open`. Merged PR #108 changed `host/tests/test_pcm5122_regs.c` for the DAC2 offset removal.
**Files:** `docs/engineering/task_state.json` only (and `docs/engineering/repository_files.json` plus `basis_commit` if the maintainer wants the basis moved; B1 to B4 apply).
**Contract:** for each of T27, T29a, T29b, WAVDEC: open the merged PRs or commits that carry the work, check the acceptance of its card, and change the state only when every acceptance item is met (HOST-VERIFIED); otherwise leave it and write the gap to `docs/questions.md`. Never mark anything hardware-verified.
**Acceptance:** `python tools/check.py` PASS; one line per changed task with the PR or commit that justifies it.
**Rules (5):** C1, C6, V1, V3, V4.
**Stop:** a card acceptance item cannot be checked from the repository.

## CHAIN-RT — `dspchain` component (filter expansion, builder, RT processor, engine)
**State:** blocked on ADR 0019 accepted (GATE-ADR; the maintainer answers Q1 to Q5 in the ADR).
**Objective:** implement ADR 0019 exactly: `dspchain_design_filter`, `dspchain_size/build`, `dspchain_process`, and the engine with block-level protection hook, ramp, swap and fault latch. No limiter, no detector, no JSON.
**Files (exact):** `firmware/components/dspchain/{CMakeLists.txt, include/dspchain.h, dspchain_design.c, dspchain_build.c, dspchain_rt.c, dspengine_rt.c}`; `host/tests/{test_dspchain_design.c, test_dspchain_build.c, test_dspchain_proc.c, test_dspengine.c}`; `host/CMakeLists.txt` (static library `dspchain`, four tests; the engine sources and test inside `if(NOT MSVC)`); `docs/api.md` (new section, at most 25 lines); `docs/engineering/task_state.json` (tests owned by CHAIN-RT). The new public header is C5; ADR 0019 is the ADR.
**Signatures and semantics:** ADR 0019 text is authoritative. Existing functions used (frozen `dspblocks.h`): `dsp_design_peq/shelf/allpass/notch`, `dsp_check_stable`, `dsp_sos_eval`, `dsp_db_to_linear`, `dsp_sos_process`, `dsp_gain_init/set_target/process`, `dsp_delay_init/process`, `dsp_mix_process` (1 to 8 inputs, output must not alias inputs), `dsp_check_nan_inf`. Do not change `dspblocks`.
**Tests first (exact values; tolerances in brackets):**
- `test_dspchain_design`, f = 1000 Hz, q = 0.7071067811865476: |H(fc)| for LP1, HP1, LP2, HP2 = 0.70711 [1e-4]; LP2/HP2 with q = 2: 2.0 [1e-3]; PEQ +6 dB: 1.99526 [1e-3]; NOTCH: below 1e-4; LSHELF +6 dB at 20 Hz and HSHELF +6 dB at 20 kHz: 1.99526 [0.02]; AP1 and AP2 magnitude 1 [1e-4] at 100, 1000 and 10000 Hz; angle at fc: AP1 -90 deg [0.1], AP2 magnitude 180 deg [0.1]. LP1, HP1, LP2, HP2 (q as above) equal `dsp_design_xo` Butterworth order 1 and 2: b0, b1, b2 [1e-7], (a1+da1), (a2+da2) as double [1e-9]. PEQ, shelves, AP2, NOTCH equal the `dsp_design_*` results field by field. LP2 at f = 20 Hz: |H(20 Hz)| = 0.70711 [5e-4]. Rejects with E_RANGE: f 19.99, 21600, NAN; q 0.09, 20.01; gain 12.01, -24.01; LP2 with gain 1.0; NULL gives E_PARAM.
- `test_dspchain_build`: valid 2.1 config builds; slot mask for slots {0, 2, 5} is 0x25; `dspchain_size` equals `used`; each rejection of ADR 0019 returns its exact code; 6 outputs x 16 filters (96) builds, plus one pre filter gives E_RESOURCE; arena one byte short gives E_NOMEM; `arena + 1` gives E_PARAM; the arena bytes are unchanged after any failure.
- `test_dspchain_proc` (64 frames): identity config is bitwise equal to the input; weights L 0.5 and R -0.25 give 0.5L - 0.25R [1e-7]; `gain_db` -6.0206 gives 0.5 [1e-4]; polarity -1 is an exact negation; delay 10 with an impulse at frame 60 gives 1.0f at frame 6 of the next block and 0 elsewhere; a pre LP1 at 1 kHz feeding two outputs matches a reference built with `dspchain_design_filter` and `dsp_sos_process` [1e-6]; two outputs with identical filters give identical samples; 256 frames as 4 x 64 and as 8 x 32 are bitwise equal; NULL declared input, 0 frames and 65 frames give E_PARAM.
- `test_dspengine`: ramp constants equal `dsp_s7_ramp_frames` and are at or above the S7 minima; a fresh engine outputs exact zeros in MUTED; activation without a covering hook gives E_PROTECT; with an identity hook and ceilings 1.0f and DC input 0.5: out[0] = 0.0005 [1e-6], out[499] = 0.25 [1e-4] in the first block after activation, RAMP_UP after 15 blocks, RUN after 16, then 0.5 [1e-6]; a hook that halves the signal gives 0.25 [1e-6]; input 2.0 with ceiling 0.5 stays within +-0.5 on every sample; NaN at input frame 10 in RUN zeroes all six outputs exactly for that block, state FAULT, fault count 1, later good blocks stay 0, activation gives E_BUSY, `dspengine_clear_fault` gives MUTED and a new activation works; swap from gain 1 to gain -6.0206 dB under DC 0.5 keeps the largest sample step at or below 0.0005 + 1e-5, passes through exact 0, ends at 0.25 [1e-4] within 40 blocks, and `take_retired` returns the old chain once and then NULL; a stop request ends MUTED with the chain retired; unconfigured slots are always exact 0; `dspengine_float_to_i32`: 0.5f gives 1073741824, 1.0f gives INT32_MAX, -1.0f gives INT32_MIN, -0.5f gives -1073741824, 0.0f gives 0.
**Expected baseline:** the four tests do not compile (header and sources do not exist). Record the failure.
**Commands:** `python tools/check.py`; host build and CTest; sanitizer suite (`host/build-san`); the `target-build` jobs must stay green.
**Real-time scan (`tools/check.py`):** `dspchain_rt.c` and `dspengine_rt.c` may not use `double`, `cJSON*`, `malloc`/`free` family, `printf` family, `ESP_LOG*`, `sin cos tan atan2 pow exp log log10 sqrt fabs floor ceil` calls, or float literals without the `f` suffix. Comments and strings are exempt.
**Rules (5):** C1, C5, R1, R3, S2 (and S7 for the ramps).
**Stop:** a `dspblocks` function behaves differently from `dspblocks.h`; a formula check fails by more than its tolerance after one fix; the worst-case arena exceeds 64 KB; a change to `dspblocks` would be needed. Do not widen a tolerance.
**Not in scope:** JSON, protection DSP, TDM packing, tasks, any ESP-IDF call.

## CFG-PARSE — JSON to `dspchain_cfg_t`
**State:** blocked on CHAIN-RT merged (needs `dspchain.h`).
**Objective:** a C function that turns a configuration body into `dspchain_cfg_t` with exactly the accept/reject behaviour of `configs/schema.json` plus the chain-level semantic rules of `semantic_errors()` in `tools/check.py`.
**Files:** `firmware/components/dspchain/dspchain_cfg.c` (core 0, cJSON allowed), `include/dspchain_cfg.h` (C5, extend ADR 0019 or add ADR 0020), `host/tests/test_dspchain_cfg.c`, `host/CMakeLists.txt` (compile the pinned cJSON source as ADR 0004 requires).
**Contract:** parser is the pinned cJSON 1.7.18 of ADR 0004; reject empty body, body above 32768 bytes, nesting above 8, malformed JSON, trailing data. Signature `dspchain_cfg_err_t dspchain_cfg_parse(const char *json, size_t len, dspchain_cfg_t *out)`; error codes are the strings of `check.py` (`E_SCHEMA`, `E_RESOURCE`) as an enum plus a code-to-string function. Field mapping is by the schema key names: `inputs`, `pre[].channel/filters`, `outputs[].id/slot/in[].channel/weight/filters/gain_db/polarity/delay_samples`, filter `type/f_hz/q/gain_db`. The closed-schema rule applies: unknown keys are `E_SCHEMA`. Semantic rules: unique pre channels, declared channels, unique output id and slot, no repeated mix channel, chain filters at most 96 (the combined bound with weighting is PROT-STATIC, ADR 0019 Q4). The protection and links sections are not parsed here: they are skipped without error only when the schema marks them optional at the top level; otherwise the card stops (see stop).
**Acceptance (host):** for every file in `configs/*.json` (except `schema.json`) the parser returns OK and the struct round-trips the values (spot checks listed in the test); for every file in `configs/invalid/*.json` whose `_expect` is `E_SCHEMA` or `E_RESOURCE` and whose fault lies in the chain part, the parser returns the same code as `tools/check.py`. Fixtures whose `_expect` belongs to protection (`E_PROTECT`, `E_LIMIT`) are listed in the test as skipped with the reason, and PROT-STATIC takes them. The host test reads the fixtures from the repository path passed by CMake.
**Expected baseline:** test does not compile.
**Rules (5):** C1, C2, C5, V3, X2 (no config content in logs).
**Stop:** the schema requires `protection` at the top level so a chain-only parse cannot be defined; the pinned cJSON submodule path differs from what CMake expects; any fixture needs a decision about semantics that the schema and `check.py` do not state.

## T41 addendum — two-ring block feeder (supersedes "Files: to be named")
**State:** blocked on T29b merged, CHAIN-RT merged, T40 result inside the 100 us budget.
**Objective:** one block callback, running in one DSP task on core 1, calls `dspengine_process` once per 64-frame block and writes both lanes from the same block.
**Inputs (from ADR 0019 and existing code):** `dspengine_process(e, in, out, n)`; `dspengine_float_to_i32`; `tdm_pack_4slot(channels, 4, n, interleaved, n*4)` for slots 0 to 3; `tdm_pack_2slot(channels, 2, n, interleaved, n*2)` for slots 4 to 5; `tdmout_write(lane, ...)` per lane (signature fixed by T29b and `tdmout.h`). The `tdm_pack.h` header is internal to `tdmout`: the card adds the feeder inside `tdmout` or promotes a narrow public function there (C5, ADR needed) and states which in its PR.
**Contract to write before coding:** ring depth in blocks, underrun policy (mute through the engine, never repeat a block), and the 1.333 ms deadline budget. These are not decided here; the card stops until the maintainer states them (S1, no guessing).
**Rules (5):** R1, R3, S2, S7, V1.

## PROT-STATIC — static response and peak-gain check in C
**State:** blocked on STEP4 (PRESTEP4-4 numerical-contract approval, ADR 0016 and 0017 accepted, CODEOWNERS review).
**Scope:** C implementation of the checks that `tools/protection_oracle.py` performs today (frequency grid, A_bound against the protected limit curve, peak-gain cap, `E_PROTECT`/`E_LIMIT` codes, combined filter budget of ADR 0019 Q4).
**Normative sources:** `tools/protection_oracle.py` and `tools/protection_oracle_vectors.json`; acceptance is bit-for-bit agreement with the vectors within the stated tolerance of the oracle.
**Missing before a card can be written:** approved numerical conventions, the protected-block record layout as a C struct, the tolerance policy, and who owns the limit-curve data (S1, S4).
**Rules (5):** C1, C5, S1, S4, V3.

## PROT-DSP — detectors, thermal stages, limiter, link-min
**State:** open. Unblocked by the maintainer on 2026-12-03: the ESP implements generic protection blocks driven only by abstract designer-exported parameters from the JSON (weighting filters and peak threshold model Xmax, RMS stages model thermal, the ceiling models clipping); nothing speaker-specific is hardcoded (ADR 0014 section 1). Contract: ADR 0021; designer guide: `docs/protection-parameters.md`.
**Scope:** implement ADR 0014 section 3 reference algorithm (weighting filter, peak detector with hold and release, 1 to 2 thermal RMS stages, link-min across `links` groups, fixed-lookahead limiter) behind `dspengine_protect_fn` of ADR 0019. The block-level hook lets a linked group take the minimum gain of its members.
**Normative sources:** ADR 0014 section 3, `tools/protection_oracle.py` for detector and limiter vectors.
**Missing before a card can be written:** the numerical-contract approval, per-output state layout and memory budget on target (R3), and the lookahead and latency decision (the schema fixes `lookahead_ms` to 0).
**Rules (5):** R1, R3, R6, S2, S7.

## PROT-STORE (T07b) — protected-block storage and provisioning
**State:** review. Unblocked by the maintainer decision of 2026-12-03 recorded in ADR 0022 (admin access point, LED patterns, two-slot NVS record). Record values and ranges stay those of `configs/schema.json`; the serial provisioning transport is T43 (docs/questions.md Q17). The runtime stays muted with a missing or corrupt record (S2).
**Delivered:** `firmware/components/adminwin/` (pure state machine `admin_window.c`, ESP-IDF glue `adminwin_idf.c`, Kconfig), `firmware/components/protstore/` (`prot_block.c` P1 lock, `prot_store.c` two-slot record, `prot_store_nvs.c`), host tests `test_admin_window`, `test_prot_store`, `test_prot_lock` (S6: every `configs/invalid` fixture is still rejected on the network path).
**Acceptance:** state machine cases (early release, hold before boot, connect timeout, 5 min timeout, 5 failures, single use, second hold); record survives power loss at every byte and every single-bit flip is rejected; P1 locks on a one-ulp change of every field; `python tools/check.py` PASS; target build with -Werror. Hardware behaviour UNVERIFIED.
**Not in scope:** admin HTTP routes and upload page (CTRL-API, WEB-UI), the commit transaction and activation check (CFG-LIFECYCLE), the USB serial console (T43), the persistent audit log.

## CFG-LIFECYCLE — configuration transaction, persistence and activation
**State:** blocked on CHAIN-RT, CFG-PARSE and PROT-STORE merged.
**Scope:** the app state machine and slot handling that sit between parser and engine: parse and validate a candidate, build it into a fresh arena, `dspengine_request_activate`, hand the retired arena back to the allocator, persist the accepted config, reject while `E_BUSY`. The deferred host tests `test_app_state_machine.c` and `test_config_slot.c` are reissued from this card as micro-cards first (see `deferred_tests` in `task_state.json`).
**Missing:** NVS layout and slot count (owner decision), arena allocator policy on target (heap caps or static pools), admin-window arming rules (ADR 0014 P3, S4).
**Rules (5):** C1, S2, S4, R3, V1.

## CTRL-API — HTTP control plane (reissue of T10 to T15)
**State:** blocked on CFG-LIFECYCLE and maintainer decisions. The old broad cards are retired and must be reissued as micro-cards.
**Scope:** endpoints for upload, activate and status; bearer-token authentication; request size and depth bounds (the 32 KB and depth-8 limits of ADR 0004); the four deferred host tests `test_app_state_machine`, `test_config_slot`, `test_request_bounds`, `test_token_auth`.
**Missing:** endpoint list and JSON shapes, token provisioning flow (relation to T43), TLS decision, which operations need the armed admin window. Secrets never go to the repository or logs (X2).
**Rules (5):** C1, S4, X2, V1, V3.

## WEB-UI — front end
**State:** blocked on CTRL-API. **Scope:** upload, activate, status and mute indication on the existing `xoweb` component. **Missing:** the API contract, asset size budget in flash (T39 partition), browser support list. No UI card until the API is committed.
