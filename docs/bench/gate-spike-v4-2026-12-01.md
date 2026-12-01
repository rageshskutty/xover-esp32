# GATE-SPIKE v4 result (2026-12-01)

Status: MEASURED on the bench by the maintainer (serial logs held by the maintainer).
The HW-VERIFIED label is NOT applied here. ADR 0018 acceptance is a maintainer gate
and is not changed by this document.

Spike code (not merged, kept for reference):

| Build | Branch | Flashed app version |
|---|---|---|
| gated-start (BASELINE + GATED) | `task/gate-spike-v4-gated-start` | `2eb5374` (CI artifact) |
| ws-capture (adds MCPWM WS capture) | `task/gate-spike-v4-ws-capture` | `bfcb666` |

## Setup

- ESP32-S3-WROOM-1 N16R8 dev board, ESP-IDF v5.5.6, CPU 240 MHz, console on UART0.
- Two I2S TDM masters (I2S0, I2S1), 4 slots x 32 bit (128 BCK/frame), 48 kHz,
  mclk_multiple 384, each full duplex with internal loopback (GPIO matrix).
- DMA ring 6 x 240 frames (30 ms). 10 start/soak/stop cycles per method, 2000 ms soak.
- Pins as built (not printed in the log); `spike_pins.example.h` values unless the
  maintainer's local `spike_pins.h` differs.
- Methods: BASELINE = `i2s_channel_enable()` on TX0 then TX1; GATED = both
  `SYSTEM_I2Sx_CLK_EN` bits cleared, TX enabled and `I2S_TX_START` set, bits set again.

## Results

### BASELINE, gated-start build (no WS capture)

- 10/10 cycles PASS on both lanes: 96000 good frames per lane per cycle, 0 bad frames,
  0 bit errors, 0 gaps, 0 relocks, 0 read timeouts.
- RX chunk interval jitter <= 1 us, drift 0 us.
- Start skew bound: 18.7 us warm, 24.9 us cold.
- Cross-lane first-chunk offset (RX-ISR timestamps, 1 us resolution): 9 us on all 10 cycles.

### GATED (system clock gate), both builds

- 0/10 cycles PASS. `I2S_TX_START` read back 0/20, 0 RX chunks, 20 read timeouts per
  lane per cycle (400 total), MCPWM WS capture 0 edges.
- Conclusion: register writes made while `SYSTEM_I2Sx_CLK_EN` is cleared are dropped.
  The driver reports TX running while the hardware never started. Method not viable.

### BASELINE with MCPWM WS capture (ws-capture build)

- WS capture OK on 10/10 cycles: 256/256 rising edges, period 20833 ns on both lanes
  (48.000 kHz). Capture resolution 12.5 ns (80 MHz).
- Lane1 minus lane0 first WS edge: 12.8 us on 7 of 10 cycles, 12.9 us on 3 of 10
  (cycles 4, 6, 8). In-cycle span <= 12 ns. That is 0.61 of a frame, about 79 BCK.
- Start skew bound: 27.6 us warm (27.7 on some cycles), 33.8 us cold. The cold cycle
  offset was unchanged at 12.8 us.

### Lane1 RX failure in the ws-capture build (harness issue, cause not isolated)

- BASELINE 2/10 cycles PASS. Lane1 failed cycles 1, 3, 4, 5, 6, 7, 8, 9 with 0 chunks
  and 20 timeouts; lane0 passed 10/10. WS1 toggled normally (256/256 edges), so TX is
  running and the lane1 RX slave received nothing.
- The gated-start build passed 20/20 lane-cycles with the same pins and clocks.
- IDF warns on every channel init: "mclk/bclk ratio 3 is too small for the full-duplex
  rx slave (min 4)". Candidates: that ratio, or the MCPWM capture on the WS pad. Not
  separated by an A/B run.
- Does not affect the product topology (DAC lanes are TX only). The WS capture numbers
  come from the pads and do not depend on RX.

## Interpretation

- Two masters started sequentially are NOT in phase. The offset is deterministic, not
  random.
- The offset appears to follow the duration of the second `i2s_channel_enable()` call:
  run 1 offset 9 us vs about 9.3 us per call; run 2 offset 12.8 us vs about 13.8 us per
  call; cold cycle offset unchanged while the first call got longer. The extra 3.8 us
  in the ws-capture build is plausibly one capture ISR landing inside the second call
  (observer effect). Consistent with the data, NOT proven: the start-order flip and the
  inserted-delay experiments were not run.
- Phase error = 360 * f * dt:

| Lane skew | At 80 Hz | Summation error at an 80 Hz -6 dB crossover |
|---|---|---|
| 12.8 us (measured) | 0.37 deg | < 0.001 dB |
| 100 us | 2.9 deg | 0.003 dB |
| 1 ms | 28.8 deg | 0.28 dB |

  12.8 us is 4.4 mm of acoustic path; sub/main delay alignment is milliseconds.

## Decision (maintainer, 2026-12-01)

- Stop the spike. No further spike builds.
- Topology: I2S0 carries the main speakers (the two satellite DACs), I2S1 carries the
  subwoofer DAC. The sub is low-passed below 80 Hz with a -6 dB crossover with the mains.
- Lane rule: channels that share a crossover above about 300 Hz, and any stereo pair,
  must be on the same lane.
- Proposed cross-lane skew budget: 100 us (<= 2.9 deg at 80 Hz). Proposed, not accepted.
- Not pursued: GATED start, an arm/fire split of `esp_driver_i2s`, I2S1 as a slave of
  I2S0 BCK/WS. Keep as fallbacks if a crossover above about 300 Hz is ever split across lanes.

## Open items

1. ADR 0018 text update to record the topology and budget (maintainer to accept).
2. Bring-up check in the product firmware: measure the lane offset once with Wi-Fi and
   the web UI running, using the MCPWM capture as a diagnostic, and record it here.
3. `sub_delay_us` in the design JSON absorbs the mean lane offset; only start-to-start
   variation matters (measured <= 100 ns).
4. Any full-duplex RX use on an I2S port (for example the PCM1808 aux ADC) needs
   mclk/bclk >= 4 (mclk_multiple 512 at 128 BCK per frame) or its own port. Decide with D2.
5. Set `CONFIG_ESPTOOLPY_FLASHSIZE` to 16 MB for product builds (boot log shows the
   image header at 2 MB on a 16 MB chip).
