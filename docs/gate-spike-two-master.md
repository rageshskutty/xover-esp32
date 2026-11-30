# GATE-SPIKE two-master bench kit — v4

Status: **UNVERIFIED** pending ESP-IDF build and human bench run. No result in
this document is HW-VERIFIED. Human-only results belong in
`docs/bringup-log.md`.

v4 preserves the v3 sequential-start baseline and adds a carefully bounded
bus-clock-gate experiment. It also retains the v3 PCNT rollover watch points,
rate check, pad dump, heartbeat, and phase-capture guidance, and reports cold
cycle 0 separately from warm cycles 1..N-1.

## Critical distinction: what v4 does and does not test

ESP32-S3 IDF v5.5.6 register definitions expose:
- `I2S0.tx_conf.tx_start` and `I2S1.tx_conf.tx_start` as separate TX start bits.
- `SYSTEM.perip_clk_en0.i2s0_clk_en` and `i2s1_clk_en` as two bits in the
  same 32-bit peripheral bus-clock-enable register.
- Per-instance I2S core clock gates in `I2Sx.tx_clkm_conf.clk_en`.

IDF v5.5.6 `i2s_channel_enable()` does not merely set TX_START. Its TX-start
path resets the I2S TX logic, resets GDMA, resets the TX FIFO, starts GDMA with
the first descriptor, then calls the HAL/LL TX-start path. The LL TX-start path
performs `tx_update` before setting `tx_start`.

Therefore v4 does **not** pre-set TX_START with clocks gated. Doing so before
GDMA/FIFO setup would bypass the driver's sequencing and is not a valid
comparison. Instead, the experimental mode gates both I2S core clocks, stages
the shared peripheral bus-clock enable bits together using one register write,
restores the I2S core clocks together, and then uses the normal IDF channel
enable API. The resulting TX_START events are still sequential driver calls.
This tests the effect of coordinated clock-gate release, not truly simultaneous
TX_START assertion. It is the closest safe public-driver experiment; a true
common TX_START experiment needs an IDF-supported DMA-ready/start trigger
mechanism or a fully audited low-level driver implementation.

The source uses IDF RCC atomic macros around clock control. Build verification
is required before hardware use. In particular, verify the RCC macro is
available from the transitive I2S/SoC includes in IDF 5.5.6. Do not replace it
with unprotected SYSTEM register writes.

## Configuration

- Target: ESP32-S3
- ESP-IDF: 5.5.x (tested target should be v5.5.6)
- WS: 48 kHz
- Slots: 4 x 32-bit
- BCLK: 6.144 MHz
- MCLK: 18.432 MHz
- Start cycles per mode: 20; cycle 0 is cold, remaining cycles are warm.
- Rate window: 10 seconds.
- Eight pin assignments remain human-owned. Copy
  `main/spike_pins.example.h` to `main/spike_pins.h` and check the board wiring.

## Build

From ESP-IDF PowerShell with v5.5.6 activated:

```powershell
cd tools\gate-spike-two-master
Copy-Item main\spike_pins.example.h main\spike_pins.h
idf.py set-target esp32s3
idf.py -D SDKCONFIG_DEFAULTS=sdkconfig.defaults build
```

The intended physical flash is 16 MB on the user's board. When flashing the
merged image, explicitly use `--flash_size 16MB`; do not use `keep` when
correcting a prior 2 MB image header. Confirm the chip's real flash size before
flashing; the firmware build's flash-size setting is not hardware evidence.

## Test order

1. The firmware initializes both lanes and records pad configuration.
2. **SEQUENTIAL**: v3 baseline. Both DMA rings are preloaded, then the selected
   first and second channels are enabled using `i2s_channel_enable()`.
3. **BUS-GATED-RELEASE**: both bus-clock bits are set in one SYSTEM register
   write while both I2S core gates are off; then both core gates are re-enabled
   together; standard IDF channel enables run in the configured order.
4. Each mode logs cycle 0 separately and a warm summary for cycles 1..19.
5. The firmware then starts the sequential baseline, counts WS edges for 10 s,
   and leaves signals running for external capture.

## What to capture

Record serial log and, if available, scope/logic-analyzer captures for:
- BCLK0/BCLK1
- WS0/WS1
- DOUT0/DOUT2 (pattern slots 0..3: `80000001, 00000000, AAAAAAAA, 0000FFFF`)
- cold start and warm-start repeatability across each mode
- power-cycle-to-power-cycle variation

Internal GPIO-matrix / MCPWM captures are not a substitute for probing physical
pins. Rate equality within one WS count over 10 s does not prove phase alignment
or DOUT slot alignment.

## Limitations and safety

- No DAC, speakers, or amplifiers. Keep the output disconnected from audio
  equipment.
- This test does not assert both TX_START bits simultaneously.
- The mode changes low-level clock gates around IDF driver-owned channels.
  Treat this as experimental firmware; do not integrate the sequence into the
  product driver without review and hardware validation.
- Do not claim a phase pass from serial start-call timing. Start-call durations
  are upper bounds only.
