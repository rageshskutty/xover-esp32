# Bring-up shield: ESP32-S3 to 3 x PCM5122 DAC and PCM1808 ADC

Status: PROPOSED. Nothing here is HW-VERIFIED. The pins follow ADR 0018
(Accepted 2026-12-01) and `docs/hw-pinmap.md`, and are not final until the
bench test passes. This note does not change `firmware/main/board_config.h`,
`docs/hw-pinmap.md` or any ADR.

> **Update 2026-12-01:** ADR 0018 is Accepted, decision D-LANE1 = L1-B. The shield
> has two I2S masters. Lane 0 (I2S0, GPIO4 to 7) feeds DAC0 and DAC1. Lane 1
> (I2S1, GPIO1, 2, 42, 41 since ADR 0035) feeds DAC2. The PCM1808 ADC is a slave of lane 1 at
> 64 BCK: its SCKI, BCK and LRCK come from MCLK1, BCLK1 and WS1, and only its data
> goes to the ESP32, on `GPIO40`. GPIO17 now carries MUTE (ADR 0035); GPIO18 is free. The earlier
> one-bus drawing (ADR 0015 Option A, shared BCLK and WS), `shield-wiring.svg`,
> is kept only as a historical record and is marked HISTORICAL in the drawing
> itself; do not wire from it. The current drawing is `shield-wiring-two-master.svg`.

The shield is a perfboard that sits on the ESP32-S3 dev board header, with the
three DAC boards and the ADC board mounted on top of it.

![Shield wiring matrix](shield-wiring-two-master.svg)

Each row of the diagram is one net: wire it from the ESP32 pin, through the
series resistor where shown, to every pad listed for that row.

## 1. Netlist

| Net | ESP32 pin | Series part | DAC0 (0x4C) | DAC1 (0x4D) | DAC2 (0x4E) | PCM1808 |
|---|---|---|---|---|---|---|
| MCLK0 (lane 0) | GPIO4 | R1, 33 ohm at ESP32 | MCK | MCK | | |
| BCLK0 (lane 0) | GPIO5 | R2, 33 ohm at ESP32 | BCK | BCK | | |
| WS0 (lane 0) | GPIO6 | R3, 33 ohm at ESP32 | WSEL | WSEL | | |
| DOUT0 (lane 0) | GPIO7 | R4, 33 ohm at ESP32 | DIN | DIN | | |
| MCLK1 (lane 1) | GPIO1 | R10, 33 ohm at ESP32 | | | MCK | SCKI |
| BCLK1 (lane 1) | GPIO2 | R11, 33 ohm at ESP32 | | | BCK | BCK |
| WS1 (lane 1) | GPIO42 | R12, 33 ohm at ESP32 | | | WSEL | LRCK |
| DOUT2 (lane 1) | GPIO41 | R5, 33 ohm at ESP32 | | | DIN | |
| ADC_DOUT (into ESP32) | GPIO40 | R6, 33 ohm at ADC | | | | DOUT |
| SDA | GPIO15 | none | SDA | SDA | SDA | |
| SCL | GPIO16 | none | SCL | SCL | SCL | |
| MUTE | GPIO17 | R9, 470 ohm to GND | MUTE | MUTE | MUTE | |
| 3V3 | 3V3 | | VIN, MOD2 | VIN, MOD2, A1 | VIN, MOD2, A2 | VDD |
| 5V | 5Vin | | | | | VCC |
| GND | GND | | GND | GND | GND | GND, MD1, MD0, FMT |

## 2. Parts

| Ref | Value | Where | Need |
|---|---|---|---|
| R1 to R5, R10 to R12 | 33 ohm | in series, at the ESP32 header pins (GPIO4, 5, 6, 7, 15, 13, 11, 12) | recommended (rule in `hw-pinmap.md`); tune on a scope |
| R6 | 33 ohm | in series, at the ADC board data output (DOUT) | optional; fit a wire link if the scope shows no ringing |
| R9 | 470 ohm | shared MUTE line to GND | required: holds the DACs muted at boot |
| optional | 10 uF and 100 nF | across 3V3 and GND where the shield takes power | optional |

None of these are on the ESP32 dev board. The DAC boards carry the I2C
pull-ups and a 10 kohm MUTE pull-up, so the shield adds neither. Check the
PCM1808 module for resistors of its own before fitting R6.

## 3. Notes

- DAC boards: leave MOD1 open and the rear 'CLK Dir Sel' jumper open. Use the
  power-side GND pad (next to VIN); the audio-side GND stays with the line
  outputs, which are not connected in this test. Pad names follow
  `docs/hardware/adafruit-pcm5122-breakout.md`; check them against the
  Adafruit pinouts page before soldering.
- PCM1808: the ADC is a slave of lane 1 (ADR 0018, L1-B). The ESP32 drives its
  SCKI, BCK and LRCK from MCLK1, BCLK1 and WS1, at 64 BCK per frame, so only
  its data (GPIO40) is an ESP32 input. MD1 low, MD0 low and FMT low select
  slave mode with I2S format (ADR 0018, citing TI SLES177B; not re-read for
  this note). Many breakouts tie these pins high, so check the real breakout
  and set the straps permanently; they must be set before power-on. Module pad
  names differ, so match by function. VCC (analog) is 5 V, VDD (digital) is 3.3 V.
- The I2C pull-ups are on the DAC boards; the shield fits none.
- Wire lengths (engineering estimates): ADC data wire 10 cm or less (the
  datasheet output load is 20 pF); keep the ADC clock branches short too, because
  they load BCLK1, WS1 and MCLK1 (ADR 0018); each DAC bus branch about 10 cm or
  less, bundled with a ground wire; R1 to R5 and R10 to R12 at the ESP32 header
  pins.
- ADR 0035 split: on the left header GPIO4, 5, 6, 7, 15, 16 and 17 (lane 0, SDA, SCL,
  MUTE) are adjacent; on the right header GPIO1, 2, 42, 41 and 40 (lane 1, ADC data)
  are adjacent. Solder each group to adjacent holes.
- Not on the shield: the admin LED (GPIO21, right header) and the BOOT button,
  which is on the dev board.

## 4. Checks before power-up

1. ESP32 unplugged: no short between 3V3, 5V and GND.
2. Continuity row by row, especially GPIO1, 2, 40, 41 and 42.
3. Powered, firmware idle: 3V3 at each DAC VIN, 5 V at the ADC VCC.
4. MUTE idles at about 0.4 V with R9 fitted.

## 5. Open items

- UNVERIFIED (ADR 0018): IDF full duplex on I2S1 at 64 BCK, the PCM1808 slave sync
  rule, and the shared BCLK1 and WS1 loading with the ADC.
- The lane 1 and ADC pins were approved by the maintainer on 2026-12-01 (ADR 0018)
  and moved to the right header on 2026-12-04 (ADR 0035: GPIO1, 2, 42, 41, 40). GATE-DOUT2 is closed.
- Clock rates on the shield (`hw-pinmap.md` section 4, ADR 0018): MCLK0 and
  MCLK1 18.432 MHz, BCLK0 6.144 MHz, BCLK1 3.072 MHz, WS0 and WS1 48 kHz.
  UNVERIFIED.
- T29b (two-master `tdmout`) is merged; no bench run of it on this shield is
  recorded in `docs/bringup-log.md`.
