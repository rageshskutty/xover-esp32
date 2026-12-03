# 7B execution catalog (planning iteration 2)

**Authority for this architecture iteration:** ADR 0012 (chain-per-output) and ADR 0014 (firmware protection contract; supersedes the protection decisions of ADRs 0008, 0010 and 0013), plus frozen `dspblocks` headers and `docs/api.md`. The graph-oriented T07a1–T07a6 cards below are historical planning material and are not executable under chain v1; they must be replaced by chain-response cards before implementation. If a card disagrees with an ADR/header, stop and report; never edit the interface.
**Baseline:** this catalog originated from `architecture/7b-executable-engineering-plan` at `d8ce744e06edf0c05a50734d7e2ec13c764cebf2`. The current product architecture is chain-per-output; graph-runtime tasks are retired. No chain executor or protection evaluator is implemented.
**Card sizing:** one card changes one behavior in one module. Target 30–80 handwritten production LOC; tests/golden data and generated files excluded. If estimation exceeds 80 production LOC, split before coding. All cards require test-first execution inside the same reviewable change: add the exact assertions, run and record the expected failing baseline, implement, rerun. Do not submit a red branch as complete.

## Required completion evidence (every card)
List exact files changed, production LOC count, test names, command lines and exit codes, first-fail evidence before implementation, final test output, diff summary, and any deviations. Run `python tools/check.py`, host build and CTest. Run sanitizer host suite when the card touches parsing/graph math. Hardware results are UNVERIFIED unless an owner records them in bringup-log.md. No golden regeneration to make a failure pass.

## Retired graph-era protection cards (T07a1–T07a6)

These cards are retained in Git history only. They specify graph-era APIs and dependencies that do not exist in chain-per-output v1. They are not queued, blocked implementation work, and must not be used as 7B instructions. In particular, do not implement `dspg_protect_check`, `dspg_protect_record_valid`, `dspg_protect_grid`, or `dspg_node_response` from these cards. A replacement chain-v1 protection plan requires a reviewed numerical contract and oracle before cards are authored.

## T07b — Protection storage and provisioning
**State:** carried by PROT-STORE (`07_task_cards_chain_runtime_v1.md`, ADR 0022, in review). Runtime must remain muted with missing/corrupt records.

## T08 — Board and DAC integration
**State:** split into micro-cards T23–T27. The pin map is merged (`docs/hw-pinmap.md`) and PCM5122 register values are taken from cited datasheet sections (`docs/hw-verification-notes.md`); neither is hardware-verified. T23, T24, T25 and T26 are merged; T27 implemented the tdmout ESP-IDF TDM driver with a 12.288 MHz MCLK/BCLK register override (HISTORICAL; replaced by the two-master `tdmout` of T29b, ADR 0018). T27 is now `needs_rework`: the single 8 x 32-bit frame is not possible on the ESP32-S3 (ADR 0015, Proposed), and the rework is carried by T28, T29a–T29c, T30, T30b and T33 below. Procedure for the human bring-up is `docs/prebringup.md`; results go only in `docs/bringup-log.md`.

## T09 — Graph runtime (retired)

**State:** retired with the graph/DAG architecture by ADR 0012. Do not create graph runtime tasks from ADR 0007 or the old graph task bundle.

## Chain runtime contract (future work; not Step 4)

The chain-per-output executor, bounded execution-table layout, memory ownership, DSP-task processing contract, and chain response API require their own reviewed component contract. They are not defined by the protection comparator. No implementation card may infer these interfaces from graph-era headers.

## T10–T15 — Source, control plane, bring-up and release

**State:** dependent human/architecture gates remain. Existing broad cards are retired; they are not executable work orders. Reissue them as micro-cards only after the chain runtime contract, T07b protection provisioning, and T08 board facts are reviewed and explicit per-card signatures, test inputs and expected outputs are committed. No 7B may decide external dependencies, hardware behavior, protection policy, licenses or release status.

## Explicit 7B execution criteria
Before beginning, the task bundle must give: one objective; exact paths; immutable signatures and relevant header text; exact accepted/rejected inputs; expected output values/tolerance; commands; expected baseline failure; 5 or fewer applicable rules; stop conditions. Card passes review only if:
1. No design/API/architecture choice is deferred to implementer.
2. Production scope is 30–80 LOC or has been split; tests excluded from this count.
3. Every numerical assertion has a value and tolerance.
4. Tests precede implementation and protect existing golden vectors.
5. Host logic has no ESP-IDF/hardware dependency.
6. Human/hardware gates are clearly blocked, never guessed.
7. Retry protocol is bounded and output is diff-only.

## Step 3 — Chain JSON v1 schema and semantic contract

**State:** schema, 2.1 example, chain examples, and negative fixtures drafted on
`architecture/chain-per-output-protection-v1`. Tool execution is still
required before this task can be marked verified.

**Files:** `configs/schema.json`, `configs/example_2way_sub.json`,
`configs/example_lr_difference.json`, `configs/example_weight_boundaries.json`, `configs/invalid/*.json`,
`tools/check.py`, ADRs 0012/0013, `docs/design.md`, `docs/architecture.md`,
`docs/requirements.md`, and `docs/api.md`.

**Frozen schema contract:**
- `v=1`, `fs=48000`; top-level `inputs` is a unique non-empty subset of
  `L,R,C,LFE,SL,SR`; optional `pre`; 1–8 outputs.
- `pre[].channel`, each output's `in[].channel`, output `id`, and output
  `slot` are unique in their respective scopes. All referenced channels
  must be in `inputs`. A missing pre-chain is identity.
- Each output has 1–8 input mix entries. Weights are finite, non-zero and
  inclusive [-4,+4]. Negative weights are valid; protection uses absolute
  weights.
- Slot 0–31 is only a schema sanity range. The protected TDM slot count is
  authoritative. Output `id` joins one-to-one with protected `out_id`.
- Chain block forms are closed in the JSON Schema: designed biquad, gain,
  delay, polarity, and fs-tagged SOS. PEQ alone may carry optional `role`.
- `protect` permits optional `attack_ms`, `release_ms`, and
  `lookahead_ms=0). Missing attack/release use protected `lim_default`;
  out-of-bounds values return `E_LIMIT`; non-zero lookahead and any
  threshold/ceiling/margin authority key return `E_SCHEMA`.
- Empty `chain` passes JSON Schema but fails semantic protection with
  `E_PROTECT`. Static response validation must prove attenuation below the
  protected `min_freq_hz`; a non-empty chain is not automatically safe.
- Cross-field uniqueness, channel references, protected-record joins,
  limiter bounds/defaults, TDM slot authority, and static response checks are
  semantic rules, not JSON Schema features.

**Acceptance:** validate the schema itself; every positive config passes;
every chain-v1 fixture under `configs/invalid/` fails with its exact `_expect`
code. Fixtures cover declared-input membership, all uniqueness scopes,
weight bounds/zero/negative acceptance, array bounds, version/sample-rate,
block shape, PEQ-only role, look-ahead, designer threshold/ceiling/margin
keys, protected record missing/unknown keys, output/protected-ID join,
limiter bounds, unstable `x_model`, `vpk_at_0dbfs > clip_v`, protected TDM
slot count, static sum-bound violation, missing subsonic HP, empty chain,
and SOS sample-rate mismatch. Legacy graph fixtures remain explicitly
excluded from the chain-v1 schema gate and continue to feed the old C
validator regression test. Synthetic protected metadata is test-only and
must never imply hardware-approved values. Run `python tools/check.py`, host
build, CTest, sanitizers, and coverage; record command output.

---

# Target-layer rework cards (T28–T33), authored 2026-11-24

**Historical wording (T33, 2026-12-03):** card text in this section that quotes 8 slots, 256 BCK, 256 x fS or 12.288 MHz names the pre-ADR 0018 values that a card removes, rejects or replaces. Those quotes are HISTORICAL; the current values are in `firmware/main/board_config.h` and `docs/hw-pinmap.md` section 4.

**Authority:** ADR 0018 (two I2S masters, I2S0 mains and I2S1 sub; accepted 2026-12-01, replaces the I2S1-slave part of ADR 0015), ADR 0015 (TDM feed; Proposed), `docs/review/2026-11-24-correction-plan.md` (findings B1, H2, H4, M2, M3; Steps 3, 4, 5, 7), AGENTS C1, C3, S1, V1–V4. Sources for every number below are named in the card that uses it.

**Order and gates**

| Card | State | Waits for |
|---|---|---|
| T28 | merged | nothing |
| T30 | open | nothing (parallel with T28) |
| T30b | open, partly human | datasheet citation for the `0x05` mask |
| GATE-SPIKE | closed | stopped by the maintainer on 2026-12-01; result in `docs/bench/gate-spike-v4-2026-12-01.md` |
| GATE-ADR | human | ADR 0018 accepted 2026-12-01 (D-LANE1 = L1-B, 100 us budget); ADR 0015, 0016, 0017 still Proposed (Step 4 only) |
| GATE-DOUT2 | closed | lane 1 pins approved by the maintainer 2026-12-01 (ADR 0018) |
| GATE-FLASH | closed | 16 MB confirmed by the maintainer 2026-12-01; T39 |
| T29a | open | nothing (ADR 0018 accepted) |
| T29b | blocked | T29a merged |
| T29c | merged | running check per lane; `pcm5122_ctl_init_i2s` deferred to Q14 (I2S AFMT code not cited) |
| T33 | blocked | T29b merged |
| T39 | merged | PR #102; boot log check UNVERIFIED |
| T40 | review | T29b merged |
| T41 | blocked | T29b merged, chain runtime contract (not carded yet), T40 result inside the budget |
| T42 | blocked | T29b merged |
| T43 | blocked | control-plane reissue (T10 to T15 not reissued) |

The PCM5122 SCK-ratio question from the correction plan (step 5.0) is closed: ADR 0015 "Datasheet check" records that 384 x fS at 48 kHz is allowed (SLAS763C, Table 32, Table 104, Table 133). Do not re-open it inside a card; if a card finds a conflict, stop and write it to `docs/questions.md`.

The two-master topology (I2S0 mains DAC0 and DAC1, I2S1 sub DAC2, I2S0 enabled then I2S1 from one task on core 1, 100 us skew budget) is the maintainer decision of 2026-12-01 recorded in ADR 0018 and `docs/bench/gate-spike-v4-2026-12-01.md`. ADR 0018 was accepted on 2026-12-01 with D-LANE1 = L1-B. Do not re-open the start method inside a card: the gated start does not work and arm/fire, I2S1-as-slave and private `i2s_ll_*` starts are not pursued.

The ESP32-S3 TRM questions (128-bit frame limit, BCK divider, I2S1 slave clock, shared BCLK/WS pads) are answered in ADR 0015 "TRM check" (TRM v1.8, SOURCE-VERIFIED, not HW-VERIFIED). Do not re-open them inside a card either; if a card finds a conflict, stop and write it to `docs/questions.md`.

T29 from the plan is split into T29a–T29c because it exceeds the 80-line card size. `board_config.h` constants move from the plan's Step 3 into T29b: `tdmout.c` asserted 8 slots at the time (HISTORICAL; T29b replaced it), so the 4-slot constants and the tdmout rework have to compile together. This is a deviation from the plan order and is stated in the PR that introduces these cards (V4).

Test ownership: `tools/check.py` fails if two tasks own the same test. `test_tdm_pack` and `test_pcm5122_ctl` stay with T27 and T25 in `task_state.json`; T29a and T29c add assertions to those files and do not claim them.

## T28 — Target CI job and TDM frame-size assertion

**State:** merged (PR #55). No dependency. The target-build matrix and frame-size assertion are on main; T29b may now depend on this merged gate.

**Objective:** CI builds the firmware for ESP32-S3 in four bring-up configurations with `-Werror`, and `tdmout.c` cannot compile a TDM frame larger than the S3 limit.

**Files (exact, nothing else):**
- `.github/workflows/ci.yml` — new job `target-build` (CODEOWNERS path)
- `firmware/CMakeLists.txt` — option `XOVER_WERROR`
- `firmware/components/tdmout/tdmout.c` — one `_Static_assert` (CODEOWNERS path)

**Production size:** about 45 lines of workflow YAML, 8 of CMake, 2 of C. No public header changes, no ADR needed (C5 not triggered).

**Job contract:**
- Container `espressif/idf:v5.5.6`; `actions/checkout@v4` with `submodules: recursive`.
- Matrix `mode`: `none`, `pinwalk`, `pinwalk-mute`, `i2cscan`; `fail-fast: false`.
- Kconfig per mode, appended after `sdkconfig.defaults` through `SDKCONFIG_DEFAULTS`:
  - `none`: no override (Kconfig default `XOVER_BRINGUP_MODE_NONE`)
  - `pinwalk`: `CONFIG_XOVER_BRINGUP_MODE_PINWALK=y`
  - `pinwalk-mute`: `CONFIG_XOVER_BRINGUP_MODE_PINWALK=y` and `CONFIG_XOVER_BRINGUP_PINWALK_MUTE=y`
  - `i2cscan`: `CONFIG_XOVER_BRINGUP_MODE_I2CSCAN=y`
- One build directory and one `sdkconfig` per mode; target `esp32s3` given by `-DIDF_TARGET=esp32s3`.
- `-DXOVER_WERROR=ON`. In `firmware/CMakeLists.txt` this adds `-Werror` to the repository's own components only (`main`, `audiosrc`, `dspblocks`, `pcm5122`, `tdmout`, `xoweb`). ESP-IDF components and managed components (`espressif/esp-dsp` is unpinned `*` in `firmware/main/idf_component.yml`) keep their upstream warning policy.

**Assertion (add after the four existing asserts in `tdmout.c`; `hal/i2s_ll.h` is already included there):**
```c
_Static_assert((XOVER_TDM_SLOT_BITS * XOVER_TDM_SLOTS_PER_FRAME) <= I2S_LL_SLOT_FRAME_BIT_MAX,
               "TDM frame exceeds the ESP32-S3 I2S frame limit (I2S_LL_SLOT_FRAME_BIT_MAX); see ADR 0015");
```
No literal 128 may replace the macro.

**Accepted / rejected:** with `XOVER_TDM_SLOT_BITS` 32 and `XOVER_TDM_SLOTS_PER_FRAME` 4 (128 <= 128) the assertion passes. With 8 slots (256 > 128) the build fails with the message above.

**Expected baseline (first-fail evidence):** on this card's branch, all four matrix jobs fail while compiling `tdmout.c` with the assertion message. A run that fails for any other reason (image pull, macro not found, another warning) is not the expected baseline; stop.
**Expected final state:** after T29b merges, all four jobs are green.

**Commands:**
```
python tools/check.py
cmake -S host -B host/build -DCMAKE_BUILD_TYPE=Release && cmake --build host/build && ctest --test-dir host/build --output-on-failure
```
The target build evidence comes only from the GitHub Actions run URL. There is no ESP-IDF toolchain in the agent sandbox, so any target result not taken from Actions is UNVERIFIED (V2).

**Acceptance:**
1. Four `target-build` jobs appear in the Actions run, one per mode.
2. Each fails at the new assertion on this branch; paste the log excerpt (C6).
3. The four existing host jobs are unchanged and green.
4. `python tools/check.py` PASS.
5. The workflow diff contains no `continue-on-error`, no `-Wno-error`, and no unpinned image tag.

**Rules (5):** C1, C3, C6, V2, V3.

**Stop conditions:**
- `espressif/idf:v5.5.6` cannot be pulled. Do not substitute a floating tag; record the question in `docs/questions.md`.
- `I2S_LL_SLOT_FRAME_BIT_MAX` is not defined in v5.5.6 `hal/i2s_ll.h`. Record it in `docs/questions.md`; do not use a literal.
- A warning in a project component needs more than a one-line fix. Do not suppress it; report it and split a card.
- `-Werror` cannot be limited to project components.

**Merge order:** this card is red by design until T29b lands. The maintainer decides whether to merge it with T29b in one window, accept a red `main` meanwhile, or keep the job non-required until then (V4).

## T29a — `tdm_pack_4slot` and `tdm_pack_2slot` (host-only)

**State:** open. No dependency (ADR 0018 accepted, D-LANE1 = L1-B).

**Objective:** replace the 8-slot packer with a 4-slot packer for lane 0 and a 2-slot packer for lane 1.

**Files:** `firmware/components/tdmout/internal/tdm_pack.h`, `firmware/components/tdmout/tdm_pack.c`, `host/tests/test_tdm_pack.c`. The header is an internal header (PRIV include dir), so C5 is not triggered.

**Signatures (replace `tdm_pack_8slot`):**
```c
#define TDM_PACK_LANE0_SLOTS 4U  /* 4 x 32-bit words per frame, I2S0 */
#define TDM_PACK_LANE1_SLOTS 2U  /* 2 x 32-bit words per frame, I2S1 (D-LANE1 = L1-B) */
int tdm_pack_4slot(const int32_t *const *channels, size_t n_channels,
                   size_t n_frames, int32_t *interleaved, size_t out_words);
int tdm_pack_2slot(const int32_t *const *channels, size_t n_channels,
                   size_t n_frames, int32_t *interleaved, size_t out_words);
```
Slot `i < n_channels` takes `channels[i]`; the remaining slots are zero. Lane 0 passes the four channels of DAC0 and DAC1 (slots 0 and 1 = DAC0 at offset 0 BCK, slots 2 and 3 = DAC1 at offset 64 BCK). Lane 1 passes the two channels of DAC2. The channel-to-DAC mapping follows `board_config.h` and ADR 0018.

**Accepted:** `tdm_pack_4slot` takes `n_channels` 1 to 4 and `out_words >= n_frames * 4`; `tdm_pack_2slot` takes 1 to 2 and `out_words >= n_frames * 2`. All pointers non-NULL. `n_frames == 0` returns 0 without touching the buffer.
**Rejected (return -1, output buffer not modified):** `n_channels == 0` or above the slot count, `channels == NULL`, any used `channels[i] == NULL`, `interleaved == NULL` with `n_frames > 0`, `n_frames` above `SIZE_MAX` divided by the slot count, `out_words` too small.

**Expected values (tests first):** `ch[c][f] = 0x1000 * (c + 1) + f`, `n_frames = 2`.
- `tdm_pack_4slot`, 4 channels: `{0x1000, 0x2000, 0x3000, 0x4000, 0x1001, 0x2001, 0x3001, 0x4001}`; 2 channels: `{0x1000, 0x2000, 0, 0, 0x1001, 0x2001, 0, 0}`.
- `tdm_pack_2slot`, 2 channels: `{0x1000, 0x2000, 0x1001, 0x2001}`; 1 channel: `{0x1000, 0, 0x1001, 0}`.
Value tolerance: exact. The existing NULL and size checks from `test_tdm_pack.c` are kept and adapted.

**Expected baseline:** the new assertions fail to compile or link because the two functions do not exist.

**Commands:** `python tools/check.py`; host build; `ctest --test-dir host/build --output-on-failure`; ASan/UBSan suite (`host/build-san`).

**Rules (5):** C1, C2, C4, R1 not applicable (not an `_rt` file), V3.

**Stop:** if the lane mapping in ADR 0018 changes, stop and re-issue.

## T29b — `tdmout` two-master driver and `board_config.h` constants

**State:** blocked on T29a merged. T28 is merged; ADR 0018 and the pins are approved.

**Objective:** `tdmout` runs I2S0 (mains, DAC0 and DAC1) and I2S1 (sub, DAC2) as two TX masters on the stock ESP-IDF clock path, started in the order that the v4 bench run measured (ADR 0018).

**Files:** `firmware/main/board_config.h` (CODEOWNERS), `firmware/components/tdmout/tdmout.c` (CODEOWNERS), `firmware/components/tdmout/include/tdmout.h` (the public signature gains a lane argument, so C5: ADR 0018 is the ADR, and `docs/api.md` is updated in the same PR).

**Inputs approved by the maintainer on 2026-12-01 (S1, ADR 0018):** DOUT2 GPIO15, BCLK1 GPIO11, WS1 GPIO12, MCLK1 GPIO13 (the ADC data pin GPIO16 is T42), and lane 1 as 2 x 32-bit plain I2S (L1-B).

**`board_config.h` changes:** lane 0: `XOVER_TDM_SLOTS_PER_FRAME 4`, `XOVER_TDM_SLOT_MASK 0x0F`. Lane 1 constants and the four new pins, each added to the unusable-pin, strapping and distinct-bit checks. Under L1-B lane 1 is 2 slots x 32 bit and DAC2 is plain I2S, so `XOVER_DAC2_TDM_OFFSET_BCK` is removed. The assertion `XOVER_DAC2_TDM_OFFSET_BCK == 4 * XOVER_TDM_SLOT_BITS` is replaced by a per-lane check: DAC1 offset equals `2 * XOVER_TDM_SLOT_BITS` on lane 0 and is smaller than the lane 0 frame length.

**`tdmout.c` changes:**
- Update the existing `_Static_assert`s to 4 slots and mask `0x0F` for lane 0; keep the T28 frame-size assert and add the lane 1 equivalent.
- Delete `tdmout_apply_clock_override`, `TDMOUT_MCLK_DIV_*`, `TDMOUT_BCK_DIV` and every `i2s_ll_*` call. Set `mclk_multiple` to 384 on both lanes (MCLK 18.432 MHz; `bclk_div` 3 on lane 0, 6 on lane 1 under L1-B), both with `I2S_CLK_SRC_PLL_160M` set explicitly. The old override programmed `TX_BCK_DIV_NUM` = 1, which the S3 TRM says must not be configured (ADR 0015 TRM check item 3).
- Two master TX channels (`I2S_NUM_0`, `I2S_NUM_1`) with their own MCLK, BCLK, WS and data pins. No slave configuration and no pad fix-up.
- Start: initialise both, preload both DMA rings with identical silence, then `i2s_channel_enable()` on I2S0 and immediately on I2S1, from one task on core 1 with nothing between the calls. `tdmout_start` documents that it must be called from that one task. Do not add a critical section (the driver takes a mutex) and do not use `i2s_ll_*`.
- `tdmout_write` takes a lane argument (0 or 1) and the lane's frame size; the caller feeds both lanes (T41).
- Document in `tdmout.h` that the caller must have ramped output to zero before `tdmout_stop` (AGENTS S7). `tdmout_stop` itself does not ramp.

**Not in this card:** the lane-offset diagnostic (T40), the block feeder (T41), the PCM1808 RX channel (T42), gated or raw starts, I2S1 as a slave.

**Expected baseline:** after T29a and with the constants changed first, the old `tdmout.c` fails to compile on its own asserts. This is the first-fail evidence.

**Acceptance:** four `target-build` jobs green (Actions run URL, C6); `python tools/check.py` PASS; host suite green. Everything about timing, alignment, MCLK value and pin behaviour stays UNVERIFIED until a human records results in `docs/bringup-log.md` (V1).

**Rules (5):** C1, C3, S1, S7, V2.

**Stop:**
- A pin number differs from ADR 0018 or a needed one is missing: write to `docs/questions.md`, stop.
- The v5.5.6 `i2s_new_channel` or `i2s_channel_init_tdm_mode` rejects the lane 1 config: write the error to `docs/questions.md`, stop.
- The change exceeds 80 production lines: split by file before coding (constants and asserts first).

## T29c — PCM5122 init and running check derive their expectations per lane

**State:** merged by the T29c PR (branch `task/T29c-pcm5122-per-lane`). The running check takes the lane BCK per frame and expects DTSR 0111. `pcm5122_ctl_init_i2s` is not implemented: the Table 83 AFMT code for I2S is not cited in the repo (S1, `docs/questions.md` Q14).

**Objective:** remove the hard-coded 256 BCK and 256 x fS expectations, and give DAC2 its own format under L1-B.

**Files:** `firmware/components/pcm5122/pcm5122_ctl.c` and `internal/pcm5122_ctl.h` (CODEOWNERS), `host/tests/test_pcm5122_ctl.c`, `docs/hw-verification-notes.md` (the I2S row).

**Contract:**
- `pcm5122_status_is_running_48k_tdm` compares `bck_per_frame` and `sck_ratio_code` against values derived from the lane constants in `board_config.h`: lane 0 gives 128 BCK and code `0111` (384 x fS, Reg 0x5B DTSR, SLAS763C Table 104, ADR 0015). Lane 1 under L1-B gives 64 BCK and the same code.
- Under L1-B add `pcm5122_ctl_init_i2s(bus, addr7)` that writes the I2S format (AFMT = I2S, ALEN = 32 bit). The value is taken from SLAS763C Table 83 and must already be recorded in `docs/hw-verification-notes.md` (add the row in this PR with the table number). If the table cannot be cited, stop (S1).

**Tests first (one case each, exact values):** lane 0 expectations: (128, 7) running; (256, 6) the old values not running; (128, 6) not running; (256, 7) not running. Lane 1 expectations: (64, 7) running; (128, 7) not running.

**Expected baseline:** the (128, 7) lane 0 case fails against the current implementation, which still expects 256 and code 6.

**Rules (5):** C1, C2, C4, S1, V3.

**Stop:** a register field name or code is not in a cited datasheet section recorded in `docs/hw-verification-notes.md` or ADR 0015: write it to `docs/questions.md` and stop that case (S1).

## T30 — PINWALK bring-up fixes

**State:** open. No dependency. Target code only; there is no host test for `main.c`, so the check is the T28 build job once it exists, and the hardware behaviour stays UNVERIFIED.

**Objective:** make PINWALK safe for the DAC mute line and correct for the I2C pins.

**Files:** `firmware/main/main.c`, `firmware/main/Kconfig.projbuild` (help text only).

**Changes (all in `firmware/main/main.c` unless noted):**
1. `XOVER_PIN_DAC_MUTE_N` is never driven high in PINWALK. When `CONFIG_XOVER_BRINGUP_PINWALK_MUTE` is set, the pin still has its 3 s slot in the walk, but is held low and only logged as "held low". It is never switched to `GPIO_MODE_INPUT`. Rationale: `app_main` drives it low as its first action (AGENTS S2) and the board has only a 470 ohm pull-down; the walk currently sets it high for 3 s and then leaves it floating.
2. SDA and SCL are configured `GPIO_MODE_OUTPUT_OD` in the walk, not push-pull `GPIO_MODE_OUTPUT`, because they are an open-drain bus with external pull-ups on the DAC boards.
3. The log line `PINWALK button gpio0=%d` prints `XOVER_PIN_ADMIN_BUTTON` instead of the literal `gpio0`.
4. `Kconfig.projbuild`: the help for `XOVER_BRINGUP_PINWALK_MUTE` says the mute pin is held low and logged, not walked high.

**Expected baseline:** none by test. The evidence is the diff plus a green `target-build` matrix (all four modes, including `pinwalk-mute`) after T28 and T29b have landed. If T30 merges before that, record the build result as UNVERIFIED.

**Rules (5):** C1, C3, S1, S2, V1.

**Stop:** if the current `main.c` no longer matches the behaviour above, re-issue the card. Do not change any other mode.

**Deferred, not in this card:** `BRINGUP_TONE_MAX_DBFS` is hard-coded -30 and not tied to `CONFIG_XOVER_BRINGUP_MAX_DBFS` (finding M1). Fix it when the tone mode lands: cap equals the smaller of -30 and the Kconfig value, with a test that a lower value lowers the cap.

## T30b — Cite or remove the `0x05` clock-error mask

**State:** open, partly human.

**Objective:** `PCM5122_CLK_ERR_FLAGS 0x05` in `firmware/components/pcm5122/pcm5122_ctl.c` has no datasheet citation (S1, finding M3).

**Files:** `firmware/components/pcm5122/pcm5122_ctl.c` (CODEOWNERS), `docs/hw-verification-notes.md`, `docs/questions.md` only if the datasheet is unclear.

**Rule of the card:** a human supplies the SLAS763C register and table that define the bits, or the card removes the mask and the check that uses it. The agent must not infer the bit meanings.

**Expected baseline:** none by test; `test_pcm5122_ctl` must stay green with unchanged expectations if the citation is added, and must be updated test-first if the mask is removed.

**Rules (5):** C1, S1, V1, V3, C8.

**Stop:** datasheet section not supplied.

## T33 — Hardware docs re-baseline for ADR 0018

**State:** review (branch `task/T33-hw-docs-adr0018`, PR draft `docs/pr-drafts/T33.md`). Docs only, human review (CODEOWNERS covers `docs/design.md` and `docs/adr/`). Unresolved items: `docs/questions.md` Q14 (DAC2 Reg 0x28 I2S code) and Q15.

**Objective:** every doc that states 8 slots, 256 BCK, 12.288 MHz MCLK, I2S1 as a slave on shared BCLK and WS, or a shared-pad jumper is made consistent with the merged constants and ADR 0018.

**Files:** `docs/hw-pinmap.md` (sections 3 and 4: lane 0 pins, lane 1 pins, DAC2 on I2S1), `docs/hw-verification-notes.md` (section 1 row that says 8 slots of 32 bit), `docs/prebringup.md`, `docs/bom.md`, `docs/design.md`, `docs/hardware/header-pin-availability.md`, `docs/hardware/shield-wiring.md`, `docs/hardware/shield-wiring.svg`, `docs/hardware/dac-wiring-two-lane.md`, `docs/hardware/dout2-candidates.md` (mark as historical), `docs/adr/0009-dsp-timing-boundaries.md` only if it quotes block sizes. The two-master shield drawing and the old one-bus drawing: keep one, mark the other historical.

**Contract:** each changed statement cites ADR 0018 or a datasheet section; no number appears that is not in `board_config.h` or a cited datasheet. Every hardware statement keeps the label UNVERIFIED until a human records the check in `docs/bringup-log.md`.

**Acceptance:** `rg "8 slots|256 BCK|12\.288|I2S1 as slave" docs firmware` returns only historical text that is marked as such; `python tools/check.py` PASS.

**Rules (5):** C1, C7, S1, V1, V4.

**Stop:** two docs disagree after the edit; write to `docs/questions.md`.

## GATE-SPIKE — closed (2026-12-01)

The maintainer stopped the spike after the v4 bench run. No further spike builds. Result and decision: `docs/bench/gate-spike-v4-2026-12-01.md`; the ADR text is ADR 0018. The earlier two-lane slave bench plan (shared BCLK and WS pads, DOUT1 timing) is not run: ADR 0015 Option A is replaced by ADR 0018 if that is accepted, and the old kits in `tools/gate-spike/` and `tools/gate-spike-two-master/` stay as reference only.

## GATE-ADR — ADR decisions (human)

ADR 0018 (two I2S masters) was accepted by the maintainer on 2026-12-01, with D-LANE1 = L1-B (lane 1 as 2 x 32-bit plain I2S at 64 BCK) and the 100 us skew budget. ADR 0015 (TDM feed), 0016 (EQ float32 accepted limit) and 0017 (peak gain cap) are still Proposed; ADR 0015 Option A is superseded in part by 0018. Step 4 of the product plan stays blocked until 0016 and 0017 are decided.

## GATE-DOUT2 — lane 1 pins (closed 2026-12-01)

Approved by the maintainer on 2026-12-01 and recorded in ADR 0018: DOUT2 GPIO15, BCLK1 GPIO11, WS1 GPIO12, MCLK1 GPIO13, PCM1808 data GPIO16. They still go through the `board_config.h` checks (unusable, strapping, distinct) in T29b and T42, and every hardware statement stays UNVERIFIED until a human records the wiring check (V1).

## GATE-FLASH — product flash size (closed 2026-12-01)

The maintainer confirmed on 2026-12-01 that the board has 16 MB flash (N16R8 datasheet, `docs/bom.md`). The 8 MB value in `firmware/sdkconfig.defaults` and `partitions.csv` was a placeholder from the first commit, written before the module was known (`docs/prebringup.md` step P2.3 already says to change it). T39 follows.

## T39 — Product flash size and partition table

**State:** merged (PR #102). The boot log check on the board is UNVERIFIED until a human records it.

**Objective:** `CONFIG_ESPTOOLPY_FLASHSIZE` and `firmware/partitions.csv` match the confirmed flash size.

**Files:** `firmware/sdkconfig.defaults` (human-only fact), `firmware/partitions.csv`, `docs/hw-pinmap.md` section 1 if it states a size. Keep the NVS, OTA and config slot offsets unless the maintainer says otherwise; extra space goes to `storage`.

**Acceptance:** four `target-build` jobs green; the boot log of the next bring-up run (human) shows the matching size. Label UNVERIFIED until then.

**Rules (5):** C1, C3, S1, V1, V2.

**Stop:** a partition offset used by code or by an OTA or NVS tool differs from the table; write to `docs/questions.md`.

## T40 — Lane-offset diagnostic in the product firmware

**State:** review (branch `task/T40-lane-offset-diag`, mode `XOVER_BRINGUP_MODE_LANEOFFSET`, file `firmware/main/bringup_laneoffset.c`). The measurement itself is the maintainer's (V1).

**Objective:** a bring-up-only mode measures the WS1 minus WS0 offset once at start, with Wi-Fi and the web UI running, and logs it. It is a diagnostic, not a control loop.

**Files:** `firmware/main/` (new bring-up mode in `Kconfig.projbuild`, one source file), `docs/bringup-log.md` template row, `docs/bench/` for the result (human). Port the MCPWM capture from `task/gate-spike-v4-ws-capture` (not merged; read it as reference, do not merge it).

**Contract:** one MCPWM capture timer at 80 MHz (12.5 ns) with `io_loop_back` so the pads stay driven; log WS1 minus WS0 in ns for each start cycle and a min, mean and max summary. Budget: 100 us (ADR 0018, proposed). Above the budget the card reports and stops; it does not tune the start. The v4 mean was 12.8 us and the repeatability within one run was at most 100 ns, both without Wi-Fi.

**Acceptance:** four `target-build` jobs green plus the new mode builds. The measured result belongs to the maintainer (V1); the agent never writes HW-VERIFIED.

**Rules (5):** C1, C3, R1 not applicable to the bring-up file, S3, V1.

**Stop:** the capture needs a pin that is not in `board_config.h` (S1).

## T41 — Two-ring block feeder

**State:** blocked on T29b merged, the chain runtime contract (not carded yet, see "Not carded" in `06_task_cards_t34_t38.md`) and a T40 result inside the budget.

**Objective:** one block callback in the DSP task produces one block of lane 0 (four channels) and lane 1 (two channels) and writes both rings, so the two lanes never run from different blocks.

**Files:** to be named when the chain runtime contract exists (`tdmout` feed API, DSP task entry). The card is not final until then.

**Rules:** all R rules (the callback is an `_rt` function), S2, S7.

**Stop:** the contract does not exist: do not invent it; write to `docs/questions.md`.

## T42 — PCM1808 aux input on I2S1 RX

**State:** blocked on T29b merged and the PCM1808 breakout straps checked by a human (MD1 low, MD0 low, FMT low; many breakouts tie them high).

**Objective:** an RX channel on I2S1 reads the PCM1808 (slave of lane 1: SCKI on MCLK1, BCK and LRCK from BCLK1 and WS1, 64 BCK per frame) into an SPSC ring that the DSP task can read. This is the Wi-Fi-free input for version 1.

**Files:** `firmware/components/tdmout/` or a new `adcin` component (decide in review; a new component needs the usual CMake and test ownership entries), `firmware/main/board_config.h` (the data pin), `docs/hardware/*` (the ADC rows, T33 territory), `host/tests` for the pure parts.

**Contract:** UNVERIFIED items to settle at bring-up, not by this card: IDF full duplex master TX and RX on I2S1 at 64 BCK, the PCM1808 slave-mode synchronisation rule (read SLES177B), shared BCLK1 and WS1 loading by the ADC. The RX data are 24 bit left-aligned in a 32-bit slot; document the conversion in the code and test it on the host. No `i2s_ll_*`. Rate lock is by construction (one MCLK1); the card adds no sample-rate converter.

**Acceptance:** four `target-build` jobs green; host tests for the slot conversion; everything else UNVERIFIED (V1).

**Rules (5):** C1, C2, C4, S1, V1.

**Stop:** the PCM1808 slave strap combination or sync rule cannot be cited from the datasheet (S1); the full-duplex config is rejected by IDF.

## T43 — USB serial provisioning of Wi-Fi credentials

**State:** blocked on the control-plane reissue (T10 to T15 are retired, not reissued).

**Objective:** the native USB port (GPIO19 and 20, already reserved in `board_config.h`) offers a serial command to set the Wi-Fi credentials, so the web UI is reachable on first boot. USB audio is not part of version 1.

**Contract:** credentials go to NVS and never to the repo or the logs (X2). The command interface is separate from the admin-window command (ADR 0014 P3, S4) and never arms it. The USB serial command that arms the admin window stays as specified there.

**Stop:** the card needs a protection-block change (S4); stop and ask.

## Roadmap to version 1 without Wi-Fi streaming

**Superseded 2026-12-03 by `08_v1_plan_hld.md`** (task graph, waves, model per card), ADR 0023 (decisions) and the cards in `09_task_cards_v1_core.md` and `10_task_cards_v1_app.md`. T41 is V1-17, T43 is V1-20, PROT-STATIC is V1-01, CFG-LIFECYCLE is V1-21, CTRL-API is V1-22, WEB-UI is V1-24. The list below is kept as history.

Order of work after this planning PR. Each line is one card and one PR.

1. Maintainer actions still open: ADR 0015, 0016 and 0017 (Step 4 only). Done 2026-12-01: ADR 0018, D-LANE1 = L1-B, the 100 us budget, the lane 1 pins and 16 MB flash.
2. Independent of the gates: `WAVDEC` (state open in `task_state.json`) as the host-testable source decoder, and the reconcile PR for the T28 catalog row.
3. T29a, then T29b, then T29c. T33 follows T29b. T39 is merged (PR #102).
4. T40 (human run with Wi-Fi and the web UI active).
5. Chain runtime contract and DSP task card, then T41.
6. T42 (aux ADC), T43 (USB provisioning), then the control plane reissue and the bring-up tone through both lanes at -30 dBFS with speakers and amps disconnected (S3).
7. Step 4 (protection) in parallel once 0016, 0017 and the ADR 0014 gates are decided; the outputs stay muted until the protection block is valid (S2).

Version 1 is not ready until a human has recorded HW-VERIFIED entries for lane start, the lane offset, DAC2 data timing and the aux ADC path in `docs/bringup-log.md`.
