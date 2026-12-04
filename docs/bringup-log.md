# Hardware bring-up log (human-maintained evidence)

Agents may add the procedure for a gate, never a result. Results are entered by
the human who ran the measurement. Exception (ADR 0024): an agent may enter a
LOOPBACK result it captured with tools/hil_loopback.py, labelled
HW-VERIFIED (agent, loopback), with the raw log in docs/bringup-logs/. Each entry: date, firmware commit, setup,
instrument, numbers, pass/fail against the gate in docs/PLAN.md.

TONE mode (V1-27, `CONFIG_XOVER_BRINGUP_MODE_TONE=y`) plays the six bring-up sines
(400, 700, 1100, 1700, 2300, 3100 Hz) at `CONFIG_XOVER_BRINGUP_MAX_DBFS` (never above
-30 dBFS) on all six DAC slots through both I2S lanes, so each DAC channel can be
checked on a scope or a line-level input of at least 1 kOhm (for example a PC sound-card line-in). Never plug headphones into the Adafruit PCM5122 breakout jack (docs/hardware/adafruit-pcm5122-breakout.md: it cannot drive headphones and needs at least 1 kOhm). The DAC mute pin stays low (muted) unless
`CONFIG_XOVER_BRINGUP_TONE_UNMUTE=y`. WARNING (AGENTS S3): run TONE with speakers and
amps disconnected only. The log line `TONE level_dbfs=... dac_boot=... muted=...` repeats every 10 s.

PASSTHRU mode (V2-03, `CONFIG_XOVER_BRINGUP_MODE_PASSTHRU=y`) plays the stereo AUX input (PCM1808) on all three DACs:
input L on slots 0, 2, 4 and input R on slots 1, 3, 5, at no more than `CONFIG_XOVER_BRINGUP_MAX_DBFS` (never above
-30 dBFS) for a full-scale input. Start and recovery ramp up over 20 ms; an input underrun ramps down over 5 ms.
The DAC mute pin stays low unless `CONFIG_XOVER_BRINGUP_PASSTHRU_UNMUTE=y` (100 ms delay, warning logged). WARNING
(AGENTS S3): speakers and amps disconnected only; measure on a scope or a line-level input of at least 1 kOhm, and never
on the Adafruit PCM5122 breakout headphone jack. The log line `PASSTHRU frames=... underruns=... dropped=...
in_peak_dbfs=... write_err=... muted=...` repeats every 10 s. DAC2 is set to plain I2S, 32 bit over I2C (V1-18b).

## Template
- Date:
- Firmware commit:
- Gate / task:
- Setup (amps/speakers disconnected? yes/no):
- Instrument and settings:
- Measured values:
- Result: PASS / FAIL (HW-VERIFIED)
- Notes:

## V1-30 LOOPBACK-RAW internal I2S loopback (agent run, ADR 0024)
- Date: 2026-12-03 11:04 (local)
- Firmware commit: 0ce02ef (V1-30 branch). The build reports `0ce02ef-dirty`; the only uncommitted change was the host-side `tools/hil_loopback.py` fix, committed with this entry. No firmware source differed.
- Gate / task: V1-30 PASS rules (bad = 0, gaps = 0, frames >= 0.99 x 48000 x 59, 47976 <= rate_hz <= 48024, write_err = 0)
- Setup: bare ESP32-S3 (chip rev v0.2, 16 MB flash), USB via CH343 on COM4, nothing on GPIO7/GPIO15, DAC mute pin held low, test pattern peak -36.1 dBFS
- Instrument: firmware self-check, captured by `tools/hil_loopback.py --port COM4 --run-s 60`
- Measured values:
  - lane0: frames 2878819, bad 0, gaps 0, skipped 5748, rate 47999.88 Hz
  - lane1: frames 2878817, bad 0, gaps 0, skipped 2878, rate 47998.68 Hz
  - write_err 0
- Result: PASS (HW-VERIFIED (agent, loopback)). Covers the digital path only: slot mapping, bit-exact data, frame rate and dropped frames.
- Raw log: [bringup-logs/loopback-20261203-1104.txt](bringup-logs/loopback-20261203-1104.txt)
- Notes:
  - The driver warned `the mclk/bclk ratio 3 is too small for the full-duplex rx slave (min 4)` on I2S0. That is MCLK 384 x fs over a 4 x 32-bit TDM BCLK. The product never receives on lane 0, and this run was still bit-exact for 2.88 M frames. Revisit only if lane 0 RX is ever used outside loopback.
  - The CPU ran at 160 MHz (sdkconfig default).

## V1-31 LOOPBACK-DSP chain through the internal I2S loopback (agent run, ADR 0024)
- Date: 2026-12-03 16:19 (local)
- Firmware commit: 5b4ea67 (V1-31b branch with V1-32 merged in). The app version reports `5b4ea67`.
- Gate / task: V1-31 PASS rules. Every level within 0.5 dB of the model (or both below the floor), up ramp >= 19 ms, down ramp >= 4 ms, underrun = resync = tx_timeouts = faults = dropped = 0.
- Setup: bare ESP32-S3 (chip rev v0.2, 16 MB flash), USB via CH343 on COM4, nothing on GPIO7/GPIO15. DAC mute pin held low, DACs not driven, test tone <= -30 dBFS (S2, S3).
- Instrument: firmware self-check, captured by `tools/hil_loopback.py --port COM4 --mode dsp`
- Measured values:
  - 18 levels (6 slots x 100 / 1000 / 5000 Hz): |diff| <= 0.00 dB on every one
  - ramp up_ms=21 down_ms=21
  - up envelope (% of steady level per window): 0 0 1 6 10 14 19 ... 90 95 99
  - stats: blocks=45000 underrun=0 resync=0 tx_timeouts=0 faults=0 dropped=0
  - main_stack_free_min=11404 of 32768 bytes
- Result: PASS (HW-VERIFIED (agent, loopback)). Covers the digital path only: DSP chain levels, ramp envelope and stream health. It does not cover analog output, straps, protection limits, speaker safety or listening.
- Raw log: [bringup-logs/loopback-dsp-20261203-1619.txt](bringup-logs/loopback-dsp-20261203-1619.txt)
- Notes:
  - Before the 32 KB main stack the mode boot-looped (stack overflow, about 21.3 KB used by validate and build).
  - Before V1-32 (ADR 0026) the up envelope jumped 0 -> 54 % in one window (up_ms=9, FAIL): the protection lookahead delayed the signal past the start of the gain ramp. V1-32 holds the gain at 0 for the lookahead latency first.
  - The CPU ran at 240 MHz.

## V2-08c product firmware on the board: console, Bluetooth provisioning, station (agent run, 2026-12-04)

Agent capture on the real board (ESP32-S3-WROOM-1-N16R8, no DACs attached), product firmware
mode NONE built from branch `task/V2-08c-console-start`. This is **not** HW-VERIFIED: it is product
firmware, not LOOPBACK firmware, so ADR 0024 does not apply. Outputs stayed muted throughout (no DAC
attached, FAULT latched by the expected DAC init failure); no signal was played.

| check | result | evidence |
|---|---|---|
| USB console on the native USB port | before this branch: no reply (xocons_start was never called); after: `help` lists all commands, `status` prints `app FAULT engine 0 mute_pin 0 committed 0 seq 0 faults 1 admin 0` | session output, `product-boot-20261204-console-rx10.txt` |
| `prov start` from the console | board rebooted into provisioning mode, advertised `xover-prov-7EC6`, seen by the laptop (Windows, bleak 3.1.0) at -73 dBm | `product-prov-ble-20261204.txt` |
| Bluetooth provisioning from Windows | esp_prov (security 2, user `wifiprov`, code from `prov pop`) sent a test hotspot network; device reported "WiFi state: Connected", got 192.168.137.146, then restarted into normal mode | `product-prov-ble-20261204.txt` |
| station join in normal mode, 10 static RX buffers | FAILED: repeated `m f probe req` / `m f auth` (management frame allocation failed), internal heap free 12659 B after the user AP | session log |
| station join in normal mode, 6 static RX buffers | `sta ip: 192.168.137.200`, `xonet: STA connected` 4.4 s after boot; internal heap free 20755 B, largest block 12288 B after the user AP | `product-boot-20261204-sta-rx6.txt` |
| web page on port 80 (station or user AP) | FAILED: connection refused. `httpd_start` needs a 32768 B internal stack (xoweb SRV_STACK_BYTES) and the largest free internal block is 12288 B, so the server never starts | session output |
| Android and iOS provisioning apps | not tested (no phone in the agent run) | - |

Follow-up: the web server stack does not fit in internal RAM next to Wi-Fi, the audio DMA and the
console. Flash writes from a PSRAM stack assert in ESP-IDF (`esp_task_stack_is_sane_cache_disabled`),
so the stack cannot simply move to PSRAM while handlers commit to flash. Next card: V2-08d.

## V2-08d web server start on the board (agent run, 2026-12-04)

Agent capture on the real board (ESP32-S3-WROOM-1-N16R8, no DACs attached), product firmware mode NONE
from branch `task/V2-08d-web-stack`, plus one LOOPBACK-DSP run. The product rows are **not**
HW-VERIFIED (product firmware, ADR 0024 does not apply). Outputs stayed muted (FAULT latched by the
expected DAC init failure); no signal was played.

| check | result | evidence |
|---|---|---|
| stack used by validate plus build (LOOPBACK-DSP, chunked grid) | `main_stack_free_min=26100 of 32768` (6668 B used), RESULT PASS on every pass. HW-VERIFIED (agent, loopback) for the digital path only | `loopback-dsp-20261204-v2-08d.txt` |
| web server, 10 KB stack, started after Wi-Fi | FAILED: `ESP_ERR_HTTPD_TASK`, internal free 16987 B, largest block 8704 B | `product-boot-20261204-web-late.txt` |
| web server started in step 6 before the user AP, 8 static TX buffers | `xoweb: main server listening on port 80`; internal heap free 24183 B after the user AP, largest block 15872 B | `product-boot-20261204-web-tx8.txt` |
| station join to the laptop test hotspot | not shown: the laptop was on a 5 GHz network and its scan showed no 2.4 GHz network at all (also not the home 2.4 GHz one), so the hotspot did not answer (auth timeout). The V2-08c run joined the same hotspot | `product-boot-20261204-web-tx8.txt` |
| page and API over the user AP `xover-7EC5` | UNVERIFIED: the laptop could not see the 2.4 GHz AP for the same reason | - |

Follow-up: open http://192.168.4.1/ from a phone joined to the user AP, and repeat the station join with
the laptop on 2.4 GHz.

## V2-09b app-style user page on the board (agent run, 2026-12-04)

Agent capture, product firmware mode NONE from branch `task/V2-09b-app-ui`, no DACs attached. Not
HW-VERIFIED (product firmware). Outputs stayed muted (FAULT latched by the expected DAC init failure).

| check | result | evidence |
|---|---|---|
| web server and user AP with the new page, manifest and icon embedded | `xoweb: main server listening on port 80`; user AP up, internal heap free 24359 B, largest block 16384 B | `product-boot-20261204-appui.txt` |
| laptop joins the user AP `xover-7EC5` | the board logged the laptop joining (`join, AID=1` on the USB console at 39.5 s), but Windows never reported the link up and every HTTP request timed out (two tries) | console output, not saved |
| `/`, `/manifest.json`, `/icon.png`, `/api/user` over the user AP | UNVERIFIED (laptop link above); routing is host-tested in `test_route_userap` | - |
| home-screen app mode on iPhone and Android | UNVERIFIED: needs a phone | - |

Follow-up: on a phone, join `xover-7EC5`, open http://192.168.4.1/, add it to the home screen and
check that it opens full screen.

## V2-07v listener volume on the board (agent run, 2026-12-04)

Agent capture, branch `task/V2-07v-volume`, no DACs attached.

| check | result | evidence |
|---|---|---|
| LOOPBACK-DSP with the engine volume stage at its unity default | all six slots at 100, 1000 and 5000 Hz within 0.00 dB of `want`, ramp up 21 ms / down 21 ms, blocks 45000, underrun 0, faults 0, `main_stack_free_min=26108 of 32768`, RESULT PASS. HW-VERIFIED (agent, loopback), digital path only | `loopback-dsp-20261204-v2-07v.txt` |
| product boot restores the volume | `xoapp: volume: -20 dB` (first-boot default), web server and user AP up, internal heap free 24007 B, largest block 15872 B. Not HW-VERIFIED (product firmware) | `product-boot-20261204-vol.txt` |
| `PUT /api/user {"vol_db":N}` and the knob on a phone | UNVERIFIED: the laptop cannot join the user AP (see V2-09b); host-tested in `test_xouser` and against a mock device | - |

## V2-08e mDNS name on the board (agent run, 2026-12-04)

Agent capture, branch `task/V2-08e-mdns`, no DACs attached.

| check | result | evidence |
|---|---|---|
| responder starts after the web server | `xoweb: main server listening on port 80`, `mdns_mem: mDNS task will be created from SPIRAM`, `xoweb: mdns: http://xover.local/`; user AP up afterwards with internal heap free 21003 B, largest block 12800 B (was 24007 / 15872 B before mDNS). Not HW-VERIFIED (product firmware) | `product-boot-20261204-mdns.txt` |
| `http://xover.local/` from a client | UNVERIFIED: the station was not on the home network during the run (no ARP entry on the laptop) and the laptop cannot join the user AP (see V2-09b); Q32 asks for a phone check | - |

## V2-10a USB speaker on the board (agent run, 2026-12-04)

Agent capture, branch `task/V2-10a-usb-audio`, no DACs attached, native USB port to the laptop
(Windows 11), UART on COM4.

| check | result | evidence |
|---|---|---|
| USB stack starts before the source restore | `xousb: USB speaker: UAC1 48 kHz stereo 24-bit, async feedback, FIFO level 294 frames`, then `xoapp: source: aux`; `xousb: host connected` once enumerated. Not HW-VERIFIED (product firmware) | `product-boot-20261204-usb.txt` |
| Windows enumerates the speaker | `Get-PnpDevice`: `MEDIA XOVER speaker` (`VID_CAFE&PID_4010&MI_00`), `AudioEndpoint Speakers (XOVER speaker)`, status OK, no driver installed | `product-boot-20261204-usb.txt` |
| console on UART0 | `cpu_start: GPIO 44 and 43 are used as console UART I/O pins`; `status` on COM4 answers `app FAULT ... mute_pin 0` (FAULT: no DACs) | `product-boot-20261204-usb.txt` |
| internal heap | user AP up with internal heap free 11483 B, largest block 7680 B (21003 / 12800 B before USB, V2-08e). Not a failure; tracked in the V2-10a PR | `product-boot-20261204-usb.txt` |
| audio streamed from the host to the DACs | UNVERIFIED: no DACs fitted, and the app is in FAULT without them. The maintainer's bench setup (2026-12-04): board and DACs on USB power, headphones on the DAC outputs, no amps or speakers; first listen at low device and host volume (S3). Q34 | - |

## V2-10c LOOPBACK-USB on the board (agent run, 2026-12-04)

Agent capture with `tools/hil_loopback.py --mode usb --synth 20`, firmware commit `e997e29` (branch
`task/V2-10c-loopback-usb`), mode `CONFIG_XOVER_BRINGUP_MODE_LOOPBACK_USB`, no DACs attached, DAC
mute pin low, native USB port to the laptop (Windows 11, device "Speakers (XOVER speaker)", host
volume 100 %), console on COM4. Log: [loopback-usb-20261204-synth.txt](bringup-logs/loopback-usb-20261204-synth.txt).

| check | result | evidence |
|---|---|---|
| USB samples equal the file sent (20 s synthetic, 959998 frames hashed) | HW-VERIFIED (agent, loopback): usb_crc 5dc4fe73 = file 5dc4fe73 | log, `[player]` and `taps` lines |
| scaled (-30.1 dB) equals the file >> 5 | HW-VERIFIED (agent, loopback): 5b87d6fd = 5b87d6fd | log |
| TDM slots 0/1 read back bit-exact (DSP passthrough with protection) | HW-VERIFIED (agent, loopback): rx_crc 5b87d6fd, maxdiff 0, clipped 0, peak 233637 (-31.1 dBFS) | log, `RESULT PASS` |
| DSP task and ring | 18563 blocks, underrun 0, resync 0, tx_timeouts 0, faults 0, ring dropped 0 | log, `stats` line |
| USB FIFO | usb_dropped 42 frames: the start gate dropping its excess at the half-level point (ADR 0031 decision 3); outside the hashed span, which matched | log |
| analog output, DACs, listening | not covered (ADR 0024 item 4) | - |

Full song (same day, same firmware, `--no-flash`): a 3 min 50 s stereo song supplied by the
maintainer (44.1 kHz 24-bit WAV, resampled to 48 kHz by `usb_play.py`), with two silent gaps of
about 11 s, so three board results. Log: [loopback-usb-20261204-song.txt](bringup-logs/loopback-usb-20261204-song.txt).

| segment | usb_crc board = file | scaled_crc = rx_crc = file >> 5 | frames | result |
|---|---|---|---|---|
| 0.00-40.99 s | 590c069b | bcde5aa4 | 1967383 | HW-VERIFIED (agent, loopback): PASS, maxdiff 0, clipped 0 |
| 52.00-106.66 s | b3d6fa57 | 00006454 | 2623515 | HW-VERIFIED (agent, loopback): PASS, maxdiff 0, clipped 0 |
| 117.81-198.23 s | 5a74004d | 912bb3c6 | 3860125 | HW-VERIFIED (agent, loopback): PASS, maxdiff 0, clipped 0 |

Over the song: underrun 0, resync 0, tx_timeouts 0, faults 0, ring dropped 0; usb_dropped 138 at the
stream start only (start gate). The first attempts timed out in the tool, not on the board: with
`--no-flash` the board was not reset, and the tool expected one result for a file with gaps. Both
are fixed in this change.

## T40 lane-offset diagnostic (procedure by the agent; result row for the human)

Procedure: build mode `laneoffset` (`CONFIG_XOVER_BRINGUP_MODE_LANEOFFSET=y`),
set `XOVER_LANEOFFSET_WIFI_SSID` / `_PASSWORD` in the local sdkconfig only
(never committed, X2), amps and speakers disconnected (S3), flash, open the
serial monitor, load `http://<ip>/` in a browser a few times during the run.
Copy the per-cycle `WS1-WS0` lines and the `SUMMARY` line. Gate: |WS1-WS0|
<= 100 us on every valid cycle (ADR 0018 decision 6). Above the budget the
firmware stops; T41 stays blocked and the start is not tuned.

| Date | Firmware commit | Wi-Fi connected (y/n) | Web page loaded during run (y/n) | Cycles valid / invalid | WS1-WS0 min / mean / max (ns) | Max in-cycle span (ns) | WS period lane 0 / lane 1 (ns) | Result (PASS / FAIL, HW-VERIFIED) | Name |
|---|---|---|---|---|---|---|---|---|---|
| | | | | | | | | | |

## Protected block and per-output curves (human-owned; required before output enable)

The retired stop-band fields are not authoritative. Record source evidence
for every driver, amplifier, and supply value before deriving any output
curve. Agents must not fill this table with estimates.

| output | driver/model source | xmax_mm | re_ohm | pmax_w | tau_s | min_freq_hz | amp source | vpk_at_0dbfs | clip_v | supply source | curve revision/source |
|---|---|---:|---:|---:|---:|---:|---|---:|---:|---|---|
