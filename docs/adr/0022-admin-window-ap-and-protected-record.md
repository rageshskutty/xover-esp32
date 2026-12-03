# ADR 0022: Admin window access point and the committed protected-block record

- Status: accepted (maintainer decisions 2026-12-03, and 2026-12-03 03:40 for the open AP; agent autonomy granted 2026-12-03). Hardware behaviour UNVERIFIED.
- Date: 2026-12-03
- Task: PROT-STORE (T07b)
- Amends: ADR 0014 section 6 (P1 committed block, P3 transport and LED).

## Context
ADR 0014 P3 arms the admin window by a local physical action and leaves the
transport, the LED patterns and the record storage open (T07b). The device
has no wired network; the admin needs a way to reach the device while the
window is open, without exposing the admin routes the rest of the time.

## Maintainer decision (2026-12-03, in substance)
Press and hold a button on the ESP32-S3 for a few seconds and a web page on an
access point becomes available. An admin must connect within a few minutes,
otherwise it times out and the access point is hidden again. The LED shows the
time window in which an admin can attach to this hidden access point.

Follow-up decision (2026-12-03 03:40, in substance): the access point is open,
with no Wi-Fi password, because the hardware button and the timeouts are the
gate. Default SSID `xover-admin-XXXX` (last two bytes of the soft-AP MAC in
hex), overridable in Kconfig, and logged when the window opens so the admin
can find the hidden network. Only devices on the admin AP network may reach
the admin endpoints. The upload token stays required for any commit.

## Decision

### 1. Window and access point (implements ADR 0014 P3)
- Hold `XOVER_PIN_ADMIN_BUTTON` (GPIO0, `board_config.h`) continuously for
  `XOVER_ADMIN_HOLD_MS` = 5000 ms after boot has finished: the window opens.
  Releasing earlier aborts. A press that began before boot finished is ignored
  until it is released (the state machine starts as "held").
- While the window is open a Wi-Fi access point runs with a hidden SSID,
  open authentication (no Wi-Fi password), at most one station, and an HTTP
  server. Outside the window the AP and the server do not exist, so admin
  routes cannot answer at all.
- SSID: `CONFIG_XOVER_ADMIN_AP_SSID` if set (1..32 characters), else
  `xover-admin-XXXX` with XXXX the last two bytes of the soft-AP MAC in
  upper-case hex (`adminwin_default_ssid`). The SSID is not a secret and is
  logged with the channel when the window opens. If it cannot be built the AP
  does not start and the window closes with reason `ap_fail`.
- Network scope: the HTTP server answers an admin request only if it arrived
  on the AP interface (local address = AP address) from a client in the AP
  subnet (`adminwin_request_on_admin_ap`; IPv4-mapped IPv6 is unwrapped, other
  IPv6 is refused). A request from any other interface, for example a future
  station/LAN interface, gets the same answer as an unknown path.
- What the open AP does and does not change: it removes only the Wi-Fi
  password. Every commit inside the window still needs the upload token
  (ADR 0014 P3, AGENTS S4; constant-time compare, 5 failures close the
  window, one attempt per second). Anyone in radio range can join while the
  window is open and read plain-HTTP traffic, including the token, so the
  token protects against a stranger who joins, not against a passive listener
  during the window; HTTPS for the admin routes stays an open decision
  (ADR 0014). The exposure is bounded by the physical arm, the 120 s connect
  timeout, the 300 s window, one station and single use.
- Connect timeout: if no station associates within
  `CONFIG_XOVER_ADMIN_CONNECT_TIMEOUT_S` (Kconfig, default 120 s, at most the
  window length), the AP is torn down and the window closes
  (`connect_timeout`). When the last station leaves, a new connect wait starts.
- The window also closes as ADR 0014 says: first successful commit (single
  use, `commit`), 300 s after opening (`window_timeout`), reboot, a second 5 s
  hold (`second_hold`), and the 5th failed authentication (`auth_fail`). Failed
  attempts are rate-limited to one per second.
- The USB serial arm command stays as in ADR 0014 and opens the same window
  (same AP, same timeouts). The console command itself belongs to T43; the
  glue exposes `adminwin_idf_serial_arm()` for it.
- Outputs stay muted while the window is open (S4): the glue publishes
  "mute required" before it starts the AP and clears it only after the AP is
  down. Unmuting still needs the normal validated path (S2).
- The upload token (X2, per-device NVS secret, provisioning T43) is checked
  by CTRL-API with the constant-time `adminwin_secret_equal`. The admin upload page is CTRL-API/WEB-UI; this ADR
  serves only a placeholder status page at `/`.

### 2. LED patterns (`XOVER_PIN_ADMIN_LED`, GPIO21)
| state | pattern |
|---|---|
| window closed | off |
| open, waiting for a station (connect timer running) | fast blink: 5 Hz, 100 ms on / 100 ms off |
| open, a station is associated | slow blink: 1 Hz, 500 ms on / 500 ms off |

### 3. Committed protected-block record (amends ADR 0014 section 6)
ADR 0014 said the committed block is the one in the active configuration slot
and that there is no separate NVS limit store. This ADR replaces that: the
committed protection block is a separate, versioned binary record in NVS
(namespace `xover_prot`, blob keys `prot_a`, `prot_b`), format in
`prot_store.h`: 20-byte header (magic `XPB1`, schema version 1, sequence
number, payload length, CRC-32 over header and payload) and the parsed block
in fixed little-endian fields.
- Two-slot write: write the slot that does not hold the active record, commit,
  read back and compare; only a complete record with a higher sequence number
  becomes active. Power loss at any byte leaves the old or the new record.
- Load picks the valid record with the newest sequence (wrap-safe). Missing,
  corrupt, or two valid records with the same sequence and different bytes
  load as "none": the device stays muted (S2, ADR 0014 P4).
- The record CRC protects storage bytes only. It is not a protection-object
  CRC in the JSON and does not need canonical JSON (ADR 0014 section 2 stays).
- Why separate: the record is small (at most 1669 bytes), so P1 comparison and
  boot do not depend on re-parsing a 32 KB document, and a corrupt config slot
  cannot silently change the committed limits.
- P1 compares parsed values exactly (`prot_block_check_locked`): per output
  id, weighting filters in order, `peak_threshold_dbfs`, `hold_ms`, thermal
  stages in order, `release_ms`, `ceiling_dbfs`, and also `peak_gain_cap_db`
  (ADR 0017; omitted means the schema default 18 dB). Output order does not
  matter. No committed record means every network upload is
  `E_PROTECT_LOCKED`.
- At activation the configuration's protection block must equal the record
  (CFG-LIFECYCLE); a mismatch keeps the outputs muted. A commit inside the
  window writes the record first, then the configuration slot.

## Consequences
- New components `adminwin` (pure state machine `admin_window.c`, ESP-IDF glue
  `adminwin_idf.c`) and `protstore` (`prot_block.c`, `prot_store.c`, NVS
  backend `prot_store_nvs.c`). Host tests `test_admin_window`,
  `test_prot_store`, `test_prot_lock`.
- `main.c` starts the glue in the NONE bring-up mode only.
- Wi-Fi bring-up and AP mode moved to the `xonet` component, and the admin httpd listens on port 8080: see ADR 0023 D8.
- Open: the persistent audit event log size, HTTPS for the admin routes,
  whether the serial arm command stays in production builds (ADR 0014), the
  button active level and LED polarity in `board_config.h` (Q19), connect
  timeout and AP channel (Q20 c, d). SSID naming and the Wi-Fi password were
  answered by the 03:40 decision (Q20 a, b).

## Verification
HOST-VERIFIED: state machine, default SSID, AP-client predicate, record
store and P1 comparison (host tests).
UNVERIFIED: everything on hardware (button, LED, AP, NVS, HTTP).
