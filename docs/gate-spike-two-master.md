# GATE-SPIKE two-master bench kit

Status: **UNVERIFIED**. The firmware in `tools/gate-spike-two-master/` was written
without an ESP-IDF toolchain. It was syntax-checked against hand-written stub
headers only (so typos and format strings are caught, ESP-IDF API names are not).
It has **not been built with ESP-IDF or run** (AGENTS V2). Nothing here is
HW-VERIFIED. Only a human records results, in `docs/bringup-log.md` (V1).

Authority: ADR 0018 (Proposed) and the GATE-SPIKE section of
`docs/engineering/03_task_catalog.md`. If this page disagrees with either, they win.
This kit replaces `docs/gate-spike.md` only if ADR 0018 is accepted. That page and
`tools/gate-spike/` stay valid for ADR 0015 Option A (I2S1 slave on shared pads).

## What this kit checks (ADR 0018, "Checks without a scope")
Both I2S controllers run as TDM masters with their own MCLK, BCLK, WS and data pins,
identical clock settings, started back to back from one task.

| Check | How | Needs |
|---|---|---|
| Start skew bound | Times each `i2s_channel_enable()` call with `esp_timer` (1 us). Repeats the start 20 times, cycle 0 is the cold start. **A software bound only**: it is the sum of two driver call durations, not the WS0 to WS1 offset. | Serial log only |
| Lane rate equality | Counts WS0 and WS1 rising edges with the pulse counter for 10 s. The rate is a constant 48 000 edges per second after the first partial window; the shortfall against 480 000 comes from that first window, not from a rate error. | Serial log only |
| Pad state | Driver dump of IE and OE for all eight pads, three times. | Serial log only |
| **Phase offset WS1 minus WS0** | One MCPWM capture timer (80 MHz on the ESP32-S3, 12.5 ns per tick) captures the WS0 and WS1 rising edges. Logged for every start cycle, for three start variants (below). `io_loop_back` keeps the output pads driven. | Serial log only |

The two clocks come from the same 160 MHz source and the same fractional divider
settings, so lane-to-lane rate drift is zero by construction and the rate test cannot
fail unless the configuration is wrong. The start order fixes a phase offset, and
nothing in the source says it is repeatable (ADR 0018, point 2). The PHASE lines are
what answers that.

### Start variants
| Variant | What it does |
|---|---|
| A driver | `i2s_channel_enable()` on each lane, 20 cycles (cycle 0 cold). |
| B raw | Both lanes already enabled by the driver. Stop both TX state machines, pulse `tx_reset` on both, then write `tx_start` on both back to back, interrupts off, from IRAM. 20 cycles. Expected software skew about 100 to 250 ns (UNVERIFIED estimate; the capture measures it). |
| B trimmed | Closed loop on a CPU-cycle busy-wait between the two `tx_start` writes (4.2 ns steps at 240 MHz), up to 8 steps, until the measured offset is below one BCLK (162.76 ns). Then 20 more cycles at the final delay to check it holds. |

The busy-wait is never allowed to reach a whole frame, because that would slip a
sample. If the trim wants a negative delay, rebuild with `SPIKE_START_LANE1_FIRST`
flipped.

The raw path does not reset the TX FIFO, so the slot order of DOUT after a raw restart
is not guaranteed. The capture measures WS only; check DOUT on a scope.

### Reading the result
- A and B offsets repeatable to +-100 ns (`PHASE ... REPEATABLE`): ADR 0018 / D1 Option A
  is viable as it stands, and B trimmed shows how far a closed-loop trim gets.
- Offset random per start (`NOT repeatable`): plan the perfboard jumper so I2S1 can be
  slaved to I2S0 BCLK and WS.
- Compare A with B on the same capture to see whether the raw path buys anything.

### What the numbers mean
- The offset is reduced modulo one frame (20.833 us) and centred on zero. The whole-frame
  part is the start skew and cannot be recovered from rising edges alone.
- Each capture holds up to 16 edges per lane. The first WS0 edge is the reference, so a
  lane started more than a frame late still reports the within-frame offset.
- BCLK0 against BCLK1 is not captured: a per-edge capture at 6.144 MHz is not feasible.
  Each lane's WS is aligned to its own BCLK, so the BCLK offset is the WS offset
  modulo one BCLK (the log prints the offset in BCLK units too).
- Audibility, for scale: 29 us is 1.4 samples, about 21 degrees at a 2 kHz crossover,
  about -0.15 dB of summation error. The reason to fix the offset is determinism.

## Safety
No DAC and no amplifier. The kit only toggles eight digital pins. Do not connect
speakers or amps (AGENTS S3).

## Equipment
- Any ESP32-S3 board with 16 MB flash, ESP-IDF v5.5.x, USB cable, eight jumper leads for
  the scope.
- For the firmware checks: nothing else.
- For signal integrity, DOUT behaviour and the actual BCLK frequency: a scope or logic
  analyzer at 500 MS/s or more (BCLK period is 162.76 ns; recommendation, UNVERIFIED).

## Pins (human-only, AGENTS S1)
Copy `tools/gate-spike-two-master/main/spike_pins.example.h` to `spike_pins.h` in the
same folder and check every number. Do not commit `spike_pins.h` (it is in
`.gitignore`). The example values are the ADR 0018 proposal, which is not accepted:

| Define | Example | Net |
|---|---|---|
| `SPIKE_PIN_L0_MCLK/BCLK/WS/DOUT` | 4 / 5 / 6 / 7 | MCLK0, BCLK0, WS0, DOUT0 (DAC0, DAC1) |
| `SPIKE_PIN_L1_MCLK/BCLK/WS/DOUT` | 13 / 11 / 12 / 15 | MCLK1, BCLK1, WS1, DOUT2 (DAC2) |

The build stops with `#error` for any missing define, and the firmware aborts at
start if two pins are equal.

## Build and flash (ESP-IDF PowerShell)
```
cd tools\gate-spike-two-master
copy main\spike_pins.example.h main\spike_pins.h
idf.py set-target esp32s3
idf.py build
idf.py flash monitor
```
A compile error is an author mistake, not a hardware result. Fix it or report it.
`sdkconfig.defaults` sets 16 MB flash (the PR #94 log showed a 2 MB image header on a
16 MB chip) and a 240 MHz CPU. Delete `sdkconfig` after pulling this change so that the
new defaults apply.

API points marked `UNVERIFIED` in `main.c`: `gpio_dump_io_configuration`,
`I2S_CLK_SRC_PLL_160M` on both controllers, `i2s_channel_preload_data` repeating,
pulse counter `accum_count` (requires explicit high/low-limit watch points; configured in
the harness), `io_loop_back` on both the pulse counter and the MCPWM capture channel
(keeps OE set on a pad I2S drives), `gpio_input_enable` leaving OE alone, the MCPWM
capture API names (`mcpwm_new_capture_timer`, `mcpwm_capture_timer_get_resolution`,
`mcpwm_new_capture_channel`, `on_cap` callback, `cap_value`), the `I2S0` / `I2S1`
`tx_conf.tx_start` and `tx_reset` register fields, and that a `tx_reset` pulse realigns
the frame counter.

Build options (add with `-D` or edit `spike_config.h`):
`SPIKE_START_LANE1_FIRST` (0 or 1), `SPIKE_START_CYCLES` (20), `SPIKE_RATE_WINDOW_S` (10),
`SPIKE_SLOT_MASK` (0x0F).

## Expected values (derived from the configuration, not measured)
| Signal | Value | Arithmetic |
|---|---|---|
| WS0, WS1 | 48 kHz | sample rate |
| BCLK0, BCLK1 | 6.144 MHz | 48000 x 32 x 4 |
| Frame | 128 BCK, 20.833 us | 4 x 32; 1 / 48000 |
| MCLK0, MCLK1 | 18.432 MHz | 48000 x 384 |
| Master `bclk_div` | 3 | 384 / 128 |
| WS edges in 10 s | about 480000 | 48000 x 10 |
| Capture tick | 12.5 ns | 80 MHz capture timer |
| Trim target | 162.76 ns | one BCLK |

Pattern per frame (slot 0 to 3): `0x80000001`, `0x00000000`, `0xAAAAAAAA`, `0x0000FFFF`,
on both lanes, so DOUT0 and DOUT2 can be compared on a scope.

## Procedure
1. **Pad state.** Read the three `PAD STATE` dumps. Record IE and OE of BCLK0, WS0,
   BCLK1, WS1 after both are enabled. Each should be driven by its own controller.
2. **Phase offset.** Read the `PHASE` lines and the three `PHASE SUMMARY` lines (A driver,
   B raw, B trimmed) and the `TRIM` lines. Record cycle 0 and the min, mean, max and spread
   of each variant. A `no capture` line means the capture saw too few edges; do not read
   it as an offset.
3. **Start skew bound.** Read the `START` lines. This is the software bound on the driver
   path only. Record cycle 0 and the min, mean, max. ADR 0018: a whole-sample slip needs a
   delay of 20.833 us or more.
4. **Rate equality.** Read the `RATE` lines. ADR 0018: counts equal to within one
   (about 2 ppm over 10 s) is a pass. The firmware prints PASS or FAIL on that rule and
   nothing else. A constant difference of one count carries no phase information. The
   rate in Hz uses the same crystal as the timer, so it only catches gross errors.
5. **Start order.** Rebuild with `SPIKE_START_LANE1_FIRST=1` and repeat 1 to 4.
6. **Scope.** Still needed for signal integrity, DOUT behaviour (including slot order
   after the raw restart) and the actual BCLK frequency. If DAC2 later carries drivers
   crossing above about 1 kHz, ADR 0018 says to measure the phase first or keep ADR 0015
   Option A.

## Results (human fills in; copy the outcome to `docs/bringup-log.md`)
| Item | Expected | Measured | Pass / Fail | Notes |
|---|---|---|---|---|
| Pad IE/OE, BCLK0 WS0 BCLK1 WS1 | each driven by its own lane | | | |
| `bclk_div` warning in init log | none | | | |
| Capture timer resolution | 80 MHz | | | |
| Phase WS1-WS0, A driver, cycle 0 and spread | recorded; repeatable to 100 ns? | | | |
| Phase WS1-WS0, B raw, mean and spread | recorded; repeatable to 100 ns? | | | |
| Trim: converged, final delay in cycles | below one BCLK | | | |
| Phase WS1-WS0, B trimmed, mean and spread | below one BCLK, repeatable | | | |
| Start skew bound, cycle 0 | below 20.833 us | | | |
| Start skew bound, min / mean / max | below 20.833 us | | | |
| WS0 and WS1 counts, 10 s | equal within 1 | | | |
| Phase, order 1 first (rebuild) | recorded | | | |
| DOUT slot order after raw restart (scope) | `0x80000001` first | | | |

## What the result means
Nothing here accepts ADR 0018. The maintainer accepts or rejects it, with the measured
data in the ADR (ADR 0018, Consequences). If rates differ or the phase is not repeatable,
ADR 0018 falls back to ADR 0015 Option A (run `tools/gate-spike/`, or add the perfboard
jumper that slaves I2S1 to I2S0) or Option C.

Not in this kit: the 8 x 32 rejection check, DAC-side probing, a BCLK0 against BCLK1
capture, a test of whether register writes to a clock-gated I2S block are kept (a pre-arm
idea; likely dropped on ESP32-family parts, 10 line readback test would settle it), and any
write to `docs/bringup-log.md`.
