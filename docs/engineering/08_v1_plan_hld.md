# Version 1 plan: high-level design, task graph and execution waves

- Authored 2026-12-03 (PLAN-V1). Basis: `main` at `9654b61` (PR #122 merged).
- Decisions: ADR 0023 (agent-decided under the autonomy grant; maintainer may veto). Low-level cards: `09_task_cards_v1_core.md` (host-only pure code, waves 1-2) and `10_task_cards_v1_app.md` (target glue, app, API, UI, bench, waves 3-5). Executor prompt: `prompts/executor_v1.md`.
- Purpose: all architecture and API choices are made here, once. A card executor (Haiku or Sonnet) reads one card plus the files it names and makes no design decision. If a card is unclear it stops (card "Stop" list), it does not guess.

## 1. What v1 is
Stereo analog input (PCM1808 aux ADC on I2S1 RX) -> per-output chain (`dspchain`) -> mandatory protection (`dspprot`) -> engine clamp, ramp, mute -> two I2S lanes (I2S0 TDM to DAC0+DAC1, I2S1 I2S to DAC2). Configuration is one JSON document uploaded over Wi-Fi to a small web UI, applied live, persisted only on an explicit commit. Protection changes only inside the admin window. No Wi-Fi audio streaming, no FIR, 48 kHz only (AGENTS 1).

## 2. Current state (merged on `main`)

| Area | Component | State |
|---|---|---|
| DSP primitives | `dspblocks` | merged, frozen API |
| Chain build + RT + engine | `dspchain` (`dspchain.h`) | merged (CHAIN-RT) |
| JSON -> chain cfg | `dspchain_cfg.h` | merged (CFG-PARSE) |
| Protection DSP + JSON | `dspprot.h`, `dspprot_cfg.h` | merged (PROT-DSP) |
| Protected record + P1 lock | `protstore` | merged (PROT-STORE) |
| Admin window | `adminwin` | merged (PROT-STORE) |
| Two I2S lanes, RX | `tdmout` | merged (T29b, T42) |
| DAC registers, status | `pcm5122` | merged (T23, T25, T29c); DAC2 I2S init blocked on Q14 |
| Aux ADC producer | `audiosrc` | merged (T42); straps unchecked (H-STRAPS) |
| WAV decoder | `wavdec` | on main, not used in v1 (Q12) |
| Bring-up modes | `main` | NONE, PINWALK, I2CSCAN, LANEOFFSET |

Missing: static protection checks in C, config validation facade, config store, app state machine, block feeder and DSP task, DAC init at boot, Wi-Fi station, USB console, token, HTTP API, UI, audit log, on-target timing, product boot path.

## 3. Runtime architecture (target)

```text
core 1  xo_dsp (prio 20)   audiosrc_read -> dspfeed_process_block -> tdmout_write(lane0), tdmout_write(lane1)
                            (dspengine_process inside dspfeed; owns tdmout start/stop)
core 0  audiosrc producer  tdmout_lane1_rx_read -> pcm1808_slot_to_s32 -> SPSC ring (merged)
core 0  xo_app  (prio 5)   boot, apply/commit transactions, mute pin, arena swap/retire, status
core 0  httpd main :80     xoweb routes -> xoapp_* calls (blocking, transaction gate)
core 0  httpd admin :8080  only while the admin window is open (adminwin_idf)
core 0  adminwin task      button, LED, AP via xonet (merged, refactored by V1-19)
core 0  xocons             USB Serial/JTAG line console (T43)
core 0  wifi/lwip          xonet (STA, APSTA during admin window)
```

Cross-core data: engine requests are atomics (`dspengine_request_activate/stop`, `take_retired`), audio input is the SPSC ring, counters are `_Atomic uint32_t`. No lock is shared with core 1 (R2).

### 3.1 Module map (new components)

| Component | Files (pure = host-tested, idf = target only) | Card |
|---|---|---|
| `dspprot` (extend) | `dspprot_static.c`, `include/dspprot_static.h` (pure) | V1-01, V1-02 |
| `xocfg` | `xocfg_validate.c`, `xocfg_build.c`, `cfgstore.c` (pure); `cfgstore_part.c` (idf) | V1-03, V1-12, V1-13, V1-14 |
| `xoapp` | `appsm.c`, `xomute.c` (pure); `xoapp_idf.c`, `xoapp_status.c` (idf) | V1-04, V1-05, V1-21 |
| `dspfeed` | `dspfeed_rt.c` (pure, RT); `dsptask_idf.c` (idf) | V1-06, V1-17 |
| `xosec` | `xosec.c` (pure); `xosec_nvs.c` (idf) | V1-07, V1-15 |
| `xocons` | `xocons_parse.c` (pure); `xocons_idf.c` (idf) | V1-08, V1-20 |
| `xoweb` (extend) | `xoweb_req.c` (pure); `xoweb_idf.c`, `xoweb_api.c` (idf); `web/index.html`, `web/admin.html` | V1-09, V1-22..25 |
| `xoaudit` | `xoaudit.c` (pure); `xoaudit_nvs.c` (idf) | V1-10, V1-16 |
| `xonet` | `xonet_idf.c` (idf) | V1-19 |
| `pcm5122` (extend) | `pcm5122_boot_idf.c` (idf) | V1-18 |

### 3.2 Boot sequence (V1-21)
1. `app_main`: mute pin low (existing first statement, S2).
2. `nvs_flash_init` (erase and re-init only on `ESP_ERR_NVS_NO_FREE_PAGES` / `NEW_VERSION_FOUND`).
3. `xoaudit_log(BOOT)`; `xosec` load token; `xonet_start()`.
4. `tdmout_init`, `audiosrc_init`; start `xo_dsp` (it calls `tdmout_start`, `audiosrc_start`, outputs silence, engine MUTED). Clocks run before the DACs are configured (order verified by the TONE bring-up, `bringup_tone2_idf.c`; docs/questions.md Q21).
5. DAC init (V1-18): I2C bus, DAC0 offset 0, DAC1 offset 64 (TDM). DAC2 only when `XOVER_DAC2_I2S_INIT` exists (H-Q14). Failure: app `FAULT`, activation never attempted.
6. `adminwin_idf_start()` (before step 7 because `adminwin_idf_mute_required()` is true until the glue has polled once, so the unmute edge could not rise otherwise; ADR 0025).
7. `prot_store_load`: none -> app `UNPROVISIONED`, stay muted, serve UI and admin.
8. `cfgstore_load` -> `xocfg_validate(doc, committed_prot, XOCFG_MODE_BOOT)` -> `xocfg_build_protect` and `dspengine_set_protect` (one dedicated protection instance, ADR 0025) -> `xocfg_build` into chain arena A -> D4 unmute order -> `RUN`.
9. `xoweb_start()`, `xocons_start()`.

### 3.3 App state machine (V1-04)
```text
BOOT -> UNPROVISIONED            (no protection record)
BOOT -> NO_CONFIG                (record ok, no committed config)
BOOT -> MUTED -> RUN             (record + config valid; activate acked)
RUN  -> APPLYING -> RUN          (apply: swap acked)          ; APPLYING -> RUN (old) on validation reject
any  -> ADMIN -> (window closed) -> BOOT-like re-evaluation (MUTED/RUN/UNPROVISIONED/NO_CONFIG)
any  -> FAULT (latched until reboot)
```
One transaction at a time: a second `apply`/`commit`/`admin_commit` while one runs returns `E_BUSY` before any build or write (ADR 0011).

### 3.4 Memory (R3, internal SRAM)
Two chain arenas of `XOCFG_ARENA_BYTES` (worst-case `dspchain_size`, 27536) plus one dedicated protection instance of `XOCFG_PROT_BYTES` (`dspprot_size_max()`, 25584), ADR 0025; asserted by `test_xocfg_build`. The protection never lives in a chain arena. Active arena is owned by the engine; the spare is reused only after `dspengine_take_retired` returned the old chain.

### 3.5 Error vocabulary (one enum for the app layer, `xo_err_t` in `xocfg.h`)
`XO_OK, XO_E_PARAM, XO_E_SCHEMA, XO_E_RESOURCE, XO_E_RANGE, XO_E_UNSTABLE, XO_E_PROTECT, XO_E_PROTECT_LOCKED, XO_E_UNPROVISIONED, XO_E_NOMEM, XO_E_BUSY, XO_E_AUTH, XO_E_FAULT, XO_E_IO, XO_E_NONE`. String = name without `XO_` (`"E_SCHEMA"`). HTTP mapping: ADR 0023 D8 (`E_TOO_LARGE` and `E_MEDIA` exist only in `xoweb_req`).

## 4. Task graph

### 4.1 Dependency DAG
```text
W1 (pure, parallel)        W2 (pure/idf)            W3 (target glue)          W4 (app)              W5 (UI, bench, docs)
V1-01 PROT-STATIC ──┬──> V1-02 PROT-GD
                    └──> V1-12 CFG-VALIDATE ──> V1-13 CFG-BUILD ─────────────┐
V1-03 CFG-STORE ────────> V1-14 CFG-STORE-IDF ───────────────────────────────┤
V1-04 APP-SM ────────────────────────────────────────────────────────────────┤
V1-05 MUTE-POLICY ───────────────────────────────────────────────────────────┤
V1-06 FEED ─────────────────────────────────> V1-17 DSP-TASK ────────────────┼──> V1-21 APP-CORE ──> V1-22 CTRL-API ──> V1-24 WEB-UI
V1-07 TOKEN ────────────> V1-15 SECRETS-NVS ─> V1-19 NET-WIFI ──> V1-20 CONSOLE│                     └─> V1-23 ADMIN-API ─> V1-25 ADMIN-UI
V1-08 CONSOLE-PARSE ─────────────────────────────────────────────> V1-20       │                     V1-26 RESP-API (01, 22)
V1-09 HTTP-REQ ─────────────────────────────────────────────────────────────────────────────────────> V1-22
V1-10 AUDIT ────────────> V1-16 AUDIT-NVS ──────────────────────────────────────┘
                                             V1-18 DAC-INIT ─────────────────> V1-21    V1-27 TONE-2LANE (17,18)
                                                                                         V1-28 BENCH-CHAIN (17)
                                                                                         V1-29 DOCS-V1 (22..25)
```

### 4.2 Waves, parallel lanes and model choice

| Wave | Card | Title | Depends on | Model | Est. prod LOC | Test file |
|---|---|---|---|---|---|---|
| 1 | V1-01 | PROT-STATIC peak-gain cap + combined budget | - | Sonnet | 220 | `test_dspprot_static` |
| 1 | V1-03 | CFG-STORE A/B record (pure) | - | Sonnet | 200 | `test_config_slot` |
| 1 | V1-04 | APP-SM app state machine | - | Sonnet | 220 | `test_app_state_machine` |
| 1 | V1-05 | MUTE-POLICY pure predicate | - | Haiku | 40 | `test_xomute` |
| 1 | V1-06 | FEED block feeder (RT) + public `tdm_pack.h` | - | Sonnet | 160 | `test_dspfeed` |
| 1 | V1-07 | TOKEN hex/compare | - | Haiku | 80 | `test_token_auth` |
| 1 | V1-08 | CONSOLE-PARSE | - | Haiku | 150 | `test_xocons_parse` |
| 1 | V1-09 | HTTP-REQ bounds, auth, error map | - | Sonnet | 180 | `test_request_bounds` |
| 1 | V1-10 | AUDIT ring encode | - | Haiku | 120 | `test_xoaudit` |
| 2 | V1-02 | PROT-GD weighting group delay | 01 | Sonnet | 80 + py 30 | extends `test_dspprot_static` |
| 2 | V1-12 | CFG-VALIDATE facade, S6 fixtures | 01 | Sonnet | 220 | `test_xocfg_validate` |
| 2 | V1-13 | CFG-BUILD two arenas | 12 | Sonnet | 150 | `test_xocfg_build` |
| 2 | V1-14 | CFG-STORE-IDF partition backend | 03 | Sonnet | 90 | target build |
| 2 | V1-15 | SECRETS-NVS token + Wi-Fi creds | 07 | Haiku | 120 | target build |
| 2 | V1-16 | AUDIT-NVS backend | 10 | Haiku | 80 | target build |
| 3 | V1-17 | DSP-TASK (T41) | 06 | Sonnet | 200 | target build |
| 3 | V1-18 | DAC-INIT at boot | - | Sonnet | 120 | target build |
| 3 | V1-19 | NET-WIFI `xonet` + adminwin refactor | 15 | Sonnet | 250 | target build |
| 3 | V1-20 | CONSOLE (T43) | 08, 15, 19 | Sonnet | 180 | target build |
| 4 | V1-21 | APP-CORE product boot + transactions | 04, 05, 13, 14, 16, 17, 18 | Sonnet (Opus review) | 400 | target build |
| 4 | V1-22 | CTRL-API main HTTP routes | 09, 19, 21 | Sonnet | 300 | target build |
| 4 | V1-23 | ADMIN-API admin routes | 21, 22 | Sonnet | 150 | target build |
| 5 | V1-24 | WEB-UI `index.html` | 22 | Haiku | 300 (html/js) | manual |
| 5 | V1-25 | ADMIN-UI `admin.html` | 23 | Haiku | 150 (html/js) | manual |
| 5 | V1-26 | RESP-API response endpoint | 01, 22 | Sonnet | 120 | `test_xocfg_resp` |
| 5 | V1-27 | TONE-2LANE bring-up mode | 17, 18 | Haiku | 140 | host test + target build |
| 5 | V1-28 | BENCH-CHAIN on-target timing | 17 | Sonnet | 150 | target build + human run |
| 5 | V1-29 | DOCS-V1 user guide | 22-25 | Haiku | docs | - |
| 1 | V1-30 | LOOPBACK-RAW I2S internal loopback self-test (ADR 0024) | - | Sonnet | 330 | host checker test + target build; board run by dispatcher |
| 4 | V1-31 | LOOPBACK-DSP chain through the loopback | 13, 17, 30 | Sonnet | 380 | host model test + board run by dispatcher |

Parallel rule: two cards may run at the same time only if their "Files" lists do not overlap. Shared files that every card touches (`host/CMakeLists.txt`, `firmware/CMakeLists.txt` `-Werror` list, `docs/engineering/task_state.json`, `docs/api.md`) are append-only edits; resolve merge conflicts by keeping both sides. Wave 1 is fully parallel (9 lanes). In wave 2, V1-12 -> V1-13 is sequential; V1-02, V1-14, V1-15, V1-16 run beside it.

### 4.3 Human cards (never executed by an agent; agents only prepare the log template)

| Id | What | Unblocks |
|---|---|---|
| H-ADR | Accept or veto ADR 0015, 0016, 0017, 0019, 0021, 0023 | formal status only (cards proceed under the autonomy grant) |
| H-Q14 | Record the SLAS763C Table 83 AFMT code for I2S and whether Reg 0x29 stays 0 for DAC2 | DAC2 init in V1-18 |
| H-Q19 | Confirm admin button pressed level and LED on level; add to `board_config.h` | adminwin hardware behaviour |
| H-Q20 | Confirm admin connect timeout 120 s and AP channel 1 | Kconfig defaults |
| H-Q15 | Module pin numbers for GPIO11/12/13/15/16, TRM signal numbers for lane 1 | docs only |
| H-STRAPS | PCM1808 breakout MD1=0, MD0=0, FMT=0 checked; log it | aux input UNVERIFIED -> HW-VERIFIED |
| H-BRINGUP | PINWALK, I2CSCAN, LANEOFFSET runs logged in `docs/bringup-log.md` | first audio |
| H-BENCH | Run V1-28 binary, paste numbers | R5 budgets in design.md section 8 |
| H-PROT-DATA | Designer-exported protection values for the real drivers (ADR 0014 section 1) | unmuting real speakers |
| H-LISTEN | -30 dBFS tone through both lanes, speakers disconnected (S3), then real speakers after protection data | v1 release |

## 5. Rules every card inherits (do not repeat in PRs, cite by number)
1. Branch `task/V1-NN-short-name`, commits `V1-NN: ...`, one PR per card, PR body uses `.github/pull_request_template.md` if present, ends with the Claude Code line.
2. Tests first: add the test, build, record the failing output in the PR "Evidence", then implement.
3. New host test: add `add_executable` + `add_test` in `host/CMakeLists.txt` (inside `if(NOT MSVC)` if it uses atomics or pthreads) and add the test name to the card's task in `task_state.json` in the same PR (`tools/check.py` fails otherwise). A reissued deferred test is also removed from `deferred_tests`.
4. New firmware component: `idf_component_register` with `REQUIRES` exactly as the card lists, and add the component name to the `foreach(xover_component ...)` list in `firmware/CMakeLists.txt` (`-Werror`).
5. New public header: the card names its ADR (ADR 0023 unless stated) and the `docs/api.md` section; update both in the same PR (C5, C7).
6. Files named `*_rt.c` obey R1 (no double, no unsuffixed float literals, no malloc/printf/ESP_LOG, no libm calls listed in check.py).
7. Commands before the PR: `python tools/check.py`; `cmake -S host -B host/build && cmake --build host/build && ctest --test-dir host/build --output-on-failure`. Target cards: CI `target-build` must be green; there is no local ESP-IDF in the agent sandbox, so local target results are UNVERIFIED (V2).
8. Label results HOST-VERIFIED / UNVERIFIED. Never HW-VERIFIED.
9. Maximum three implementation attempts (04_execution_protocol.md). Do not change an expected test value to make it pass (V3).
10. If a fact the card needs is missing (pin, register, datasheet value) stop and append a row to `docs/questions.md` (S1).
11. After merge: set the card `state` to `merged` in `task_state.json` (next card PR may do it).

## 6. Decision index (veto map)
| Decision (ADR 0023) | Cards that depend on it |
|---|---|
| D1 DSP task | V1-17, V1-28 |
| D2 input/underrun | V1-06, V1-17 |
| D3 slot/lane, public `tdm_pack.h` | V1-06 |
| D4 mute policy | V1-05, V1-21 |
| D5 config record | V1-03, V1-14 |
| D6 apply/commit | V1-04, V1-21, V1-22 |
| D7 admin commit | V1-21, V1-23 |
| D8 servers/endpoints | V1-09, V1-19, V1-22, V1-23 |
| D9 token | V1-07, V1-15, V1-20 |
| D10 Wi-Fi/console | V1-08, V1-19, V1-20 |
| D11 status | V1-21, V1-22, V1-24 |
| D12 audit | V1-10, V1-16 |
| D13 static checks | V1-01, V1-02, V1-12 |

## 7. Definition of v1 done
All V1 cards merged; CI green (host + four target modes); `docs/bringup-log.md` has human entries for H-BRINGUP, H-STRAPS, H-Q14 DAC2, H-BENCH and H-LISTEN; a real protection block (H-PROT-DATA) committed through the admin window; a 1 h soak with Wi-Fi active shows 0 underruns (design.md section 8).
