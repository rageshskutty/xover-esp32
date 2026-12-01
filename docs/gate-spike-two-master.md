# GATE-SPIKE two-master bench kit

Status: **UNVERIFIED**. The firmware in `tools/gate-spike-two-master/` was written
without an ESP-IDF toolchain. It was syntax-checked against hand-written stub
headers only (so typos and format strings are caught, ESP-IDF API names are not).
It has **not been built with ESP-IDF or run** (AGENTS V2). Nothing here is
HW-VERIFIED. Only a human records results, in `docs/bringup-log.md` (V1).

GATE-SPIKE was closed by the maintainer on 2026-12-01 (`docs/bench/gate-spike-v4-2026-12-01.md`); this kit is kept as reference only.

Authority: ADR 0018 (Proposed) and the GATE-SPIKE section of
`docs/engineering/03_task_catalog.md`. If this page disagrees with either, they win.
This kit replaces `docs/gate-spike.md` only if ADR 0018 is accepted. That page and
`tools/gate-spike/` stay valid for ADR 0015 Option A (I2S1 slave on shared pads).

## What this kit checks (ADR 0018, "Checks without a scope")
Both I2S controllers run as TDM masters with their own MCLK, BCLK, WS and data pins,
identical clock settings, started back to back from one task.

| Check | How | Needs |
|---|---|---|
| Start skew upper bound | Times each `i2s_channel_enable()` call with `esp_timer` (1 us). Repeats the start 20 times, cycle 0 is the cold start. | Serial log only |
| Lane rate equality | Counts WS0 and WS1 rising edges with the pulse counter for 10 s. | Serial log only |
| Pad state | Driver dump of IE and OE for all eight pads, three times. | Serial log only |
| Phase offset between lanes in ns | Not measured by firmware. | Scope or logic analyzer |

The two clocks come from the same 160 MHz source but each controller has its own
divider chain. The lanes are not hardware locked. The start order fixes a constant
phase offset, and nothing in the source says it is repeatable (ADR 0018, point 2).

## Safety
No DAC and no amplifier. The kit only toggles eight digital pins. Do not connect
speakers or amps (AGENTS S3).

## Equipment
- Any ESP32-S3 board, ESP-IDF v5.5.x, USB cable, eight jumper leads for the scope.
- For the serial-only checks: nothing else.
- For the phase offset: a scope or logic analyzer at 500 MS/s or more (BCLK period is
  162.76 ns; recommendation, UNVERIFIED).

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
API points marked `UNVERIFIED` in `main.c`: `gpio_dump_io_configuration`,
`I2S_CLK_SRC_PLL_160M` on both controllers, `i2s_channel_preload_data` repeating,
pulse counter `accum_count` (requires explicit high/low-limit watch points; now configured in the harness) and `io_loop_back`
(keeps OE set on a pad I2S drives), and `gpio_input_enable` leaving OE alone.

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

Pattern per frame (slot 0 to 3): `0x80000001`, `0x00000000`, `0xAAAAAAAA`, `0x0000FFFF`,
on both lanes, so DOUT0 and DOUT2 can be compared on a scope.

## Procedure
1. **Pad state.** Read the three `PAD STATE` dumps. Record IE and OE of BCLK0, WS0,
   BCLK1, WS1 after both are enabled. Each should be driven by its own controller.
2. **Start skew.** Read the `START` lines. Record cycle 0 and the min, mean, max of the
   upper bound. ADR 0018: a whole-sample slip needs a delay of 20.833 us or more. The
   printed number is the sum of both calls, so it is a conservative bound. If it
   reaches one sample the kit warns, and the scope decides.
3. **Rate equality.** Read the `RATE` lines. ADR 0018: counts equal to within one
   (about 2 ppm over 10 s) is a pass. The firmware prints PASS or FAIL on that rule and
   nothing else. The rate in Hz uses the same crystal as the timer, so it only catches
   gross errors.
4. **Start order.** Rebuild with `SPIKE_START_LANE1_FIRST=1` and repeat 1 to 3.
5. **Phase offset (scope).** Trigger on WS0 rising, measure the delay to WS1 rising and
   DOUT0 to DOUT2. Reboot 10 times and record the spread, for each start order. If DAC2
   later carries drivers crossing above about 1 kHz, ADR 0018 says to measure this
   first or keep ADR 0015 Option A.

## Results (human fills in; copy the outcome to `docs/bringup-log.md`)
| Item | Expected | Measured | Pass / Fail | Notes |
|---|---|---|---|---|
| Pad IE/OE, BCLK0 WS0 BCLK1 WS1 | each driven by its own lane | | | |
| `bclk_div` warning in init log | none | | | |
| Start skew bound, cycle 0 | below 20.833 us | | | |
| Start skew bound, min / mean / max | below 20.833 us | | | |
| WS0 and WS1 counts, 10 s | equal within 1 | | | |
| Phase offset WS0 to WS1, order 0 first | recorded, constant | | | |
| Phase offset WS0 to WS1, order 1 first | recorded, constant | | | |

## What the result means
Nothing here accepts ADR 0018. The maintainer accepts or rejects it, with the measured
data in the ADR (ADR 0018, Consequences). If rates differ or the skew can slip a sample,
ADR 0018 falls back to ADR 0015 Option A (run `tools/gate-spike/`) or Option C.

Not in this kit: the 8 x 32 rejection check, DAC-side probing, a firmware measurement of
the phase offset in ns, and any write to `docs/bringup-log.md`.
