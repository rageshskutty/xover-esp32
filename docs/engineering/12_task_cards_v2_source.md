# V2 task cards: user controls (ADR 0028)

ADR 0028 was approved by the maintainer on 2026-12-03 (Q24) and amended the same day: the source
is selected on the web page only, so V2-04 is dropped and the prompt is removed from V2-05.
V2-05 is open; the others follow in order.

## V2-04 SRC-CLICK: dropped
Withdrawn by the maintainer on 2026-12-03 (ADR 0028 amendment). No source button.

## V2-05 SRC-SELECT: source list and selection
- **Sonnet, ADR 0028 (amended). Branch `task/V2-05-src-select`. Est. 150 LOC.**
- **Read only:** ADR 0028; `firmware/components/xoapp/xoapp_idf.c` (transactions, mute rules); `firmware/components/dspfeed` (input feed); `firmware/components/xoweb` (routes, token check).
- **Create:**
  - the source table `{id, name, available()}`, with one entry `aux`;
  - selection by id, with a ramp down and up through the engine (S7) when the source changes;
  - NVS persistence (`xover_app`/`src`), restored at boot;
  - the pure parse and apply of the `src` field for `/api/user` (the route itself is V2-06).
- **Tests (host):**
  - the table skips unavailable entries;
  - an unknown or unavailable source gives `E_RANGE` and nothing changes;
  - the stored id restores; a missing or unknown stored id falls back to the first available source;
  - selecting the current source is a no-op (no ramp).
- **Docs:** api.md (`src` field), user guide section.
- **Rules:** S2, S7, X3, C2, C5, C7, V1, V2.

## V2-06 USER-AP: user access point and user routes
- **Sonnet, depends on V2-05. Branch `task/V2-06-user-ap`. Est. 250 LOC.**
- **Read only:** ADR 0028 decision 4; `xonet` (`xonet_ap_start`/`stop`); `adminwin_idf.c` (AP hand-over); `xoweb` (route table, `xoweb_req.c` pure checks); `xosec_nvs.h`.
- **Create / change:**
  - user AP start and stop, WPA2-PSK, SSID `xover-XXXX`;
  - passphrase in NVS `xover_sec`, generated at first boot;
  - console commands `userap set|show|off|on`;
  - hand-over: the admin window stops the user AP before it starts the admin AP, and the user AP restarts after the window closes;
  - `GET`/`PUT /api/user` on both servers;
  - the user panel in index.html;
  - a log of the internal heap with the user AP up.
- **Tests (host, pure):**
  - `/api/user` body parse and bounds: unknown keys, out-of-range values, partial updates;
  - a hand-over state machine where the user AP and admin AP are never both requested, and the user AP comes back after the window closes for every close reason;
  - rate limit of 4 per second;
  - admin routes are never registered on the user AP server.
- **Evidence (human, board):** internal heap with AP+STA and a client connected.
- **Rules:** S4, X2, X3, X5, C5, C7, V1, V2.

## V2-07v USER-VOL: listener volume (split from V2-07)
- **Maintainer, 2026-12-04:** "proceed with any task, keep the questions (for example EQ)". Volume
  needs no EQ decision (ADR 0028 decision 5 already fixes -60..0 dB in 1 dB steps), so it ships first.
- **Create / change:** `dspengine_set_volume` (engine gain after the chain, before protection,
  ramped `DSPENGINE_VOL_RAMP_FRAMES`); `vol_db` in `PUT`/`GET /api/user`; NVS `xover_app`/`vol_db`
  with a delayed write; the knob on the user page sends it (at most about 3 per second).
- **Tests (host):** `test_dspengine_volume` (unity default, ramp >= 5 ms down and >= 20 ms up,
  monotonic, no jump on a new target mid-ramp, the ceiling still clamps, an unprotected chain is
  still refused, S6); `test_xouser` (`vol_db` range, type, duplicate, whole dB, GET body).
- **Rules:** S5, S6, S7, R1, R2, R4, C5.

## V2-08e mDNS name xover.local
- **Maintainer, 2026-12-04:** "i recommend a easy name like xover.local for the web page".
- **Create / change:** the mDNS responder (`espressif/mdns` 1.15.1, ADR 0030) starts after the main
  web server: host `xover`, service `_http._tcp` port 80; task and buffers in PSRAM, core 0.
- **Tests:** none on the host (IDF glue only, no logic). Target build with `-Werror`; boot log shows
  `mdns: http://xover.local/` and the internal heap after start; name lookup from a client is
  UNVERIFIED until a phone or laptop on the same network opens the page.
- **Rules:** X4 (licence, pin, ADR), X5 (UDP 5353 multicast, local link), R1-R4 untouched.

## V2-10a USB speaker (UAC1, 48 kHz stereo 24-bit)
- **Maintainer, 2026-12-04:** "go ahead with USB audio first, then config drive".
- **Create / change (ADR 0031):** component `xousb` (TinyUSB `espressif/tinyusb` 0.21.0~6, UAC1
  descriptors, async feedback, feature unit mute and volume); pure helpers `usbpcm` (unpack,
  start gate, ramped gain, volume clamp); `audiosrc_set_pull`; source `usb` in `xosrc`; xoapp starts
  USB before the source restore and switches the pull function only while the engine is stopped or
  muted; console on UART0 when `CONFIG_XOVER_USB_AUDIO`.
- **Tests (host):** `test_usbpcm` (24-bit unpack and sign, gate prime, drop and underrun, volume
  clamp and rounding, ramp length >= S7 minimums, NaN target); `test_xosrc` (usb unavailable by
  default, available after `xosrc_set_usb_available`). Target build with `-Werror`; on the board
  the boot log shows the USB start and Windows lists "XOVER speaker". Audio out of the DACs is
  UNVERIFIED (no DACs fitted, S3).
- **Rules:** S2, S5, S7 (ramps on host volume and on the source switch), R1-R4 (core 0 only),
  X4 (licence, pin, ADR), X5 (no network traffic), C5 (ADR 0031, api.md).

## V2-10c LOOPBACK-USB self-test (ADR 0024 amendment 2)
- **Maintainer, 2026-12-04:** "test usb audio in loopback mode from pc to the usb to the i2s in tdm
  and read back play a full song".
- **Create / change:** bring-up mode `CONFIG_XOVER_BRINGUP_MODE_LOOPBACK_USB`
  (`bringup_loopback_usb.c`, `lbusb_meter`, fixture `configs/examples/loopback_usb.json`); the
  ring-paced audiosrc producer and the tdmout loopback also in this mode; `tools/usb_play.py`
  (winmm player, CRCs of the samples sent); `tools/hil_loopback.py --mode usb`. Fix the api.md and
  ADR 0031 wording of the unpack format (signed 24-bit, not left-justified).
- **Tests (host):** `test_lbusb_meter` (CRC equals zlib, chunking and leading/trailing silence do
  not change it, one changed sample does, edges). Target build of the mode with `-Werror`. On the
  board: `hil_loopback.py --mode usb` PASS with the synthetic signal and, if the maintainer shares
  one, a full song; label HW-VERIFIED (agent, loopback), digital path only.
- **Rules:** S2 (mute pin untouched), S3 (-30.1 dB shift), R1-R4 (DSP task unchanged), V1 (ADR 0024).

## V2-11 Documented configuration template on the admin page
- **Maintainer, 2026-12-04:** "in the admin page there shall be a fully documented template json
  ready to download with all the configuration parameters and example configurations as required;
  this should help create a new file from the template and also reveal all the parameters and its
  range of values or array of values etc".
- **Opus. Branch `task/V2-11-config-template`. ADR 0032.**
- **Format (ADR 0032):** `web/config-template.jsonc`, JSON with whole-line `//` comments only;
  deleting the comment lines gives strict JSON. Strict copy: `configs/example_template.json`.
- **Create / change:**
  - `tools/gen_config_template.py`: generates both files from `configs/schema.json` (type, unit,
    range, enum, array limits, default) plus one line of prose per key; `--check` mode;
  - `tools/check.py` step "config template" (stale file, key without prose, prose without key,
    example not using every key);
  - `GET /admin/template.jsonc` on the admin server (flash constant, attachment), link and
    "Download as plain JSON" on `web/admin.html`;
  - docs/api.md (route), docs/user-guide.md (admin section).
- **Tests:** `tools/test_gen_config_template.py` (in CI: committed files current; stripped template
  passes schema and semantics; every key documented and used; ranges and enums come from the
  schema; a new key without prose, a removed key and a changed range are caught; every protection
  key is marked as an example); `test_xocfg_validate` (template accepted in admin mode, then
  protection-locked in network mode, S6); `test_dspchain_cfg` parses and builds it with the other
  examples. Target build with `-Werror`. The download on the board is UNVERIFIED unless run.
- **Rules:** S1 and S4 (protection values are examples, marked; the lock is unchanged), S6, C2 (no
  DSP code), C5 (ADR 0032, api.md), C7, X3 (no new network input).

## V2-12 Home Wi-Fi setup from the user AP page
- **Maintainer, 2026-12-04:** asked how to give the device the home Wi-Fi from Apple, Android,
  Windows, Mac and Linux alike, then "Yes, add it" to a Wi-Fi form on the user AP page.
- **Opus. Branch `task/V2-12-wifi-web`. ADR 0033.**
- **Create / change:**
  - `xoweb_wifi.c/.h` (pure): body check, constant-time setup code compare, 5-try lockout;
  - `GET`/`PUT /api/wifi` on the user AP table only (`xoweb_req.c`), handlers in `xoweb_user_idf.c`
    (setup code = `xoprov_pop_get`, store with `xosec_nvs_wifi_set`, join with `xonet_sta_reload`);
  - `xonet`: `xonet_sta_configured`, `xonet_sta_reload`, and the disconnect reason in the log;
  - `web/index.html`: Home Wi-Fi card, shown only when `GET /api/wifi` answers;
  - docs/api.md, docs/user-guide.md (6.0).
- **Tests:** `test_xoweb_wifi` (valid bodies; every length bound; unknown, missing, duplicate and
  wrong-type keys; ` `; output wiped on reject; code compare; lockout, S6);
  `test_route_userap` (routes on the user AP table only, never on the station or admin table, no
  token, 512-byte cap). Target build with `-Werror`. On the board UNVERIFIED unless run.
- **Rules:** S2 and S4 untouched (no audio, output or protection path), S6 (xoweb is a CODEOWNERS
  path: rejected bodies and wrong codes store nothing), X2 (no secret logged or returned, buffers
  wiped), X3 (512-byte body, strict keys; the 64-character password is the ADR 0033 deviation), C5.

## V2-13 Open setup network `xover-connect` (captive page)
- **Maintainer, 2026-12-04:** "This current setup is difficult"; accepted ("Ok") an open setup
  network whose page opens by itself, without the user AP passphrase or a setup code.
- **Opus. Branch `task/V2-13-setup-portal`. ADR 0034.**
- **Create / change:**
  - `portal_plan.c/.h` (pure, xouserap): when the setup network opens and closes, the DNS answer,
    the scan list (merge, sort, JSON);
  - `userap_plan`: the setup network in the soft-AP hand-over (admin window > setup > user AP);
  - `xouserap_idf.c`: the setup task (triggers, DNS on UDP 53, scan, close after save, join);
  - `xonet_ap_start_setup` (open, visible, 1 client, APSTA, station retries held);
  - xoweb: the portal route table (`GET /`, `GET /api/scan`, `PUT /api/setup`, other GETs `302`),
    `xoweb_wifi_parse_setup`; `web/setup.html`;
  - `prov_gesture`: hold 2 s, release, wait 3 s opens the setup network; `adminwin`: LED fast blink
    in setup, steady when the station is connected; console `userap setup`;
  - docs/api.md, docs/user-guide.md, docs/design.md.
- **Tests:** `test_portal_plan` (triggers, timeouts, re-arm; DNS answers and rejected queries;
  scan merge and JSON escaping), `test_userap_plan` (setup in the hand-over), `test_route_userap`
  (portal table, pick table), `test_xoweb_wifi` (setup body), `test_prov_gesture` (portal event),
  `test_xocons_parse`. Target build with `-Werror`. On the board UNVERIFIED unless run.
- **Rules:** S2, S4, S7 untouched (no audio, output or protection path; the setup table serves no
  configuration route), S6 (rejected bodies store nothing), X2 (password never logged), X3 (512-byte
  body, strict keys, bounded DNS parse), C5 (ADR 0034).

## V2-10b USB config drive
- **Maintainer, 2026-12-04:** "can we copy the json to the file system using usb if i connect it
  to laptop and configure esp32"; to follow V2-10a.
- **Opus, depends on V2-10a. Branch `task/V2-10b-usb-config-drive`.** Detailed 2026-12-05 (ADR 0039).
- **Create / change:** pure `cfgdisk` (FAT12 RAM volume: format with README.TXT, config.json and
  RESULT.TXT; bounded reader that finds config.json however the host rewrote the volume);
  `xousb_drive.c` (TinyUSB MSC callbacks, 192 KB volume in PSRAM, no medium until published and
  from eject until the next publish, UNIT ATTENTION after a publish); MSC interface 2 in the
  descriptor (EP 0x02/0x82), `bcdDevice` 1.01, Kconfig `XOVER_USB_CONFIG_DRIVE`; xoapp publishes the
  active config at boot and, on eject, applies a changed config.json through `xoapp_apply` (network
  mode, protection lock S4) and `xoapp_commit`, then publishes it again with RESULT.TXT.
- **Tests (host):** `test_cfgdisk`. The S6 rejection of a changed protection block is the network
  path the drive reuses (`test_prot_lock`, `test_xocfg_validate`, `test_request_bounds`).
- **Board check:** Windows shows the drive with config.json; copy a changed file, eject, the drive
  comes back with RESULT.TXT, the boot log shows the apply result; an unchanged file gives no apply.
- **Rules:** S2, S4, S5 (same validation as the network), X1/X3 (untrusted image, 32 KB bound),
  R3 (PSRAM only on core 0), C5 (ADR 0039, api.md).

## V2-07 USER-EQ: listener EQ (split into V2-07c and V2-07d)
- **Decisions 2026-12-04 (questions.md):** Q26 range -6/+3 dB in five steps; Q28 plain fixed filters first; Q29 Sub level Off..+3 dB; Q30 styles as previewed, Night manual and without a volume change (schedule is V2-19); Q31 loudness is V2-18. Q27 (2026-12-05): the nine named controls plus an "Advanced" panel with three parametric bands (20 Hz to 20 kHz, Q 0.5 to 4, -6 to +3 dB in 0.5 dB steps, off by default), in the same user layer and compensation.
- **Split 2026-12-05 (C1, reviewable size):** V2-07c is the DSP side (design on core 0, engine stage on core 1); V2-07d is the app side (`/api/user`, NVS, the EQ page). V2-07d depends on V2-07c.

## V2-07c USER-EQ-DSP: listener EQ design and engine stage
- **Opus. Branch `task/V2-07-listener-eq`. ADR 0037 (header change, C5); ADR 0028 decision 5 amended.**
- **Create / change:**
  - `usereq` component (core 0, double): eight fixed character filters (Rumble low shelf 40 Hz, Punch 60 Hz, Body 150 Hz, Boxiness 350 Hz, Mids 900 Hz, Presence 2.5 kHz, Sibilance 6.5 kHz, Air high shelf 10 kHz), five steps -6, -3, 0, +1.5, +3 dB; Sub level Off, -6, -3, 0, +1.5, +3 dB; three parametric bands; the neighbour limit (boosts scaled until the combined curve is <= +3 dB on the protection grid) and the pre-volume `-max(0, peak + max(0, sub))`;
  - `dspengine_set_eq`: 11 sections on input channels 0 and 1 before the chain, the pre-volume and Sub level folded into the per-slot listener volume ramps, coefficient changes faded over DSPENGINE_EQ_FADE_FRAMES and ordered so the level is never above the flat level at either end of a change;
  - WCET entry in design.md section 8 (UNVERIFIED until measured on the board).
- **Tests (host):** each filter equals its `dspblocks` designer; scipy golden values; a seeded sweep of settings never peaks above +3 dB and never above 0 dB after the pre-volume; flat settings give identity sections; engine: flat passthrough, EQ applied on channels 0 and 1 only, ramp down before a boost, Sub Off ramps the sub slots to 0, invalid input rejected, protection still runs last and an unprotected chain is still rejected (S6).
- **Rules:** S5, S6, S7, R1 to R5, C2, C5.

## V2-07d USER-EQ-APP: EQ settings, storage and sub outputs (ADR 0038)
- **Opus, depends on V2-07c. Branch `task/V2-07d-eq-page`.** Split 2026-12-05: the page moved to V2-07e.
- **Create / change:** `xoeq` (styles, the `eq` object, NVS record, sub outputs); `eq` in `/api/user`
  (bounded, X3; body limit 640 bytes); NVS `xover_app`/`eq` saved after 3 s without a change; outputs
  low-passed at or below 200 Hz get the Sub level; design scratch and result in PSRAM; retry of
  `dspengine_set_eq` while busy; the 32 KB active configuration text moves to PSRAM so the setup
  network still has internal RAM (it crashed at soft-AP start without that).
- **Board check:** `userap setup` after a reboot, three times, no crash, internal heap after
  setup-up logged; boot log shows `EQ: on, flat`.
- **Tests (host):** `test_xoeq` (styles map to the documented steps, parse and bounds, JSON round trip,
  NVS record round trip and corruption, sub outputs), `test_xouser`, `test_route_userap` (641 bytes still
  rejected).

## V2-07e USER-EQ-PAGE: the EQ page
- **Depends on V2-07d. Branch `task/V2-07e-eq-page`.**
- **Create / change:** `web/index.html`: the Sound card on the main page and the EQ page of
  docs/requirements.md "How it looks" (style chips, EQ on/off, the nine controls with worded steps, the
  Advanced panel with three bands), using `GET`/`PUT /api/user` `eq` (ADR 0038). No external resources (X5).
- **Tests:** a host check that the page only sends keys and ranges `xoeq_parse` accepts.
- **Done 2026-12-05:** the page takes its styles, presets, step and band ranges from one JSON block
  (`<script type="application/json" id="eqspec">`); `test_index_eq` checks every edge of it against
  `xoeq_parse`, that one step beyond is rejected, that the presets equal `xoeq_style_steps`, and that
  the largest body the page can send fits 640 bytes. Volume and EQ share one sender (at most about
  3 PUTs a second, the device allows 4); picking a style drops queued steps so the style is not
  turned into Custom by an older slider move.
