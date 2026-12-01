# Bring-up shield: ESP32-S3 to 3 x PCM5122 DAC and PCM1808 ADC

Status: PROPOSED. Nothing here is HW-VERIFIED. The pins follow
`docs/hardware/header-pin-availability.md` and are not final until the bench
test passes. This note does not change `firmware/main/board_config.h`,
`docs/hw-pinmap.md` or any ADR.

> **Update 2026-12-01:** ADR 0018 (Proposed) replaces the shared BCLK and WS idea in this note. If it is accepted, lane 1 runs from its own pins and, under decision D-LANE1 = L1-B, a PCM1808 aux ADC becomes a slave of lane 1 at 64 BCK on `GPIO16` (data) with no BCK or LRCK pins of its own. The tables below are not yet updated; T33 does that. Nothing here is accepted.

The shield is a perfboard that sits on the ESP32-S3 dev board header, with the
three DAC boards and the ADC board mounted on top of it.

![Shield wiring matrix](shield-wiring.svg)

Each row of the diagram is one net: wire it from the ESP32 pin, through the
series resistor where shown, to every pad listed for that row.

## 1. Netlist

| Net | ESP32 pin | Series part | DAC0 (0x4C) | DAC1 (0x4D) | DAC2 (0x4E) | PCM1808 |
|---|---|---|---|---|---|---|
| MCLK | GPIO4 | R1, 33 ohm at ESP32 | MCK | MCK | MCK | SCKI |
| BCLK | GPIO5 | R2, 33 ohm at ESP32 | BCK | BCK | BCK | |
| WS | GPIO6 | R3, 33 ohm at ESP32 | WSEL | WSEL | WSEL | |
| DOUT0 (lane 0) | GPIO7 | R4, 33 ohm at ESP32 | DIN | DIN | | |
| DOUT2 (lane 1) | GPIO15 | R5, 33 ohm at ESP32 | | | DIN | |
| ADC_DOUT (into ESP32) | GPIO16 | R6, 33 ohm at ADC | | | | DOUT |
| ADC_BCK (into ESP32) | GPIO17 | R7, 33 ohm at ADC | | | | BCK |
| ADC_LRCK (into ESP32) | GPIO18 | R8, 33 ohm at ADC | | | | LRCK |
| SDA | GPIO8 | none | SDA | SDA | SDA | |
| SCL | GPIO9 | none | SCL | SCL | SCL | |
| MUTE | GPIO10 | R9, 470 ohm to GND | MUTE | MUTE | MUTE | |
| 3V3 | 3V3 | | VIN, MOD2 | VIN, MOD2, A1 | VIN, MOD2, A2 | VDD, MD1 |
| 5V | 5Vin | | | | | VCC |
| GND | GND | | GND | GND | GND | GND, MD0, FMT |

## 2. Parts

| Ref | Value | Where | Need |
|---|---|---|---|
| R1 to R5 | 33 ohm | in series, at the ESP32 header pins (GPIO4, 5, 6, 7, 15) | recommended (rule in `hw-pinmap.md`); tune on a scope |
| R6 to R8 | 33 ohm | in series, at the ADC board outputs (DOUT, BCK, LRCK) | optional; fit a wire link if the scope shows no ringing |
| R9 | 470 ohm | shared MUTE line to GND | required: holds the DACs muted at boot |
| optional | 10 uF and 100 nF | across 3V3 and GND where the shield takes power | optional |

None of these are on the ESP32 dev board. The DAC boards carry the I2C
pull-ups and a 10 kohm MUTE pull-up, so the shield adds neither. Check the
PCM1808 module for resistors of its own before fitting R6 to R8.

## 3. Notes

- DAC boards: leave MOD1 open and the rear 'CLK Dir Sel' jumper open. Use the
  power-side GND pad (next to VIN); the audio-side GND stays with the line
  outputs, which are not connected in this test. Pad names follow
  `docs/hardware/adafruit-pcm5122-breakout.md`; check them against the
  Adafruit pinouts page before soldering.
- PCM1808: the ADC is the I2S master (BCK and LRCK are outputs, 64 BCK per
  frame), so GPIO16, 17 and 18 are ESP32 inputs. MD1 high, MD0 and FMT low
  selects master, 384 fS, I2S (TI SLES177B). Set the straps permanently; they
  must be set before power-on. Module pad names differ, so match by function.
  VCC (analog) is 5 V, VDD (digital) is 3.3 V.
- The I2C pull-ups are on the DAC boards; the shield fits none.
- Wire lengths (engineering estimates): ADC output wires 10 cm or less (the
  datasheet output load is 20 pF); each DAC bus branch about 10 cm or less,
  bundled with a ground wire; R1 to R5 at the ESP32 header pins.
- GPIO4, 5, 6, 7, 15, 16, 17 and 18 are one contiguous block on the left
  header, so solder them to adjacent holes.
- Not on the shield: the admin LED (GPIO21, right header) and the BOOT button,
  which is on the dev board.

## 4. Checks before power-up

1. ESP32 unplugged: no short between 3V3, 5V and GND.
2. Continuity row by row, especially GPIO15 to 18.
3. Powered, firmware idle: 3V3 at each DAC VIN, 5 V at the ADC VCC.
4. MUTE idles at about 0.4 V with R9 fitted.

## 5. Open items

- The ADC rows depend on an ESP32-S3 I2S controller being able to run an RX
  channel from GPIO17 and GPIO18 while a TX channel on the same controller uses
  other clock pads (`header-pin-availability.md` section 7). Not checked in the
  TRM.
- GATE-DOUT2 is not closed: GPIO15 for DAC2 needs maintainer approval.
- No firmware that builds exists yet for this shield: every `target-build`
  fails on the `_Static_assert` in `tdmout.c` until T29b lands. A test-only
  build is needed for the bench test.

## 6. Variant: two masters (ADR 0018, Proposed)

![Two-master variant](shield-wiring-two-master.svg)

Differences from the diagram above:
- DAC2 no longer shares BCLK, WS or MCLK with lane 0. Its MCK, BCK and WSEL come
  from GPIO13, GPIO11 and GPIO12 (MCLK1, BCLK1, WS1) through R10, R11 and R12,
  33 ohm at the ESP32 end.
- DAC0, DAC1 and the ADC SCKI stay on the lane 0 clocks (GPIO4, 5, 6).
- GPIO11, 12 and 13 are proposals, not approved pins (AGENTS S1).
- Build one variant only. A shield wired for this variant cannot run ADR 0015
  Option A without rewiring DAC2's three clock pads.

| Ref | Value | Need |
|---|---|---|
| R10 to R12 | 33 ohm | recommended, same rule as R1 to R5 |

All other nets, parts, checks and open items are the same as above.
