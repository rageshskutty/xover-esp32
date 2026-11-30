# GATE-SPIKE two-master bench kit — v5

Status: **UNVERIFIED**. Firmware has not been built with ESP-IDF v5.5.6 or run
on hardware in this change. Nothing here is HW-VERIFIED. Human measurements
belong in `docs/bringup-log.md`.

v5 tests the proposed two-stage sequence using only the public ESP-IDF I2S
channel API:

1. Initialize both independent TDM masters.
2. Preload zero samples and run both normally.
3. Stop both through `i2s_channel_disable()`.
4. Replace the preload data with an identical frame counter on both lanes.
5. Restart using the normal, sequential `i2s_channel_enable()` calls and
   measure the software call-duration upper bound, WS rate equality and
   physical signals externally.

## What v5 does and does not establish

The zero-data run is a priming/baseline run. It confirms that both channels can
be initialized and operated before the counter experiment, but it does not
synchronize the two independent I2S master clocks.

The restart is still sequential. The public IDF API performs the TX/DMA/FIFO
setup and starts each transmitter as part of each individual
`i2s_channel_enable()` call. This test does **not** claim simultaneous
`TX_START`, shared-clock release, DMA descriptor capture, or RX data
verification. It does not write SYSTEM clock-gate registers or access opaque
IDF channel handles.

The frame-counter pattern increments once per TDM frame. The same 32-bit
counter is copied to all four slots and is preloaded identically into both
lanes. The DMA ring repeats after 1440 frames, so the counter wraps to zero
at the start of the next ring. This pattern makes frame/slot correspondence
visible on a scope or logic analyzer; it is not an in-firmware decoded-data
comparison.

## Configuration

- Target: ESP32-S3
- ESP-IDF: v5.5.x (intended v5.5.6)
- Two independent I2S TDM masters
- WS: 48 kHz
- Slots: 4 × 32-bit
- BCLK: 6.144 MHz
- MCLK: 18.432 MHz
- DMA descriptors: 6 × 240 frames
- Restart cycles: 20; cycle 0 is the first counter-data restart
- WS rate measurement: 10 seconds

Eight GPIO assignments remain human-owned. Copy
`main/spike_pins.example.h` to `main/spike_pins.h`, verify every pin against
the actual board and wiring, and do not commit the local pin file.

## Build (ESP-IDF PowerShell)

```powershell
cd tools\gate-spike-two-master
Copy-Item main\spike_pins.example.h main\spike_pins.h
idf.py set-target esp32s3
idf.py -D SDKCONFIG_DEFAULTS=sdkconfig.defaults build
```

No flash command is included here: inspect the build output and verify the
board's flash configuration before flashing. Keep DACs, amplifiers and
speakers disconnected for this digital bench test.

## Test sequence

1. **ZERO-PRIME:** both DMA rings are preloaded with zeros; both channels are
   enabled through the normal IDF API and run for the settle interval.
2. **STOP:** both channels are disabled through the normal IDF API.
3. **FRAME-COUNTER:** each frame contains one counter value repeated in all
   four slots; both lanes use the same pattern.
4. **COUNTER RESTARTS:** the existing 20-cycle start-order test runs with the
   frame-counter pattern. Each cycle records the duration of the first and
   second `i2s_channel_enable()` calls.
5. The final counter-data run remains active for the 10-second WS rate test
   and external signal capture.

## Capture and interpretation

Capture the following physical pins if a scope or logic analyzer is available:

- BCLK0 and BCLK1
- WS0 and WS1
- DOUT0 and DOUT2

Verify the counter increments once per WS frame, all four slots carry the
same value, and corresponding lanes show the same counter sequence. Record
the first-frame offset and its repeatability across restarts and power cycles.

The serial start-call duration is only an upper bound; it is not a direct
measurement of pin-level phase. Equal WS edge counts do not prove phase
alignment. A clean digital capture does not establish analog DAC output
alignment or signal-integrity margin.

There is no RX capture in v5. The current configuration sets DIN to
`I2S_GPIO_UNUSED`; internal WS/BCLK loopback must not be treated as TX data
loopback. To verify received bits in firmware, a future revision must add
a documented physical DOUT-to-DIN loopback and an independently validated RX
TDM configuration.

## Safety and limitations

- No DAC, amplifier or speaker connection is required or recommended.
- Do not infer simultaneous transmitter start from this test.
- No low-level SYSTEM/I2S clock-gate writes are performed.
- Do not integrate this bench sequence into the product driver without review
  and hardware validation.
- Record actual target-build and bench results; do not mark this document
  HW-VERIFIED from source inspection alone.
