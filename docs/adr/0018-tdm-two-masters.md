# ADR 0018: TDM feed for three PCM5122 with two I2S masters started together

- Status: Proposed (draft written at the maintainer's request on 2026-11-30; not accepted; if accepted it replaces the I2S1-slave part of ADR 0015 Option A)
- Date: 2026-11-30
- Task: none yet. If accepted it changes T29b, T29c and T33 and enlarges GATE-DOUT2.
- Relates to: ADR 0015

## Context
ADR 0015 Option A runs I2S1 as a slave on the BCLK and WS pads that I2S0 drives.
Two parts of it are UNVERIFIED and need an instrument the maintainer does not
have (GATE-SPIKE items 1 and 3): the pad state after both channels are
initialised (IE and OE of BCLK and WS), and the timing of DAC2's data. DOUT1
leaves I2S1 after the slave input synchroniser, so it can lag the shared BCLK
by an unknown fraction of 163 ns and still has to meet the PCM5122 setup and
hold times at the DAC.

## Decision (proposed)
Both controllers are TDM masters. Each lane has its own MCLK, BCLK, WS and data
pins.

- Lane 0 (I2S0): DAC0 and DAC1 on DOUT0, offsets 0 and 64 BCK, as in ADR 0015.
- Lane 1 (I2S1): DAC2 on DOUT2 at offset 0, slots 2 and 3 zero.
- Both use the 160 MHz PLL clock source and identical clock configuration
  (48 kHz, 4 slots x 32 bit, `mclk_multiple` 384, master `bclk_div` 3), so the
  lanes run at the same rate.
- DAC2 takes MCLK, BCK, WSEL and DIN only from lane 1 pins, so its clocks come
  from one divider chain.
- Start: initialise both channels, preload both DMA rings with identical
  silence, then call `i2s_channel_enable()` for both back to back from one task
  at the highest priority, with nothing else started in between.
- Pins (proposal; human-only facts, AGENTS S1): DOUT2 GPIO15, BCLK1 GPIO11,
  WS1 GPIO12, MCLK1 GPIO13, each with a 33 ohm series resistor at the ESP32
  end. GPIO1, 2, 14 and 47 stay free.

## What the source says (SOURCE-VERIFIED, ESP-IDF v5.5.6; TRM not re-read)
1. There is no hardware trigger to start both together. I2S ETM tasks
   (`SOC_I2S_SUPPORTS_ETM`) and the TX sync counter
   (`SOC_I2S_SUPPORTS_TX_SYNC_CNT`) exist on the C5, C6, C61, H2, H21 and P4,
   not on the ESP32-S3.
2. The bus clock enables of both controllers are bits in one register
   (`SYSTEM.perip_clk_en0`: `i2s0_clk_en`, `i2s1_clk_en`), but starting is per
   controller (`tx_clkm_conf.tx_clk_active`, `tx_conf.tx_start`). Which of these
   fixes the BCLK divider phase is not stated in the headers and is not checked.
3. `i2s_channel_enable()` takes a FreeRTOS mutex and, for one channel, runs
   TX reset, GDMA reset, FIFO reset, GDMA start and `tx_start` before it
   returns, so it cannot run inside a critical section. The skew between the
   lanes is about the work the second call does before its `tx_start`. Not
   measured; a few microseconds is a guess.
4. Private `i2s_ll_*` start calls would shrink the gap to about two register
   stores, but they are not a stable API and ADR 0015 avoids them. Not proposed.

## Alternatives considered
- ADR 0015 Option A (I2S1 slave on shared pads): hardware frame lock and one
  extra pin, but the two UNVERIFIED items above.
- Option B (8 x 16 bit), Option C (8-channel TDM DAC), jumpered I2S1 input
  pads: as in ADR 0015.
- Private `i2s_ll_*` start: smaller skew, unstable API.

## Consequences (include measured data when changing a gate)
Removes the shared-pad IE and OE risk and the slave-synchroniser data lag.
Adds three more GPIOs (four for lane 1), a constant phase offset between the
lanes, and a requirement that both lanes use identical divider settings.
Nothing here is HW-VERIFIED.

Phase error is 360 x f x dt:

| dt | at 100 Hz | at 3 kHz |
|---|---|---|
| 5 us | 0.18 deg | 5.4 deg |
| 20.8 us (one sample) | 0.75 deg | 22 deg |

- A whole-sample slip happens if one start is delayed by 20.8 us or more.
  The highest-priority task is the guard.
- Checks without a scope: lane rate equality (count WS0 and WS1 with the pulse
  counter for 10 s; counts equal to within one is about 2 ppm), and an upper
  bound on the start skew (time one `i2s_channel_enable()` call with
  `esp_timer`, 1 us resolution). The phase offset in ns needs a scope.
- DAC2 currently carries the sub channels (`hw-pinmap.md`; the assignment is a
  placeholder). If DAC2 later carries drivers crossing above about 1 kHz,
  measure the offset first or keep ADR 0015 Option A.
- If accepted: `board_config.h` (BCLK1, WS1, MCLK1 and per-lane constants),
  `tdmout` (two masters, start order, no pad fix-up), `hw-pinmap.md`,
  `dac-wiring-two-lane.md`, `shield-wiring.md`. GATE-SPIKE is re-scoped: items 1
  and 3 become lane rate equality and the start-skew bound. T29a is unaffected
  because the packer is identical.
