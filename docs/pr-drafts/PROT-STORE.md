# PROT-STORE: admin window, protected-block record and P1 lock (ADR 0022)

Branch `task/PROT-STORE`, base `origin/main` e3a96fd. Card: `docs/engineering/07_task_cards_chain_runtime_v1.md` PROT-STORE (T07b).

## What
- **ADR 0022** records the maintainer decision of 2026-12-03 (hold the button, a hidden admin access point appears, connect within a few minutes or it hides; LED shows the window) and the interpretation implemented here, plus the follow-up decision of 2026-12-03 03:40 (open AP, MAC-derived SSID, AP clients only, upload token still required). ADR 0014 section 6 and P3 (including Transport) amended to point at it.
- **`firmware/components/adminwin/`**
  - `admin_window.c` / `admin_window.h`: pure state machine, no ESP-IDF includes. 5 s hold after boot opens; early release aborts; a hold from before boot is ignored until released; connect timeout (Kconfig, default 120 s); 300 s window; single use on commit; second hold closes; 5th auth failure closes; 1/s auth rate limit; AP-start failure closes. Outputs: state, AP on, mute required, LED pattern (off / 5 Hz / 1 Hz). Constant-time `adminwin_secret_equal` (upload token). `adminwin_default_ssid` (`xover-admin-XXXX` from the last two soft-AP MAC bytes), `adminwin_request_on_admin_ap` (request arrived on the AP address from an AP-subnet client), `adminwin_ipv4_from_mapped`.
  - `adminwin_idf.c`: core-0 task, 10 ms button poll, LED driver, open (no Wi-Fi password) hidden-SSID AP, max 1 station; SSID logged with the channel when the window opens; placeholder status page at `/` served only to AP clients on the AP interface (anything else gets the unknown-path 404); mute flag published before the AP starts and cleared after it stops. Event posts for the serial console (T43) and the admin routes (CTRL-API).
  - `Kconfig`: `XOVER_ADMIN_CONNECT_TIMEOUT_S` (default 120, range 10..300), `XOVER_ADMIN_AP_SSID` (default empty = MAC-derived), `XOVER_ADMIN_AP_CHANNEL` (default 1).
- **`firmware/components/protstore/`**
  - `prot_block.c`: protection block from JSON (after `dspchain_cfg_parse`), `prot_block_check_locked` = ADR 0014 P1, exact equality per output id, `E_PROTECT_LOCKED`.
  - `prot_store.c`: versioned record (magic, schema 1, seq, length, CRC-32) in two slots; write inactive slot, read back, compare; newest valid seq wins (wrap-safe); missing, corrupt or ambiguous = `E_NONE` (stay muted).
  - `prot_store_nvs.c`: NVS backend (`xover_prot`, `prot_a`/`prot_b`), commit before return.
- `firmware/main/main.c`: starts the glue in NONE mode only (logs and continues on error; mute pin untouched).
- Docs: `docs/api.md` (2.2c, `E_PROTECT_LOCKED`, sections 4 and 5), `docs/design.md` (sections 6 and 10, replacing the stale drv/amp/supply text), `docs/questions.md` Q19 (open), Q20 (a, b answered by the 03:40 decision; c, d open), task card, `03_task_catalog.md` T07b, `task_state.json` (PROT-STORE `review`, owns the three tests).

## Evidence (HOST-VERIFIED, Windows MinGW gcc + Ninja, local-only `-Wno-error=float-conversion` for MinGW's `isfinite`)
```
$ python tools/check.py
[planning integrity]
  ok   42 task(s), 27 test file(s) accounted for
...
PASS

$ ctest --test-dir host/build-gcc
100% tests passed out of 23

$ host/build-gcc/test_admin_window.exe
PASS: admin window state machine
$ host/build-gcc/test_prot_store.exe
power-loss sweep: 317 cut points, old 308, new 9, other 0
PASS: protected-block record store
$ host/build-gcc/test_prot_lock.exe
invalid fixtures: 35; parse 35, absent 0, extract 0, locked 0, accepted 0
PASS: protection lock (ADR 0014 P1) and S6 rejection
```
Target build (ESP-IDF 5.5.6, `none` mode, `-DXOVER_WERROR=ON`, `adminwin` and `protstore` added to the -Werror list): 
```
EXIT 0
xover_esp32.bin binary size 0xc50f0 bytes. Smallest app partition is 0x300000 bytes. 0x23af10 bytes (74%) free.
Project build complete.
```
(rerun after the open-AP follow-up commit; the first build, before it, was EXIT 0 at 0xc50d0 bytes)

## Tests
- `test_admin_window`: config validation; full hold opens at exactly 5000 ms and acts once per press; early release and a one-sample glitch abort; hold from before boot ignored (three variants); serial arm before boot refused; connect timeout at exactly 120 000 ms, restarted when the station leaves; window timeout at exactly 300 000 ms (also across a uint32 wrap), commit after timeout refused; 5 failures close, 1 s rate limit, count resets per window; single use; second hold closes and does not reopen; AP failure closes; LED levels and duty; constant-time compare cases; default SSID `xover-admin-0BEF` from MAC `24:0A:C4:12:0B:EF` and a too-short buffer; AP-client predicate accepts 192.168.4.2 and .254 on 192.168.4.1/24 and refuses a request on another local address (station/LAN), a peer outside the subnet, the AP, network and broadcast addresses, loopback, AP down, zero or non-contiguous netmask, and the /30 broadcast; IPv4-mapped IPv6 unwrapped, link-local and compat forms refused.
- `test_prot_store`: CRC-32 check value 0xCBF43926; header layout; largest block = `PROT_STORE_RECORD_MAX` (1669 bytes); every single-bit flip of a record rejected; truncation, extension, schema version, NaN/Inf, duplicate or bad ids, bad counts and filter types rejected; alternate slots; corrupt newest falls back; read errors; ambiguous equal-seq pair fails closed and a save resolves it; seq wrap; write failure and read-back mismatch keep the old record; power loss at each of 317 cut points gives old or new, never anything else.
- `test_prot_lock` (S6): extracts `configs/example_2way_sub.json`; an identical upload is accepted; changing ceiling by 1e-10, threshold, release, hold, RMS threshold, tau, `peak_gain_cap_db`, or adding a weighting filter gives `E_PROTECT_LOCKED`; chain-only edits (P2) stay accepted; an explicit default cap equals the omitted one; unprovisioned device rejects every upload; one-ulp change of every field locked; output order ignored; every `configs/invalid/*.json` (35) is rejected on the network path.

## Rules
- S2/S4 not loosened: missing or corrupt record means muted; the window keeps outputs muted; it is armed only by the button or the serial command (no HTTP, JSON, timer path). S6: `test_prot_lock`. X2: the upload token stays an NVS secret with constant-time compare and is required for every commit; the open AP removes only the Wi-Fi password (maintainer decision 2026-12-03 03:40). Residual risk stated in ADR 0022: anyone in range can join during the window and, over plain HTTP, read the token; HTTPS stays an ADR 0014 open decision. C5: new public headers covered by ADR 0022 and `docs/api.md`. S1: no new hardware facts invented; button and LED levels are Q19.

## Deviations (V4)
- ADR 0014 said "no separate NVS limit store"; per the task brief the committed block is now a separate NVS record. ADR 0022 section 3 states the change and why.
- P1 also compares `peak_gain_cap_db` (ADR 0017), which ADR 0014 P1 does not list. Stricter, not looser.
- The serial console command is not implemented (T43); the glue exposes `adminwin_idf_serial_arm()` for it.
- The persistent audit log (ADR 0014 P3) is not implemented; arm and close (with reason) and auth failures go to the serial log only.
- `adminwin_secret_equal` is new; the deferred `test_token_auth.c` (`xoweb_token_equal`, CTRL-API) is untouched.
- Branch merged with `origin/main` 0e963a6 (T33, PR #118) without conflicts; T33 already added `review` to the check.py task states, so that line is no longer part of this diff.
- Merged `origin/main` c993341 (PROT-DSP) to clear the PR conflicts. PROT-DSP took ADR 0021 and questions Q16 to Q18, so this PR's ADR is renumbered to **ADR 0022** and its questions to **Q19** (button/LED levels) and **Q20** (AP details). Conflicts in `docs/api.md` (this PR is now section 2.2c), `docs/questions.md`, the task card table, `firmware/CMakeLists.txt` (-Werror list has both `dspprot` and `adminwin`/`protstore`) and `host/CMakeLists.txt` kept both sides. After the merge: check.py PASS, host 25/25, target build `none` EXIT 0 (0xc50f0 bytes).
- No sanitizer run (MinGW has no ASan); CI runs it.

## Labels
- HOST-VERIFIED: the three host tests, check.py, target compile.
- UNVERIFIED: all hardware behaviour (button level, LED, AP, NVS, HTTP page), no device was flashed.

🤖 Generated with [Claude Code](https://claude.com/claude-code)
