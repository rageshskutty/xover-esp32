# Dev-board header pin availability and DAC2 / ADC pin proposal

Status: PROPOSED. Nothing here is HW-VERIFIED. This note does not change
`firmware/main/board_config.h`, `docs/hw-pinmap.md` or any ADR, and it does not
close GATE-DOUT2. The maintainer closes the gate by approving GPIO15 below in
review, or by naming another pin; a later task PR then edits the CODEOWNERS
files.

> **Update 2026-12-03 (T33):** ADR 0018 was accepted on 2026-12-01 with D-LANE1 = L1-B, and GATE-DOUT2 is closed. Lane 1 is an I2S1 master on its own pins (MCLK1 GPIO13, BCLK1 GPIO11, WS1 GPIO12, DOUT2 GPIO15), and the PCM1808 aux ADC is a slave of lane 1 at 64 BCK with only its data on `GPIO16`. GPIO17 and GPIO18 are released. Sections 2 and 3 below are updated to that. Sections 4 (ADC as master), 4a and 7 are kept as HISTORICAL analysis of the ADR 0015 plan; each is marked. The pins are in `firmware/main/board_config.h`; nothing here is HW-VERIFIED.

> **Update 2026-12-04 (ADR 0035):** the maintainer split the pins by header side. Left header: lane 0 (GPIO4-7), then I2C SDA GPIO15, SCL GPIO16 and MUTE GPIO17, seven consecutive pins. Right header: lane 1 MCLK1 GPIO1, BCLK1 GPIO2, WS1 GPIO42, DOUT2 GPIO41 and the ADC data GPIO40, five consecutive pins. GPIO8 to 13 are released. Sections 2, 3 and 6 below show the new map; pad JTAG (GPIO39-42) is given up, USB-JTAG stays.

Sources: photo of the bring-up board (seller photo, ESP32-S3-WROOM-1 N16R8,
two USB-C ports), supplied 2026-11-28 (PHOTO-OBSERVED); ESP32-S3-WROOM-1
datasheet Figure 8-1 (module schematic) and Figure 9-1 (peripheral schematic),
supplied 2026-11-28 (DATASHEET); TI PCM1808 datasheet SLES177B (section 4);
ESP-IDF I2S programming guide for the ESP32-S3; `docs/hw-pinmap.md`;
`docs/hardware/dout2-candidates.md`; `docs/hardware/dac-wiring-two-lane.md`.

## 1. Every header pin is a module pin

The header labels match the module pin table in Figure 9-1, so every module
GPIO is on a header. Header order, left then right (PHOTO-OBSERVED):

- Left: 3V3, 3V3, RST, 4, 5, 6, 7, 15, 16, 17, 18, 8, 3, 46, 9, 10, 11, 12, 13, 14, 5Vin, GND.
- Right: GND, TX, RX, 1, 2, 42, 41, 40, 39, 38, 37, 36, 35, 0, 45, 48, 47, 21, 20, 19, GND, GND.

Silkscreen prints 35, 36 and 37, but on the N16R8 they go to the octal PSRAM.
GPIO26 to 32 (flash) are not on the header at all.

## 2. What each GPIO on the header can do

| GPIO | Status | Reason |
|---|---|---|
| 0 | in use | admin button (BOOT); strapping |
| 4, 5, 6, 7 | in use | I2S0 MCLK, BCLK, WS, DOUT (lane 0), left header |
| 15, 16 | in use | I2C SDA, SCL, left header (ADR 0035) |
| 17 | in use | DAC mute, left header (ADR 0035) |
| 1, 2, 42, 41 | in use | I2S1 MCLK1, BCLK1, WS1, DOUT2 (lane 1), right header (ADR 0035) |
| 40 | in use | PCM1808 data into I2S1 RX (T42), right header (ADR 0035) |
| 21 | in use | admin LED |
| 3, 45, 46 | excluded | strapping (Figure 8-1 note: on PSRAM modules GPIO45 does not change VDD_SPI) |
| 19, 20 | excluded | native USB D-, D+ (Figure 9-1, JP3 USB OTG) |
| 35, 36, 37 | excluded | octal PSRAM |
| 43, 44 | excluded | UART0 console (TXD0, RXD0, Figure 9-1 JP1) |
| 38, 48 | excluded | possible RGB LED data; the board does not label it |
| 39 | free, avoided | default JTAG TCK (Figure 9-1 JP2); 40-42 now carry lane 1, so pad JTAG is given up |
| 8, 9, 10, 11, 12, 13, 14, 18, 47 | free | plain GPIO (8-13 released by ADR 0035) |

GPIO47: the note under Figure 9-1 puts IO47 and IO48 in the 1.8 V domain only
for the -N16R16V modules. The photo shows N16R8, so 47 should be 3.3 V. Confirm
the module marking before using it.

## 3. Assignment (ADR 0018, in `board_config.h`)

The lanes were approved by the maintainer on 2026-12-01 (ADR 0018) and the pins
moved by header side on 2026-12-04 (ADR 0035); these are the values in
`firmware/main/board_config.h`. UNVERIFIED on hardware.

| Signal | ESP32 direction | GPIO | Connects to | Status |
|---|---|---:|---|---|
| Lane 0 MCLK | out | 4 | DAC0, DAC1 MCK | in `board_config.h` |
| Lane 0 BCLK | out | 5 | DAC0, DAC1 BCK | in `board_config.h` |
| Lane 0 WS | out | 6 | DAC0, DAC1 WSEL | in `board_config.h` |
| Lane 0 DOUT0 | out | 7 | DAC0 and DAC1 DIN | in `board_config.h` |
| I2C SDA | in/out | 15 | DAC0, DAC1, DAC2 SDA | in `board_config.h` |
| I2C SCL | out | 16 | DAC0, DAC1, DAC2 SCL | in `board_config.h` |
| MUTE | out | 17 | DAC0, DAC1, DAC2 MUTE | in `board_config.h` |
| Lane 1 MCLK1 | out | 1 | DAC2 MCK, PCM1808 SCKI | in `board_config.h` |
| Lane 1 BCLK1 | out | 2 | DAC2 BCK, PCM1808 BCK | in `board_config.h` |
| Lane 1 WS1 | out | 42 | DAC2 WSEL, PCM1808 LRCK | in `board_config.h` |
| Lane 1 DOUT2 | out | 41 | DAC2 DIN only | in `board_config.h` |
| ADC DOUT | in | 40 | PCM1808 DOUT | in `board_config.h` (T42) |
| Left free | | 8-14, 18, 47 | | spare |

Lane 0 is I2S0, TDM, 4 slots x 32 bit = 128 BCK: DAC0 in slots 0 and 1 and DAC1
in slots 2 and 3. Lane 1 is I2S1, plain I2S, 2 slots x 32 bit = 64 BCK: DAC2
only. Both lanes use MCLK = 384 x fS = 18.432 MHz (ADR 0018 decision 3). Pins
are picked for position (ADR 0035): lane 0, I2C and MUTE are seven consecutive
left-header pins toward DAC0 and DAC1; lane 1 and the ADC data are five
consecutive right-header pins toward DAC2 and the PCM1808.

## 4. PCM1808 ADC: what the datasheet forces (TI SLES177B)

> **HISTORICAL in part.** The datasheet facts in the table stand. The consequences that make the ADC a master on GPIO17 and GPIO18 belong to the ADR 0015 plan, where the DAC bus ran at 128 BCK. Under ADR 0018 L1-B lane 1 runs at 64 BCK, one of the slave frames listed here, so the ADC is a slave of lane 1 (MD1 low, MD0 low, FMT low) with SCKI on MCLK1 and only its data on GPIO16 (`shield-wiring.md`).

| Fact | Consequence |
|---|---|
| Slave mode accepts 64 BCK per frame, or 48 with a 384 fS system clock. 32 is not accepted; 128 is not listed. | The DAC bus runs 128 BCK per frame (ADR 0015), so the ADC cannot share the DAC BCLK and WS. The ADC must be the master. |
| Master mode: MD1 high, MD0 low = 384 fS. MD1 low, MD0 high = 512 fS. BCK is fixed at 64 BCK per frame. | At 48 kHz, BCK is 3.072 MHz. The ADC produces BCK and LRCK and the ESP32 reads them (GPIO17, GPIO18). |
| System clock 256, 384 or 512 fS on SCKI, 3.072 to 36.864 MHz at 384 fS. SCKI is 5 V tolerant. | SCKI takes the same MCLK as the DACs (18.432 MHz at 384 fS), so ADC and DACs run at the same rate with no sample-rate converter. |
| Formats are 24-bit I2S (FMT low) or left-justified (FMT high). | Use I2S, FMT low. |
| MD0, MD1 and FMT have 50 kohm pull-downs inside and must be set before power-on. | MD1 to 3V3, MD0 and FMT open or low. Check the real module, its pads may differ. |
| No control port; mode and format are pins only. | No I2C address, no extra GPIO. |
| Digital output load is 20 pF maximum. VDD 3.3 V digital, VCC 5 V analog. | Short ADC output wires (section 5). The module needs 5 V for the analog side. |

The ADC can instead be the slave of an ESP32 RX channel that outputs BCK and
LRCK at 64 BCK per frame (GPIO17 and GPIO18 become outputs). The pins are the
same. Master mode is proposed because the ADC then derives BCK and LRCK from
SCKI, so ADC and DAC rates are locked by construction; the ESP32-driven pair
needs the RX and TX clock dividers to match exactly, which is not checked.

## 4a. Why the DAC bus is not 64 BCK per frame (HISTORICAL)

> **HISTORICAL.** This was the argument for one shared lane-0 clock under ADR 0015. ADR 0018 L1-B uses the second controller as its own 64 BCK plain-I2S master for DAC2, the option the first bullet below describes, and keeps lane 0 at 128 BCK for DAC0 and DAC1.

Each PCM5122 board is one two-channel, 32-bit DAC, so one board fits a 64 BCK
frame (plain I2S). Three boards do not:

- At 64 BCK per frame a data line carries one board. The ESP-IDF I2S driver
  shows one data line per TX channel and the ESP32-S3 has two controllers, so
  plain I2S drives two boards (4 channels), not three.
- Putting three boards on fewer lines needs TDM, and the PCM5122 allows TDM at
  48 kHz only with BCK = 128 x fS or 256 x fS per frame (TI SLAS763C, as cited in
  `board_config.h`). The ESP32-S3 caps a frame at 128.
- So the DAC bus stays at 128 BCK and the ADC gets its own 64 BCK clock pair.

If four DAC channels were enough, a two-board plain-I2S bus at 64 BCK could
share BCLK and WS with the ADC. The 2.1 plan needs six outputs (slots 0 to 5).

## 5. Wire lengths

The numbers below are engineering estimates, not datasheet values, except the
20 pF. Confirm with a scope and record it in `docs/bringup-log.md`.

- ADC output (DOUT only under ADR 0018; BCK and LRCK are now inputs from lane 1):
  the datasheet limits the load to 20 pF. Loose hookup wire is roughly 50 to
  100 pF per metre (assumed), so keep it at 10 cm or less, with a ground wire
  beside it.
- DAC lanes (lane 0 MCLK, BCLK, WS, DOUT0; lane 1 MCLK1, BCLK1, WS1, DOUT2): the
  edge rate sets the limit, not the 3.072, 6.144 or 18.432 MHz frequency. With an assumed 3 ns edge and 5.5 ns per metre
  in the wire, a wire acts as lumped up to about 3 / 6 / 5.5 = 9 cm. Keep each
  branch at about 10 cm or less, route each lane as one bundle with a ground wire
  in it, and keep the 33 ohm series resistor at the ESP32 end.
- ADR 0035: place DAC0 and DAC1 next to the left header and DAC2 and the ADC
  next to the right header, so each lane bundle stays short.
- I2C (SDA, SCL) at 100 kHz is not critical: the limit is the 400 pF bus
  capacitance of the I2C specification, which a few 30 cm wires do not reach.

## 6. I2C bus for the DAC configuration

SDA GPIO15, SCL GPIO16 (ADR 0035; GPIO8/9 before), 100 kHz (400 kHz after a
scope check), addresses 0x4C, 0x4D, 0x4E set by the A1 and A2 straps. The DAC
boards carry the pull-ups (`board_config.h`). I2C is mandatory, because the
PCM5122 does TDM only in software control (`docs/hw-pinmap.md` section 3), so
every register, including the TDM offset, is written over this bus. The PCM1808
is not on I2C.

## 7. Open items (HISTORICAL, ADR 0015 plan)

> **HISTORICAL.** Item 1 describes the ADR 0015 topology. Under ADR 0018 I2S1 is a master, and the ADC receive path is I2S1 RX on the lane 1 clocks (T42); the open points are listed in ADR 0018 "Open items". Item 2 (pin-matrix routing) stays open as in `docs/hw-pinmap.md` section 2.

1. ADR 0015 uses I2S0 as TX master (DAC0, DAC1) and I2S1 as TX slave reading the
   DAC bus BCLK and WS (DAC2). The ADC receive path needs an RX channel that takes
   BCK and LRCK from GPIO17 and GPIO18 while a TX channel on the same controller
   uses other clock pads. The ESP-IDF I2S documentation says each controller has
   separate RX and TX channels that can run on different clocks and slot
   configurations with separate GPIO pins, so I2S1 RX looks possible. That is the
   driver documentation, not the TRM: confirm in the TRM, then on the bench. If it
   fails, the ADC cannot coexist with the two-lane DAC feed and ADR 0015 needs a
   new look.
2. Routing I2S signals, including MCLK, to GPIO15 to 18 through the pin matrix
   (already open in `docs/hw-pinmap.md` section 2).

## 8. What the original PR did not do (HISTORICAL)

- It does not edit `board_config.h` or `hw-pinmap.md` (human-owned).
- It does not accept ADR 0015 or clear GATE-SPIKE.
- It does not fix the red `target-build` job; that needs T29b.
