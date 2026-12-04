# Hardware pin map and wiring

Status: PROPOSED from datasheets and board photos by an agent. Nothing here is
HW-VERIFIED. The maintainer approves it in review, and the first bring-up entry
in `docs/bringup-log.md` is the real check. The same values are in
`firmware/main/board_config.h`.

**Board reference:** See [Adafruit PCM5122 breakout hardware and integration reference](hardware/adafruit-pcm5122-breakout.md) for the breakout pad-to-IC signal crosswalk, control-mode straps, address selection, clock-direction jumper, datasheet register map, and supporting Adafruit/TI documents. This companion does not approve or change the proposed pin assignments below.

## 1. Parts

| Part | Fact | Source | Status |
|---|---|---|---|
| ESP32-S3-WROOM-1-N16R8 | 16 MB quad SPI flash, 8 MB octal SPI PSRAM, ambient -40 to 65 C | Espressif ESP32-S3-WROOM-1 datasheet v1.8, Table 1-1 | datasheet |
| GPIO35, 36, 37 | wired to the octal PSRAM, not available | same datasheet, Table 3-1 note b | datasheet |
| Strapping pins | GPIO0, 3, 45, 46 | same datasheet, section 4 | datasheet |
| Dev board | Hubtronics-style board, two USB-C (CH343P UART bridge and native USB), BOOT and RST keys, AMS1117 3.3 V regulator, WS2812 RGB LED | seller photos | photo |
| DAC | 3 x Adafruit PCM5122 I2S DAC, line out, 3.3 V logic | Adafruit guide, TI PCM5122 datasheet SLAS763C | datasheet |

Header labels on the dev board match the module pin table: left header
3V3, 3V3, RST, 4, 5, 6, 7, 15, 16, 17, 18, 8, 3, 46, 9, 10, 11, 12, 13, 14, 5Vin, GND;
right header GND, TX, RX, 1, 2, 42, 41, 40, 39, 38, 37, 36, 35, 0, 45, 48, 47, 21, 20, 19, GND, GND.
That is 36 GPIOs, as the datasheet says. The silkscreen also prints 35, 36 and 37,
but they cannot be used on this module. The RGB LED data pin is not labelled
(vendor documents give GPIO38 or GPIO48); the map below uses neither.

## 2. ESP32-S3 pins

| Signal | GPIO | Module pin | Why this pin |
|---|---:|---:|---|
| Lane 0 (I2S0) MCLK | 4 | 4 | plain GPIO, next to the other I2S pins |
| Lane 0 (I2S0) BCLK | 5 | 5 | same |
| Lane 0 (I2S0) WS (frame sync) | 6 | 6 | same |
| Lane 0 (I2S0) DOUT ("DOUT0") | 7 | 7 | same |
| Lane 1 (I2S1) MCLK ("MCLK1") | 1 | not recorded | right header, approved by the maintainer 2026-12-04 (ADR 0035) |
| Lane 1 (I2S1) BCLK ("BCLK1") | 2 | not recorded | same |
| Lane 1 (I2S1) WS ("WS1") | 42 | not recorded | same; default pad-JTAG TMS, JTAG runs over USB instead |
| Lane 1 (I2S1) DOUT ("DOUT2") | 41 | not recorded | same; default pad-JTAG TDI |
| PCM1808 ADC data in (I2S1 RX) | 40 | not recorded | same; default pad-JTAG TDO (task T42) |
| I2C SDA | 15 | not recorded | left header, right after lane 0 (ADR 0035) |
| I2C SCL | 16 | not recorded | same |
| DAC mute (low = muted) | 17 | not recorded | same; one line to all three DACs |
| Admin button | 0 (BOOT key) | 27 | strapping pin, read only after boot |
| Admin LED | 21 | 23 | plain GPIO; add a 470 ohm series resistor |

Avoided: 0 (except the button), 3, 45, 46 strapping; 19, 20 native USB;
35 to 37 PSRAM; 43, 44 console; 38 and 48 possible RGB LED; 39 pad JTAG (TCK).
GPIO40 to 42 carry lane 1 since ADR 0035, so pad JTAG is not available; debug
over the USB-JTAG on GPIO19/20.

Header split (ADR 0035): the left header carries lane 0, I2C and MUTE as one run
of seven consecutive pins (GPIO4, 5, 6, 7, 15, 16, 17), so DAC0 and DAC1 sit to the
left of the ESP32. The right header carries lane 1 and the ADC data as five
consecutive pins (GPIO1, 2, 42, 41, 40), so DAC2 and the PCM1808 sit to the
right. I2C and MUTE reach DAC2 over one run across the top of the board.

The lane 0 and lane 1 GPIO numbers are the values in
`firmware/main/board_config.h` (`XOVER_PIN_I2S_*`, `XOVER_PIN_I2S1_*`,
`XOVER_PIN_PCM1808_DOUT`). The module pin numbers of these GPIOs are not
recorded in this repo; take them from the WROOM-1 datasheet pin table, not from
this map. UNVERIFIED: no wiring check is recorded in `docs/bringup-log.md`.

UNVERIFIED: the ESP32-S3 can route I2S signals to any GPIO through its pin
matrix, but this datasheet defers that to the Technical Reference Manual, which
has not been checked. Confirm in the TRM chapters "IO MUX and GPIO Matrix" and
"I2S Controller" before relying on it.

## 3. Wiring to each DAC board

Two I2S masters (ADR 0018). Lane 0 (I2S0) feeds DAC0 and DAC1; lane 1 (I2S1)
feeds DAC2 and clocks the PCM1808 aux ADC. DAC2 takes its clocks only from the
lane 1 pins; no pad is shared between the lanes and there is no jumper between
them. I2C, MUTE, power and ground are common to all three boards. The full
shield netlist, with the ADC, is `docs/hardware/shield-wiring.md`.

| ESP32 | DAC0 pad | DAC1 pad | DAC2 pad | Notes |
|---|---|---|---|---|
| GPIO4 (MCLK, lane 0) | MCK | MCK | | 33 ohm series resistor at the ESP32 end |
| GPIO5 (BCLK, lane 0) | BCK | BCK | | 33 ohm series resistor at the ESP32 end |
| GPIO6 (WS, lane 0) | WSEL | WSEL | | 33 ohm series resistor at the ESP32 end |
| GPIO7 (DOUT0, lane 0) | DIN | DIN | | 33 ohm series resistor at the ESP32 end |
| GPIO1 (MCLK1, lane 1) | | | MCK | 33 ohm series resistor at the ESP32 end; also the PCM1808 SCKI |
| GPIO2 (BCLK1, lane 1) | | | BCK | 33 ohm series resistor at the ESP32 end; also the PCM1808 BCK |
| GPIO42 (WS1, lane 1) | | | WSEL | 33 ohm series resistor at the ESP32 end; also the PCM1808 LRCK |
| GPIO41 (DOUT2, lane 1) | | | DIN | 33 ohm series resistor at the ESP32 end |
| GPIO15 | SDA | SDA | SDA | no external pull-up (section 6) |
| GPIO16 | SCL | SCL | SCL | no external pull-up (section 6) |
| GPIO17 | MUTE | MUTE | MUTE | 470 ohm pull-down to GND (section 6) |
| 3V3 | VIN | VIN | VIN | feed all boards from the 3V3 pin |
| GND | GND | GND | GND | star ground; use both GND pads for the audio side |

DAC2's DIN must not be connected to GPIO7, and DAC2's MCK, BCK and WSEL must not
be connected to GPIO4, 5 or 6. The 33 ohm value and its position are the rule in
section 6. Status: PROPOSED, UNVERIFIED.

Straps on each board (the guide says an unconnected strap pad is low):

| Board | MOD1 | MOD2 | A1 | A2 | 7-bit I2C address |
|---|---|---|---|---|---|
| DAC 0 | open | 3V3 | open | open | 0x4C |
| DAC 1 | open | 3V3 | 3V3 | open | 0x4D |
| DAC 2 | open | 3V3 | open | 3V3 | 0x4E |

MOD1 low and MOD2 high selects I2C control; TDM is available only in software
control. DAC2 uses plain I2S, but it keeps the same straps so that all three
boards are configured over I2C the same way. Tie A1, A2 and MOD2 to the ESP32 3V3 pin, not to VIN, so that the
levels stay at 3.3 V even if VIN is ever moved to 5 V. Leave FMT, AGN, ATT0,
FILT and DEEM unconnected. The "CLK Dir Sel" jumper on the back stays open, so
each board takes its clock from the ESP32. The line outputs need a load of
1 kohm or more.

## 4. Frame and slot plan (two lanes, ADR 0018)

Source for every number in this section: `firmware/main/board_config.h` and
ADR 0018 (decision 3 and D-LANE1 = L1-B). The ESP32-S3 caps a TDM frame at
128 BCK (ADR 0015, TRM check), so the six outputs are split over two I2S
masters. Both lanes run at 48 kHz with MCLK = 384 x fS = 18.432 MHz
(`mclk_multiple` 384, 160 MHz PLL source). The PCM5122 accepts SCK = 384 x fS at
48 kHz (SLAS763C Table 32 and Table 104, as recorded in ADR 0015 "Datasheet check").

| Lane | Controller | Format | Frame | BCK | `bclk_div` |
|---|---|---|---|---|---:|
| 0 | I2S0 master | TDM, PCM short frame sync | 4 slots x 32 bit = 128 BCK (`XOVER_TDM_SLOTS_PER_FRAME`, `XOVER_TDM_SLOT_BITS`) | 6.144 MHz | 3 |
| 1 | I2S1 master | plain I2S (Philips) | 2 slots x 32 bit = 64 BCK (`XOVER_I2S1_SLOTS_PER_FRAME`, `XOVER_I2S1_SLOT_BITS`) | 3.072 MHz | 6 |

The PCM5122 allows TDM at 48 kHz only with BCK = 128 x fS or 256 x fS (TDM/DSP
rows of the datasheet's audio-interface table), so lane 0 uses 128. In plain
I2S one board needs only 64 BCK, which is inside the PCM5122 BCK range of
32 x fS to 256 x fS (`docs/hw-verification-notes.md` section 1, Table 82).

| DAC | Address | Lane | Slots | Offset (Reg 0x29) | Output assignment (from the earlier placeholder, to be confirmed) |
|---|---|---:|---|---:|---|
| DAC 0 | 0x4C | 0 | 0, 1 | 0 (`XOVER_DAC0_TDM_OFFSET_BCK`) | left low / left high |
| DAC 1 | 0x4D | 0 | 2, 3 | 64 (`XOVER_DAC1_TDM_OFFSET_BCK`) | right low / right high |
| DAC 2 | 0x4E | 1 | I2S left, right | 0 (plain I2S, Reg 0x28 = 0x03; V1-18b) | sub channels |

All four lane 0 slots carry audio (`XOVER_TDM_SLOT_MASK` 0x0F).

PCM5122 registers, Page 0 (datasheet tables 83 and 84):
- DAC0 and DAC1: Reg 0x28 AFMT = 01 (TDM/DSP) and ALEN = 11 (32 bit), which is
  0x13 if the reserved bits are written as 0; Reg 0x29 AOFS = offset in BCK from
  the frame start.
- DAC2: Reg 0x28 AFMT = 00 (I2S) and ALEN = 11 (32 bit), so 0x03; Reg 0x29 AOFS = 0
  (SLAS763C Table 83 p. 82 and Table 84 p. 83; V1-18b, `docs/questions.md` Q14).

ESP32 side (T29b `tdmout`, ADR 0018 decision 4): lane 0 is an I2S0 TDM master,
PCM short frame sync (the datasheet needs the sync to be at least 1 BCK wide,
rising edge = frame start), 32 bit slots, 4 slots, slot mask 0x0F. Lane 1 is an
I2S1 standard-mode master, 2 x 32 bit. Both use `mclk_multiple` 384. Both DMA
rings are preloaded with silence and `i2s_channel_enable()` is called for I2S0
and then I2S1 back to back from one task on core 1. The constant start offset
between the lanes has a 100 us budget (ADR 0018 decision 6; checked by T40).

UNVERIFIED, to be settled at bring-up:
- whether each DAC's right sample follows its left sample immediately (the
  datasheet figures 16 to 18 were not readable in the text version);
- whether the offset counts from the sync pulse or one BCK later;
- the PLL and clock registers when MCLK is supplied (T08).

## 5. Power

The dev board's AMS1117 feeds the ESP32 and, through the 3V3 pin, the DAC boards.
Each DAC board has its own 3.3 V regulator. Check the supply with the real
load before the first long run.

## 6. Resistors and termination

Read from the Adafruit Eagle schematic/netlist in `adafruit/Adafruit-PCM5122-I2S-DAC-PCB` (not only the low-resolution schematic image). Electrical behaviour is source-resolved below; measure the assembled system during bring-up.

| Item | Finding | What to do |
|---|---|---|
| I2C pull-ups | each DAC board pulls SDA and SCL up to its 3.3 V (about 10 kohm; three boards in parallel are about 3.3 kohm) | add none; do not enable the ESP32 internal pull-ups; start at 100 kHz, try 400 kHz after a scope check |
| I2S lines | Two lanes over hookup wires (section 4): MCLK 18.432 MHz on both, BCK 6.144 MHz on lane 0 (two DAC loads) and 3.072 MHz on lane 1 (DAC2 and the PCM1808) | 33 ohm series resistor at the ESP32 end of MCLK, BCLK, WS and DOUT on each lane (GPIO4 to 7 and GPIO1, 2, 42, 41); keep wires short, with a ground wire beside each clock; tune on a scope |
| MUTE | Each board has a 10 kΩ pull-up from 3.3 V to MUTE (Adafruit schematic R1, gate G$4); MUTE connects directly to XSMT pin 25 with no inverter. XSMT is active-low: low = mute, high = unmute. | Keep the proposed 470 Ω pull-down from GPIO17 to GND for muted-at-boot behaviour; with three 10 kΩ pull-ups in parallel (about 3.33 kΩ), the shared line is about 0.41 V. GPIO17 high must override this pull-down to unmute; verify the actual high level/current on the assembled system before releasing the safety gate. |
| MUTE note | The schematic's text annotation “LOW = Mute Off / HIGH = Mute On” is incorrect. The TI datasheet, Adafruit guide and schematic netlist agree: MUTE is directly connected to active-low XSMT, with an onboard 10 kΩ pull-up. | Do not reverse the project's polarity or swap the 470 Ω pull-down. Verify the assembled idle voltage and that GPIO17 low mutes / high unmutes; if the measurement disagrees, stop and inspect the board revision/wiring rather than assuming an inverter. |
| Strap pins | MOD1, MOD2, A1 and A2 are pulled to ground on the board | tie to 3V3 only where section 3 says |
| Admin LED | plain LED on GPIO21 | 470 ohm series resistor to the LED, then GND |

The DAC mute is not the amplifier mute. The hardware requirements of ADR 0014
section 5 (amplifier mute, DC blocking, fuse) still apply.

### 6.1 End-to-end ESP32 GPIO17 to PCM5122 mute interface

This is the proposed project-level wiring, combining the Adafruit breakout
circuit with the external shared-line component shown in this pin map. It is
not a measured hardware record.

**Connection topology**

```text
ESP32-S3 GPIO17 (XOVER_PIN_DAC_MUTE_N)
                 |
                 +-------------------- shared MUTE net ----------------------+
                 |                         |                 |                |
              470 ohm                   DAC 0 MUTE         DAC 1 MUTE      DAC 2 MUTE
                 |                         |                 |                |
                GND                  XSMT pin 25        XSMT pin 25       XSMT pin 25
                                           |                 |                |
                                        10 kΩ             10 kΩ            10 kΩ
                                           |                 |                |
                                          3V3               3V3              3V3
```

- The Adafruit PCB schematic/netlist proves, per board, that JP3 MUTE pad 7
  connects directly to PCM5122 U1 XSMT pin 25 (no inverter or series resistor
  shown), and R1 resistor-pack gate G$4 is a 10 kΩ pull-up from 3.3 V to MUTE.
- The project pin map proposes one shared MUTE line from ESP32 GPIO17 to all
  three MUTE pads, with one external 470 Ω resistor from that shared line to
  GND. The 470 Ω component is an external project component, not populated on
  the Adafruit breakout. No GPIO-side buffer, transistor or level shifter is
  specified in this proposed topology.
- The three 10 kΩ pull-ups are in parallel: effective pull-up is about
  3.33 kΩ. With GPIO17 high-impedance and the 470 Ω pull-down fitted, the
  divider predicts approximately 0.41 V on the shared line:
  3.3 V × 470 / (3333 + 470) ≈ 0.408 V.
- With GPIO17 actively driven high, the GPIO must source approximately
  3.3 V / 470 Ω ≈ 7.0 mA through the external pull-down (plus any other
  current). This is a first-order estimate, not a measured current or a
  GPIO drive-strength approval. Verify the actual GPIO17 high voltage/current
  against the ESP32-S3 and development-board limits before relying on it.

**End-to-end logic (expected; bench confirmation still required)**

| GPIO17 state | Shared MUTE / XSMT voltage | PCM5122 state |
|---|---|---|
| LOW | LOW | Muted |
| HIGH | HIGH (must be verified under the 470 Ω load) | Unmuted |
| High impedance during reset/boot | Approximately 0.41 V from the proposed resistor network | Muted, provided the pull-down is fitted and the network is wired as shown |

Firmware pin name `XOVER_PIN_DAC_MUTE_N` refers to the active-low mute
signal: asserting it LOW mutes; deasserting it HIGH unmutes. The boot-time
high-impedance state is not a substitute for firmware's fail-closed mute
initialization. Keep amplifier/speaker outputs disconnected during first-tone
and mute tests.

**Verification required before marking HW-VERIFIED:** confirm continuity from
GPIO17 to all three MUTE pads, confirm exactly one 470 Ω pull-down to GND,
measure the shared-line voltage with GPIO17 high-impedance, then test GPIO17
LOW and HIGH while observing both the MUTE pad voltage and DAC output mute
behaviour. Record instrument, setup, values and result in
`docs/bringup-log.md`. If the measured circuit differs from this topology,
stop and update the human-owned pin map before changing firmware.

## 7. Checks for the first bring-up (human)

1. Multimeter: assembled MUTE idle voltage and GPIO17 low/high levels, SDA/SCL pull-up voltage, strap pad levels, 3V3 at each VIN.
2. I2C scan finds 0x4C, 0x4D and 0x4E and nothing else.
3. Scope (section 4): MCLK = 18.432 MHz on GPIO4 and GPIO1; lane 0 BCK (GPIO5) = 6.144 MHz with a sync pulse one BCK wide; lane 1 BCK (GPIO2) = 3.072 MHz; WS = 48 kHz on GPIO6 and GPIO42.
4. Six distinct tones, one per output (four lane 0 slots, two lane 1 channels), at no more than -30 dBFS with amplifiers and speakers disconnected (gate G1).
5. Record results in `docs/bringup-log.md`.

## 8. Not decided here

ESP-IDF version (the maintainer is considering v5.5.x), the real speaker and amplifier models,
and the admin LED and button hardware details beyond the pins above.
