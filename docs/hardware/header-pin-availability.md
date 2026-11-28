# Dev-board header pin availability and DAC2 / ADC pin proposal

Status: PROPOSED. Nothing here is HW-VERIFIED. This note does not change
`firmware/main/board_config.h`, `docs/hw-pinmap.md` or any ADR, and it does not
close GATE-DOUT2. The maintainer closes the gate by approving GPIO15 below in
review, or by naming another pin; a later task PR then edits the CODEOWNERS
files.

Sources: photo of the bring-up board (seller photo, ESP32-S3-WROOM-1 N16R8,
two USB-C ports), supplied 2026-11-28 (PHOTO-OBSERVED); ESP32-S3-WROOM-1
datasheet Figure 8-1 (module schematic) and Figure 9-1 (peripheral schematic),
supplied 2026-11-28 (DATASHEET); `docs/hw-pinmap.md`;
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

| Signal | GPIO | Header position | Why |
|---|---:|---|---|
| DAC2 data line (DOUT2, I2S1 lane 1) | 15 | left, directly after 7 | already the preferred value in `dout2-candidates.md`; runs beside the other I2S wires |
| ADC data (PCM1808 DOUT to the ESP32) | 16 | left, after 15 | next free pin in the same group |
| Reserved, ADC BCK and LRCK inputs | 17, 18 | left, after 16 | only if the ADC must be the clock master (open item 2); not used otherwise |
| Left free | 1, 2, 11, 12, 13, 14, 47 | | spare |

Both new signals sit between GPIO7 and GPIO8 on the left header, so the I2S
group stays together. 33 ohm series resistors at the ESP32 end follow the
existing rule for the DAC data wires; the ADC data input needs none on the
ESP32 side, but put one at the ADC end.

The PCM1808 has no control port as far as I know (hardware straps for format
and mode), so no I2C address or GPIO is proposed for it. This is unchecked
against the datasheet (S1).

## 4. Open items for the ADC (not decided here)

1. Clock ratios. ADR 0015 changes BCK to 6.144 MHz (128 fS) and MCLK to
   18.432 MHz (384 fS). Whether the PCM1808 accepts those in slave mode needs the
   TI datasheet.
2. Framing. The DAC bus is TDM. The PCM1808 produces standard two-channel
   I2S or left-justified data. ADR 0015 already gives I2S1 to the DAC2 slave
   lane, so which controller carries the ADC receive path is undecided and
   needs the ESP32-S3 TRM (I2S controller, full-duplex clock sharing).
3. If item 1 or 2 fails in slave mode, the ADC runs as master and GPIO17 and
   GPIO18 carry its BCK and LRCK to the chip. That is a new maintainer decision.

## 5. What this PR does not do

- It does not edit `board_config.h` or `hw-pinmap.md` (human-owned).
- It does not accept ADR 0015 or clear GATE-SPIKE.
- It does not fix the red `target-build` job; that needs T29b.
