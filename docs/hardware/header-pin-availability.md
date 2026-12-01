# Dev-board header pin availability and DAC2 / ADC pin proposal

Status: PROPOSED. Nothing here is HW-VERIFIED. This note does not change
`firmware/main/board_config.h`, `docs/hw-pinmap.md` or any ADR, and it does not
close GATE-DOUT2. The maintainer closes the gate by approving GPIO15 below in
review, or by naming another pin; a later task PR then edits the CODEOWNERS
files.

> **Update 2026-12-01:** ADR 0018 (Proposed) replaces the shared BCLK and WS idea in this note. If it is accepted, lane 1 runs from its own pins and, under decision D-LANE1 = L1-B, a PCM1808 aux ADC becomes a slave of lane 1 at 64 BCK on `GPIO16` (data) with no BCK or LRCK pins of its own. The tables below are not yet updated; T33 does that. Nothing here is accepted.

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
| 4, 5, 6, 7 | in use | I2S MCLK, BCLK, WS, DOUT (lane 0) |
| 8, 9 | in use | I2C SDA, SCL |
| 10 | in use | DAC mute |
| 21 | in use | admin LED |
| 3, 45, 46 | excluded | strapping (Figure 8-1 note: on PSRAM modules GPIO45 does not change VDD_SPI) |
| 19, 20 | excluded | native USB D-, D+ (Figure 9-1, JP3 USB OTG) |
| 35, 36, 37 | excluded | octal PSRAM |
| 43, 44 | excluded | UART0 console (TXD0, RXD0, Figure 9-1 JP1) |
| 38, 48 | excluded | possible RGB LED data; the board does not label it |
| 39, 40, 41, 42 | excluded for now | default JTAG pins (Figure 9-1 JP2: TCK, TDO, TDI, TMS) |
| 1, 2, 11, 12, 13, 14, 15, 16, 17, 18, 47 | free | plain GPIO |

GPIO47: the note under Figure 9-1 puts IO47 and IO48 in the 1.8 V domain only
for the -N16R16V modules. The photo shows N16R8, so 47 should be 3.3 V. Confirm
the module marking before using it.

## 3. Proposed assignment

All audio wires leave from one contiguous block of the left header:
4, 5, 6, 7, 15, 16, 17, 18. SDA (8) follows it; SCL (9) is further on, past
GPIO3 and GPIO46 (strapping, never wire to them).

| Signal | ESP32 direction | GPIO | Connects to | Status |
|---|---|---:|---|---|
| I2S MCLK | out | 4 | DAC0, DAC1, DAC2 MCK and ADC SCKI | existing; gains one load |
| I2S BCLK | out | 5 | DAC0, DAC1, DAC2 BCK | existing |
| I2S WS | out | 6 | DAC0, DAC1, DAC2 WSEL | existing |
| I2S DOUT0 (lane 0) | out | 7 | DAC0 and DAC1 DIN | existing |
| I2S DOUT2 (lane 1) | out | 15 | DAC2 DIN only | proposed, closes GATE-DOUT2 |
| ADC DOUT | in | 16 | PCM1808 DOUT | proposed |
| ADC BCK | in | 17 | PCM1808 BCK (ADC is master) | proposed |
| ADC LRCK | in | 18 | PCM1808 LRCK (ADC is master) | proposed |
| Left free | | 1, 2, 11, 12, 13, 14, 47 | | spare |

Why GPIO15 is for I2S: ADR 0015 splits the six DAC channels over two TDM data
lanes that share one BCLK and WS. Each lane is 4 slots x 32 bit = 128 BCK per
frame (an 8 x 32 bit frame, 256 BCK, exceeds the ESP32-S3 limit of 128 BCK).
Lane 0 (GPIO7) carries DAC0 in slots 0 and 1 and DAC1 in slots 2 and 3. Lane 1
(GPIO15) carries DAC2 only, in slots 0 and 1 (offset 0); slots 2 and 3 are
unused. So GPIO15 is a transmit pin to one board, not two. It was found by
elimination: of the header GPIOs, 9 are in use, 16 are excluded (table in
section 2), which leaves 11 free pins. Electrically any of them works; 15 was
picked for position only, because it is the next header pin after GPIO7, so the
I2S wires form one bundle. GPIO16 is equally good.

## 4. PCM1808 ADC: what the datasheet forces (TI SLES177B)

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

## 4a. Why the DAC bus is not 64 BCK per frame

Each PCM5122 board is one two-channel, 32-bit DAC, so one board fits a 64 BCK
frame (plain I2S). Three boards do not:

- At 64 BCK per frame a data line carries one board. The ESP-IDF I2S driver
  shows one data line per TX channel and the ESP32-S3 has two controllers, so
  plain I2S drives two boards (4 channels), not three.
- Putting three boards on fewer lines needs TDM, and the PCM5122 allows TDM at
  48 kHz only with 128 or 256 BCK per frame (TI SLAS763C, as cited in
  `board_config.h`). The ESP32-S3 caps a frame at 128.
- So the DAC bus stays at 128 BCK and the ADC gets its own 64 BCK clock pair.

If four DAC channels were enough, a two-board plain-I2S bus at 64 BCK could
share BCLK and WS with the ADC. The 2.1 plan needs six outputs (slots 0 to 5).

## 5. Wire lengths

The numbers below are engineering estimates, not datasheet values, except the
20 pF. Confirm with a scope and record it in `docs/bringup-log.md`.

- ADC outputs (BCK, LRCK, DOUT): the datasheet limits the load to 20 pF. Loose
  hookup wire is roughly 50 to 100 pF per metre (assumed), so keep each of
  these at 10 cm or less, with a ground wire beside it.
- DAC bus (MCLK, BCLK, WS, DOUT0, DOUT2): the edge rate sets the limit, not the
  6.144 or 18.432 MHz frequency. With an assumed 3 ns edge and 5.5 ns per metre
  in the wire, a wire acts as lumped up to about 3 / 6 / 5.5 = 9 cm. Keep each
  branch at about 10 cm or less, route all five as one bundle with a ground wire
  in it, and keep the 33 ohm series resistor at the ESP32 end.
- Place the three DAC boards and the ADC board next to the left header block,
  so the bundle is the same short length to every board.
- I2C (SDA, SCL) at 100 kHz is not critical: the limit is the 400 pF bus
  capacitance of the I2C specification, which a few 30 cm wires do not reach.

## 6. I2C bus for the DAC configuration

Already assigned and unchanged: SDA GPIO8, SCL GPIO9, 100 kHz (400 kHz after a
scope check), addresses 0x4C, 0x4D, 0x4E set by the A1 and A2 straps. The DAC
boards carry the pull-ups (`board_config.h`). I2C is mandatory, because the
PCM5122 does TDM only in software control (`docs/hw-pinmap.md` section 3), so
every register, including the TDM offset, is written over this bus. The PCM1808
is not on I2C.

## 7. Open items (need the ESP32-S3 TRM, not decided here)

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

## 8. What this PR does not do

- It does not edit `board_config.h` or `hw-pinmap.md` (human-owned).
- It does not accept ADR 0015 or clear GATE-SPIKE.
- It does not fix the red `target-build` job; that needs T29b.
