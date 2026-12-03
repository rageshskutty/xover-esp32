# ADR 0023: Version 1 application integration contract

- Status: proposed, agent-decided under the maintainer autonomy grant of 2026-12-03 ("work autonomously, change any project rule so work runs smoothly"). The maintainer may veto any decision below; a veto re-opens only the cards that cite that decision (`docs/engineering/08_v1_plan_hld.md`, "Decision index").
- Date: 2026-12-03
- Task: PLAN-V1
- Relates to: ADR 0011 (transaction and persistence, open items closed here), ADR 0014 (protection), ADR 0017 (peak gain cap), ADR 0018 (two lanes), ADR 0019 (dspchain), ADR 0021 (dspprot), ADR 0022 (admin window).

## Context
Every component below the application is merged: `dspblocks`, `dspchain` (+ engine), `dspchain_cfg`, `dspprot` (+ cfg), `protstore`, `adminwin`, `tdmout`, `pcm5122`, `audiosrc` (PCM1808), `wavdec`. The remaining work (static check, config store, app state machine, DSP task, network, console, HTTP API, UI) kept stopping on the same open decisions: ring depth and underrun policy (T41), preview/apply/commit ordering (ADR 0011), token and Wi-Fi provisioning (T43), the HTTP endpoint list (CTRL-API) and how the admin server coexists with the normal one. This ADR decides them once, so the v1 task cards (`09_task_cards_v1_core.md`, `10_task_cards_v1_app.md`) contain no open design choice.

Hardware facts are NOT decided here (S1). Everything that needs a datasheet or a measurement stays a human card (H-*).

## Decisions

### D1 DSP task
One FreeRTOS task `xo_dsp`, pinned to core 1, priority 20, stack 6144 bytes (internal RAM). It is the only caller of `dspengine_process`, `tdmout_start`, `tdmout_stop`, `tdmout_write` and `audiosrc_read`. Block = `DSPCHAIN_BLOCK_FRAMES` (64). The loop per block: read input, `dspfeed_process_block`, `tdmout_write(0, ...)`, `tdmout_write(1, ...)`, timeout 20 ms each. A write timeout counts `tx_timeouts` and requests stop (engine ramps down); it is not retried in the same block.

### D2 Input source and underrun policy
v1 input is the PCM1808 aux ADC (`audiosrc`). ADC L goes to input index 0 (L), ADC R to index 1 (R); indices 2..5 are zero. Scaling: `x = (float)s24 * (1.0f / 8388608.0f)`.
- Prefill: after `tdmout_start` and `audiosrc_start` the task waits until `audiosrc` holds at least 128 frames (2 blocks) or 50 ms have elapsed, whichever comes first.
- Short read: if fewer than 64 frames are available, the frames read are used, the rest of the block is zero, `underrun_blocks` is incremented. A block is never repeated.
- Backlog: if more than 1024 frames are queued at the start of a block, frames are read and discarded until 128 remain; `resync_count` is incremented. (ADC and DAC share MCLK1, so this only happens after a stall.)

### D3 Slot to lane map (confirms ADR 0019 Q2)
Engine slot 0..3 are lane 0 words 0..3 (DAC0 L, DAC0 R, DAC1 L, DAC1 R); slots 4..5 are lane 1 words 0..1 (DAC2 L, DAC2 R). `tdm_pack.h` moves from `tdmout/internal/` to `tdmout/include/` (public, C5 covered by this ADR) so the feeder can use it.

### D4 DAC mute pin policy
`XOVER_PIN_DAC_MUTE_N` is high (unmuted) only if all of these hold: a committed protection record is loaded; the active configuration passed full validation; the engine state is `RAMP_UP`, `RUN` or `RAMP_DOWN`; the admin window does not require mute; no fault is latched. Otherwise low. Order:
- unmute: drive the pin high, wait 10 ms, then `dspengine_request_activate` (engine ramps from 0, so the pin edge carries silence);
- mute: `dspengine_request_stop`, wait until the engine reports `MUTED` (at most 100 ms), then drive the pin low. On fault or admin-window open the pin goes low immediately, without waiting.

### D5 Configuration store (closes the ADR 0011 storage items)
Partitions `xocfg_a` (subtype 0x40) and `xocfg_b` (0x41), 64 KiB each, already in `partitions.csv`. Record layout, little endian:

| offset | size | field |
|---|---|---|
| 0 | 4 | magic `0x31464358` ("XCF1") |
| 4 | 2 | schema 1 |
| 6 | 2 | reserved 0 |
| 8 | 4 | seq |
| 12 | 4 | payload length (1..32768) |
| 16 | 4 | CRC-32 (IEEE, `prot_store_crc32`) over bytes 0..15 then the payload |
| 20 | 4 | commit marker: `0xFFFFFFFF` staged, `0x00000000` committed (not in the CRC) |
| 24 | 8 | reserved `0xFF` |
| 32 | n | payload: the configuration JSON bytes exactly as accepted |

Write protocol: erase the inactive slot, write header (marker left `0xFFFFFFFF`) and payload, read back and compare, then program the marker to `0x00000000` (a NOR 1->0 write, no erase). Load: a slot counts only if magic, schema, length, CRC are valid and the marker is `0x00000000`; the higher seq wins (wrap-safe, `(int32_t)(a - b) > 0`); equal seq with different bytes gives "none". A staged record is ignored at boot (ADR 0011 rule 4). Endurance note (not a proof, V3): each commit erases at most 8 sectors of one slot; slots alternate.

### D6 Live apply versus commit (closes ADR 0011 "preview/apply/commit")
- **Apply** (`PUT /api/config`): validate, build into the spare arena, swap at a block boundary (ramp down, swap, ramp up through the engine). No flash write. The applied document becomes the "active, uncommitted" config.
- **Commit** (`POST /api/config/commit`): persists the active document with D5. It never activates anything new, so it needs no owner acknowledgement. Rate limit: one commit per 10 s, otherwise `E_BUSY`.
- **Boot** activates the committed document only.
- Activation acknowledgement timeout 250 ms (ADR 0011 provisional value adopted). On timeout: mute pin low, app enters `FAULT`, report `E_FAULT`.
- `FAULT` is latched until reboot. No API clears it (ADR 0011). `dspengine_clear_fault` is never called by the application.

### D7 Admin-window commit (ADR 0022 order)
Inside an open window, `PUT /admin/config` with a full document: full validation with the P1 comparison waived; `prot_store_save` (record first); then D5 write and marker; then `adminwin_idf_report_commit()` (closes the window). Outputs stay muted while the window is open; after it closes the normal boot-like activation path runs with the new record.

**Amendment (V1-23, public header changes, C5).** The admin handlers live in `xoweb` (xoapp requires adminwin, so adminwin cannot require xoapp). Public additions: `adminwin_idf.h` includes `esp_http_server.h` and gains `adminwin_idf_set_routes(routes, n)` (called once at boot by `xoweb_admin_register`, declared in `xoweb_srv.h`, before `adminwin_idf_start`, so the window works without station Wi-Fi, D10), `adminwin_idf_request_from_ap`, `adminwin_idf_window_usable` and `adminwin_idf_auth_allowed`; `xoapp.h` gains `xoapp_check_admin_token` (token compare without the station limiter; the admin rate limit is `adminwin_auth_allowed`, five failures close the window). Single use is synchronous: `adminwin_idf_report_commit` seals the window before it queues the close, and `xoapp_admin_commit` refuses a sealed window with `E_PROTECT_LOCKED`; an authentication failure that cannot be queued also seals it (fail closed). Gate order of `PUT /admin/config` (pure, `xoweb_admin_gate`): not visible (closed, sealed or not an AP client) 404 like an unknown path, rate limit 409 `E_BUSY`, `Host` and `Origin` 403 `E_AUTH`, token 401 (bad or missing token counts as a failure, `E_BUSY` never does), then body checks and commit. The admin and main servers share one 32 KB document buffer under a lock (no PSRAM); every main-server route except `GET /` and commit takes it (status, config GET and PUT, response), and the loser answers `E_BUSY`. When the window closes, the glue seals it before stopping the AP, so a request in flight at timeout cannot commit.

### D8 HTTP servers and interfaces (amends ADR 0022 port)
- Main server (`xoweb`): port 80, ctrl port 32768, started once the station interface has an IP. Its routes answer only requests whose local address equals the station IP (`xoweb_request_on_sta`); others get the unknown-path answer.
- Admin server (`adminwin_idf`): port **8080**, ctrl port 32769, exists only while the window is open, routes only for AP clients (unchanged predicate). The admin URL logged on open is `http://192.168.4.1:8080/`.
- Endpoints (all JSON, `Content-Type: application/json`, body at most 32768 bytes, depth at most 8):

| method | path | token | body | success |
|---|---|---|---|---|
| GET | `/` | no | - | `index.html` (embedded) |
| GET | `/api/status` | no | - | status object (D11) |
| GET | `/api/config` | no | - | active document bytes, or `{"err":"E_NONE"}` 404 |
| PUT | `/api/config` | yes | config document | `{"ok":true}` |
| POST | `/api/config/commit` | yes | empty | `{"ok":true,"seq":N}` |
| GET | `/api/response?id=<out id>` | no | - | `{"f_hz":[...],"db":[...]}` 983 points |
| GET | `/admin` (8080) | no | - | `admin.html` |
| PUT | `/admin/config` (8080) | yes | config document with protection | `{"ok":true}` |

Errors: HTTP status and body `{"err":"E_..."}`: `E_SCHEMA`/`E_RESOURCE`/`E_RANGE`/`E_UNSTABLE` 400, `E_PROTECT` 422, `E_PROTECT_LOCKED` 423, `E_UNPROVISIONED` 409, `E_AUTH` 401, `E_BUSY` 409, `E_FAULT` 503, `E_TOO_LARGE` 413, `E_MEDIA` 415, `E_NOMEM` 500, `E_IO` 500. No TLS in v1 (LAN only, X5; ADR 0014 HTTPS stays open).

### D9 Upload token (X2)
32 random bytes, NVS namespace `xover_sec`, key `token`. HTTP form: `Authorization: Bearer <64 lower-case hex>`. Set only from the USB console (`token set <64 hex>` or `token gen`, which prints the new token once on the console reply, never through `ESP_LOG`). No token stored: every token route answers `E_AUTH`. Compare with `adminwin_secret_equal`. The main server rate-limits failed tokens to one per second (`E_BUSY` while limited).

### D10 Wi-Fi station and console (T43)
NVS namespace `xover_net`, keys `ssid` (1..32 bytes) and `pass` (0..64 bytes). Module `xonet` owns `esp_wifi`: mode STA when credentials exist, APSTA while the admin window is open, AP only if no credentials and the window is open. The admin glue calls `xonet_ap_start` / `xonet_ap_stop` instead of setting the Wi-Fi mode itself. The USB Serial/JTAG console (`xocons`) accepts, one line each, at most 160 bytes: `help`, `status`, `wifi set <ssid> <pass>`, `wifi clear`, `token set <hex64>`, `token gen`, `token clear`, `admin arm`, `reboot`. The password and token are never echoed or logged. `admin arm` calls `adminwin_idf_serial_arm()` (ADR 0014 P3); no other path arms the window.

### D11 Status object
`GET /api/status` returns exactly these keys: `app` (one of `BOOT`, `UNPROVISIONED`, `NO_CONFIG`, `MUTED`, `RUN`, `APPLYING`, `ADMIN`, `FAULT`), `engine` (`MUTED`, `RAMP_UP`, `RUN`, `RAMP_DOWN`, `FAULT`), `mute_pin` (0 or 1), `committed_seq` (integer or null), `dirty` (true if the active document differs from the committed one), `fault_count`, `underrun_blocks`, `resync_count`, `tx_timeouts`, `admin_open` (bool), `fw` (string from `esp_app_get_description()->version`). No protection values, no secrets.

### D12 Audit log (ADR 0014 P3 audit, size decided)
64 entries of 16 bytes in a ring, NVS namespace `xover_aud`, one blob per entry key `e00`..`e63` plus key `head`. Entry: u32 seq, u32 uptime_s, u8 event, u8 reason, u16 reserved, u32 detail (CRC-32 of the record or config involved, else 0). Events: 1 ARM, 2 DISARM, 3 AUTH_FAIL, 4 PROT_COMMIT, 5 CFG_COMMIT, 6 CFG_APPLY, 7 FAULT, 8 BOOT. Values and tokens are never stored.

### D13 Static protection checks run in C before every activation
PROT-STATIC (ADR 0017 peak-gain cap, combined 96-biquad budget) and PROT-GD (weighting group delay at 20 Hz at most `(L - A) / fs` = 10 ms) run in `xocfg_validate`. Both only add rejections.

## Consequences
- New components: `xocfg` (validate, build, store), `xoapp` (state machine, mute policy, app glue), `dspfeed` (block feeder, RT), `xonet`, `xocons`, `xosec`, `xoaudit`; `xoweb` gets the HTTP API; `adminwin_idf` changes port and Wi-Fi ownership; `tdm_pack.h` becomes public.
- `docs/api.md` gains sections 2.5 to 2.9 and an HTTP table as each card lands (C5, C7).
- The deferred host tests are reissued by cards: `test_config_slot` (V1-03), `test_app_state_machine` (V1-04), `test_token_auth` (V1-07), `test_request_bounds` (V1-09).

## Verification
Planning contract only. Nothing in this ADR is implemented or measured. All hardware behaviour stays UNVERIFIED until a human records it in `docs/bringup-log.md`.
