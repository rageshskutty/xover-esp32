# Hardware bring-up log (human-maintained evidence)

Agents may add the procedure for a gate, never a result. Results are entered by
the human who ran the measurement. Each entry: date, firmware commit, setup,
instrument, numbers, pass/fail against the gate in docs/PLAN.md.

## Template
- Date:
- Firmware commit:
- Gate / task:
- Setup (amps/speakers disconnected? yes/no):
- Instrument and settings:
- Measured values:
- Result: PASS / FAIL (HW-VERIFIED)
- Notes:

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
