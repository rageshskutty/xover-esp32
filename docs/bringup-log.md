# Hardware bring-up log (human-maintained evidence)

Agents may add the procedure for a gate, never a result. Results are entered by
the human who ran the measurement. Exception (ADR 0024): an agent may enter a
LOOPBACK result it captured with tools/hil_loopback.py, labelled
HW-VERIFIED (agent, loopback), with the raw log in docs/bringup-logs/. Each entry: date, firmware commit, setup,
instrument, numbers, pass/fail against the gate in docs/PLAN.md.

TONE mode (V1-27, `CONFIG_XOVER_BRINGUP_MODE_TONE=y`) plays the six bring-up sines
(400, 700, 1100, 1700, 2300, 3100 Hz) at `CONFIG_XOVER_BRINGUP_MAX_DBFS` (never above
-30 dBFS) on all six DAC slots through both I2S lanes, so each DAC channel can be
checked on headphones or a scope. The DAC mute pin stays low (muted) unless
`CONFIG_XOVER_BRINGUP_TONE_UNMUTE=y`. WARNING (AGENTS S3): run TONE with speakers and
amps disconnected only. The log line `TONE level_dbfs=... dac_boot=... muted=...` repeats every 10 s.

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
