# ADR 0018: Two I2S masters, one per lane, started back to back

- Status: Accepted by the maintainer on 2026-12-01 (stated in the maintainer's message of that date; recorded here by the agent). The decisions are D-LANE1 = L1-B, the 100 us skew budget and the lane 1 pins below. It replaces the I2S1-slave part of ADR 0015 Option A. Nothing in it is HW-VERIFIED.
- Date: 2026-11-30. Rewritten 2026-12-01 with the v4 measurements.
- Task: planning sync in the PR that introduces this text. It changes T29a, T29b, T29c and T33 and adds T39 to T43 (`docs/engineering/03_task_catalog.md`).
- Relates to: ADR 0015
- Evidence: `docs/bench/gate-spike-v4-2026-12-01.md` (maintainer bench logs; not HW-VERIFIED in the V1 sense, because no entry exists in `docs/bringup-log.md`).

## Context
ADR 0015 Option A runs I2S1 as a slave on the BCLK and WS pads that I2S0 drives.
Its two open bench items needed an instrument that was not available. ADR 0018
(first draft, 2026-11-30) proposed two independent masters instead. The v4 bench
run measured the one thing that matters for that choice: how far apart the two
lanes start when the driver enables them one after the other.

## Measured (bench, 2026-12-01; from the v4 note)
- ESP32-S3-WROOM-1 N16R8, ESP-IDF v5.5.6, 240 MHz, two TDM masters, 4 x 32 bit,
  48 kHz, `mclk_multiple` 384.
- Sequential `i2s_channel_enable()` on TX0 then TX1: 10 of 10 cycles passed on
  both lanes (96000 good frames per lane per cycle, 0 bad frames, 0 gaps).
- WS rate 48.000 kHz on both lanes (period 20833 ns, 256 of 256 edges).
- Lane 1 minus lane 0 first WS edge: 12.8 us on 7 of 10 cycles, 12.9 us on 3 of 10.
  Within one cycle the span was at most 12 ns. The offset is deterministic, not random.
- Start skew bound from the software timer: 18.7 us warm, 24.9 us cold (no capture
  build); 27.6 us warm, 33.8 us cold (capture build).
- A start that gates the I2S bus clock (`SYSTEM_I2Sx_CLK_EN`) drops the register
  writes: 0 of 10 cycles passed. Not viable.
- Not measured: BCLK0 against BCLK1 on a scope, DOUT timing at the DAC pins, any
  run with Wi-Fi and the web UI active, start order flipped, an inserted delay.

## Decision (proposed)
1. **Topology.** I2S0 carries the main speakers (DAC0 and DAC1) on DOUT0. I2S1
   carries the subwoofer DAC (DAC2) on DOUT2. Both are masters with their own MCLK,
   BCLK, WS and data pins. DAC2 takes its clocks only from lane 1 pins.
2. **Lane rule.** Channels that share a crossover above about 300 Hz, and any
   stereo pair, must be on the same lane. Splitting such channels needs a new ADR.
3. **Clocks.** Both lanes use the 160 MHz PLL clock source and the same
   `mclk_multiple` (384, MCLK 18.432 MHz), so both run at 48 kHz from the same
   divider setting. Lane 0 is 4 slots x 32 bit (128 BCK, `bclk_div` 3). Lane 1 frame
   length is decision D-LANE1 below.
4. **Start sequence.** Initialise both channels, preload both DMA rings with
   identical silence, then call `i2s_channel_enable()` for I2S0 and then I2S1 back
   to back from one task on core 1 with nothing between the calls. This is the
   sequence that was measured. No private `i2s_ll_*` calls, no arm/fire split of
   `esp_driver_i2s`, no gated start.
5. **Feed.** One block callback fills both rings. Lane 0 gets four channels, lane 1
   gets two. The callback runs in the DSP task and obeys the R rules in AGENTS.
6. **Skew budget (accepted 2026-12-01): 100 us** between lane 0 and lane 1. At the
   80 Hz sub crossover that is 2.9 degrees (360 x 80 x 100e-6). The measured
   12.8 us is 0.37 degrees. The mean offset is a constant, so `sub_delay_us` in the
   design JSON absorbs it. Only the start-to-start variation matters, and it was
   at most 100 ns in the runs.
7. **Bring-up check.** Measure the lane offset once in the product firmware with
   Wi-Fi and the web UI running, using the MCPWM capture as a diagnostic (task T40).
   A result above the budget stops T41 and is reported, not tuned away. A human
   records the result in `docs/bringup-log.md`.

### D-LANE1: lane 1 frame (decided 2026-12-01: L1-B)
- **L1-A, 4 slots x 32 bit TDM (128 BCK).** As in the first draft: DAC2 in slots 0
  and 1, slots 2 and 3 zero, identical dividers on both lanes. No aux input on lane 1.
- **L1-B, 2 slots x 32 bit plain I2S (64 BCK), chosen.** DAC2 carries two channels,
  so 64 BCK is enough, and the repo already notes that one PCM5122 fits a 64-BCK
  frame (`docs/hardware/header-pin-availability.md` section 4a). With
  `mclk_multiple` 384 the lane 1 `bclk_div` is 6 (BCLK 3.072 MHz), so lane rate stays
  48 kHz. Consequences:
  - DAC2 is configured for I2S, not TDM (Reg 0x28 AFMT and ALEN differ from lane 0;
    T29c derives the expected values per lane).
  - A PCM1808 aux ADC can be a slave of lane 1 (64 BCK is one of its accepted slave
    frames per SLES177B as recorded in the header-pin note) with SCKI on MCLK1, and
    its data read by an RX channel on I2S1 (task T42). Strapped MD1 low, MD0 low,
    FMT low; verify the real breakout, many tie these pins high.
  - The IDF full-duplex warning "mclk/bclk ratio 3 too small for the full-duplex rx
    slave (min 4)" seen in v4 belongs to the 128-BCK config. At 64 BCK the ratio is 6.
    UNVERIFIED: not run.

The maintainer chose L1-B. L1-A is kept above only as the rejected alternative.

## Not pursued
GATED start (dropped writes, above). An arm/fire split of `esp_driver_i2s`. I2S1 as
a slave of I2S0 BCK and WS. Private `i2s_ll_*` start calls. Jumpered I2S1 input pads.
Keep these as fallbacks only if a crossover above about 300 Hz is ever split across
lanes (the skew would then matter at about 10.8 degrees at 300 Hz for 100 us).

## What the source says (SOURCE-VERIFIED, ESP-IDF v5.5.6; TRM not re-read)
1. There is no hardware trigger to start both together on the ESP32-S3.
   I2S ETM tasks and the TX sync counter exist on other chips, not on the S3.
2. `i2s_channel_enable()` takes a FreeRTOS mutex and runs TX reset, GDMA reset,
   FIFO reset, GDMA start and `tx_start` before it returns, so it cannot run inside
   a critical section. The v4 data are consistent with the offset following the
   duration of the second call (about 9 to 14 us), not proven.

## Open items and what is UNVERIFIED
- Whether the offset follows the second call's duration (start-order flip and an
  inserted delay were not run). Not needed for the budget.
- Lane offset with Wi-Fi and the web UI active (T40).
- DOUT timing and BCLK0 against BCLK1 at the DAC pins (needs a scope).
- Everything in L1-B: IDF full duplex at 64 BCK, PCM1808 slave sync rule, PCM5122
  I2S register values, shared BCLK1 and WS1 loading with the ADC.
- Pins approved by the maintainer on 2026-12-01 (human-only facts, AGENTS S1): DOUT2
  GPIO15, BCLK1 GPIO11, WS1 GPIO12, MCLK1 GPIO13 and ADC DOUT GPIO16. They enter
  `board_config.h` in T29b (and the ADC pin in T42). Under L1-B the ADC needs no BCK or LRCK pins, so GPIO17 and 18 are
  released. GPIO1, 2, 14 and 47 stay free. Each lane pin gets a 33 ohm series resistor
  at the ESP32 end; keep ADC wires short.
- `CONFIG_ESPTOOLPY_FLASHSIZE` is 8 MB in `firmware/sdkconfig.defaults` while the chip
  is 16 MB. The 8 MB value is a placeholder from the first commit; the maintainer
  confirmed 16 MB on 2026-12-01 (T39).

## Alternatives considered
- ADR 0015 Option A (I2S1 slave on shared pads): hardware frame lock, but untested
  pad state and DOUT1 timing, and the v4 run showed the master-master route works.
- Option B (8 x 16 bit), Option C (8-channel TDM DAC): as in ADR 0015.

## Consequences
Removes the shared-pad risk and the slave-synchroniser data lag. Adds three or four
GPIOs for lane 1 and a constant phase offset between lanes (budget above). Nothing
here is HW-VERIFIED.

If accepted: `board_config.h` (per-lane pins and constants), `tdmout` (two masters,
start order, per-lane config), `hw-pinmap.md`, `dac-wiring-two-lane.md`,
`shield-wiring.md` (T33). The packer stays host-only (T29a). GATE-SPIKE is closed by
the maintainer decision on 2026-12-01; no further spike builds.
