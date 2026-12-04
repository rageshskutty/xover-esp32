# ADR 0035: Split the signal pins by dev-board header side

Status: Accepted. On 2026-12-04 the maintainer asked to put I2S0 on one side of the ESP32 and I2S1
on the other, with the I2C bus placed to suit the perfboard layout ("Can we choose i2s0 on one side
and i2s one on other side of esp32 And choose the gpio accordingly"). After two proposals they
approved using GPIO40 to 42 ("Taking 40 to 42 I think layout is better now").

## Context
- ADR 0018 put both I2S lanes, I2C and MUTE on the left header (GPIO4-13, 15, 16). All the wires
  left from one side, and DAC2 and the PCM1808 needed long runs past DAC0 and DAC1.
- Header order is PHOTO-OBSERVED in `docs/hardware/header-pin-availability.md` section 1.
  Left: 3V3, 3V3, RST, 4, 5, 6, 7, 15, 16, 17, 18, 8, 3, 46, 9, ... Right: GND, TX, RX, 1, 2, 42,
  41, 40, 39, 38, ...
- Any GPIO can carry I2S and I2C through the GPIO matrix (ESP32-S3 TRM, IO MUX and GPIO matrix
  chapter), so the choice is about position, not function.

## Decision
| Signal | Before (ADR 0018) | Now | Header |
|---|---|---|---|
| Lane 0 MCLK, BCLK, WS, DOUT | 4, 5, 6, 7 | 4, 5, 6, 7 | left |
| I2C SDA, SCL | 8, 9 | 15, 16 | left |
| DAC MUTE (active low) | 10 | 17 | left |
| Lane 1 MCLK1, BCLK1, WS1, DOUT2 | 13, 11, 12, 15 | 1, 2, 42, 41 | right |
| PCM1808 DOUT (I2S1 RX) | 16 | 40 | right |

- The left header carries seven consecutive pins (positions 4 to 10): lane 0, then SDA, SCL, MUTE.
  DAC0 and DAC1 sit to the left of the ESP32.
- The right header carries five consecutive pins (positions 4 to 8): lane 1, then the ADC data.
  DAC2 and the PCM1808 sit to the right.
- I2C and MUTE reach DAC2 over one run across the top of the board.
- GPIO8 to 13 are free again. The admin LED (GPIO21) and button (GPIO0) do not change.

## Consequences
- GPIO40 to 42 are the default pad-JTAG pins (TDO, TDI, TMS). Pad JTAG is given up; this board
  debugs over the built-in USB-JTAG on GPIO19/20, which is unchanged. GPIO39 (TCK) stays unused.
- GPIO1 and 2 are also ADC1 channels; nothing in this design uses them as analog inputs.
- Any board already wired to the ADR 0018 pins must be rewired before it runs this firmware.
  The DAC init will fail and the outputs stay muted (S2) until it is.
- Header pin guards (`XOVER_PIN_BAD_FOR_SIGNAL`) are unchanged. `host/tests/test_board_pins.c`
  checks the split and that strapping, flash, PSRAM, USB and console pins are still rejected.
- `board_config.h` values change; no public API changes.
- All of this is UNVERIFIED on hardware until a person rewires the board and runs bring-up.
