# PCM5122 and ESP32-S3: findings that close or narrow the UNVERIFIED items

Status: DATASHEET-SOURCED. Nothing here is HW-VERIFIED. Each finding names the document
section it came from. Sources: TI SLAS763C (PCM5121/PCM5122 datasheet, Oct 2018) and the
ESP-IDF ESP32-S3 GPIO programming guide.

This note answers the UNVERIFIED lists in `docs/hw-pinmap.md` sections 2 and 4. The consolidated breakout pinout, strap/address guide and cross-reference to the Adafruit user guide and TI datasheet are in [docs/hardware/adafruit-pcm5122-breakout.md](hardware/adafruit-pcm5122-breakout.md).

## 1. Resolved from the datasheet

| Item | Finding | Source |
|---|---|---|
| TDM at 48 kHz needs BCK = 128 x fS or 256 x fS per frame | Confirmed. TDM/DSP rows: up to 48 kHz, BCK = 128 or 256 x fS. 192 BCK is not allowed. The ESP32-S3 caps a TDM frame at 128 BCK (ADR 0015, TRM check), so lane 0 is 4 slots of 32 bit = 128 BCK and DAC2 moves to its own plain-I2S lane at 64 BCK (ADR 0018, `board_config.h`). Corrected by T33: the earlier conclusion of one 8 x 32 frame is withdrawn | SLAS763C 8.3.2.1, Table 4; ADR 0015; ADR 0018 |
| Register 0x28 value | AFMT bits 5:4 = 01 (TDM/DSP), ALEN bits 1:0 = 11 (32 bit), so 0x13 | Table 83 |
| Register 0x28 for DAC2 on lane 1 (plain I2S, ADR 0018 L1-B) | AFMT bits 5:4: 00 = I2S, 01 = TDM/DSP, 10 = RTJ, 11 = LTJ (default 00). ALEN bits 1:0: 00 = 16, 01 = 20, 10 = 24, 11 = 32 bits (default 10). Reset value 0x02 (I2S, 24 bit). DAC2 gets AFMT 00, ALEN 11, so 0x03 (`pcm5122_ctl_init_i2s`, V1-18b, answers docs/questions.md Q14) | TI SLAS763C (Aug 2012, rev. Oct 2018), Table 83 p. 82 |
| Register 0x29 meaning | AOFS (8 bit) is the number of BCK from the start (MSB) of the audio frame to the start of the wanted sample. Offsets 0, 64 and 128 are valid values. Reset value 0 (no offset); DAC2 is written 0 explicitly (V1-18b) | Table 84, p. 83 |
| Frame start | Rising edge of LRCK is the frame start; LRCK high time must be at least one BCK | 8.3.2.2 note |
| Clock registers | None needed. In software mode, with a valid SCK, BCK and LRCK, the device auto-configures its clock tree and PLL. 48 kHz with SCK = 384 x fS = 18.432 MHz is a listed combination (Table 32; DTSR code 0111 in Table 104; ADR 0015 "Datasheet check"), and both lanes use it (ADR 0018 decision 3). Clock auto-set is on by default (Reg 0x25 DCAS = 0) | 8.3.6.2, Table 32, Table 82 |
| BCK limits | BCK must be stable between 32 and 256 x fS. Lane 0 (128 x fS) and lane 1 (64 x fS) are inside the range | Table 82 (IDBK), Table 4 |
| Clock-error status mask | The status byte is Page 0 / Register 95 (0x5F), Table 108. Bit 0 is CERF (Clock Error: 0 = clock valid, 1 = clock invalid); bit 2 is CKMF (Clock Missing). Therefore mask 0x05 selects exactly CERF and CKMF. Bit 1 CSRF (Clock Resync Request) and bit 4 LTSH (Latched Clock Halt) are separate status indications and are intentionally not included in this mask. The CERF field description continues on printed page 96. Here 0x05 is a bit mask, not a register address. | SLAS763C Table 108, printed pp. 95–96 |
| MUTE pin polarity and breakout path | SOURCE-RESOLVED: TI defines XSMT low = soft mute and high = soft un-mute. Adafruit's Pinouts/README say pull MUTE low to mute. The Adafruit Eagle schematic/netlist connects JP3 MUTE pad 7 directly to XSMT pin 25 and connects R1 resistor-pack gate G$4 (10 kΩ) from 3.3 V to the same net. No inverter is shown. The schematic's text “LOW = Mute Off / HIGH = Mute On” is therefore erroneous; it does not describe the circuit. With no external drive, the board's own pull-up makes the pad high/unmuted. | TI SLAS763C Pin Functions table (printed p. 6), section 8.3.3 (printed p. 19), section 10.2.1; Adafruit PCM5122 PCB schematic/netlist (R1 G$4, MUTE net, U1 XSMT, JP3 pin 7); Adafruit Pinouts |
| I2S routing to GPIO 4 to 7 | ESP-IDF states that on the ESP32-S3 any peripheral output signal can be routed to any GPIO through the GPIO matrix, IO MUX and RTC IO MUX. GPIO 4 to 7 are ordinary GPIOs (not strapping, not PSRAM, not USB, not JTAG). The lane 1 pins GPIO 11, 12, 13, 15 and the ADC data pin GPIO16 pass the same exclusion checks in `board_config.h` | ESP-IDF ESP32-S3 GPIO guide, GPIO Summary |

Not resolved by this: whether the 18.432 MHz MCLK (384 x fS, ADR 0018) through the GPIO matrix
meets timing on this board, on GPIO4 (lane 0) and GPIO13 (lane 1). That is a scope check at bring-up (P6 step 1).

## 2. Still UNVERIFIED

1. **Does each DAC's right sample follow its left sample immediately?** The datasheet
   text for Figures 16 to 18 says only "L-channel = FIRST, R-channel = LAST". The figures
   are images and could not be read here. Assumed: with 32-bit words the right sample is
   the next 32 BCK after the left. Test at bring-up: tone in the right slot only, then
   left slot only, per DAC.
2. **One-BCK ambiguity in the offset.** Figures 16 and 17 show OFFSET = 0 and OFFSET = 1
   as separate cases. The register text says the offset counts from the frame start, but
   not whether the first BCK of the sync pulse counts as 0. The ESP32 short-sync TDM mode
   may therefore need Reg 0x29 = 0, 64 or 1, 65 on lane 0. Test at bring-up: a tone only
   in slot 2 should appear on DAC 1 only. DAC2 on lane 1 is plain I2S and has no slot offset
   (ADR 0018, L1-B).
3. **Whether the ESP-IDF TDM driver's short sync matches the part.** The ESP-IDF I2S TDM
   documentation has not been read yet. Open until the T08 driver design.

## 3. Proposed register sequence for T08 (not built, for review)

Write while the audio clocks are stopped; the part powers down without clocks and still
answers on I2C.

| Step | Write | Meaning |
|---|---|---|
| 1 | Reg 0x00 = 0x00 | Select page 0 |
| 2 | Reg 0x28 = 0x13 on DAC 0 and DAC 1 (lane 0); Reg 0x28 = 0x03 on DAC 2 (lane 1) | TDM/DSP, 32 bit on lane 0; I2S, 32 bit on lane 1 |
| 3 | Reg 0x29 = 0 or 64 (DAC 0, 1); 0 on DAC 2 | Slot offset in BCK (subject to unverified item 2); no offset on DAC 2 |
| 4 | Start MCLK, BCK, WS from the ESP32 | Part auto-detects the clocks |
| 5 | After clocks are stable, release the MUTE line | Soft un-mute |

## 4. Readback checks that replace some scope work (candidate checklist steps)

All are read-only I2C reads on page 0. They show what the DAC actually sees.

Updated by T29c for the two-lane design (ADR 0015, ADR 0018): MCLK is 384 x fS on both
lanes, lane 0 (DAC0, DAC1) is 4-slot TDM and lane 1 (DAC2) is plain I2S. The expected
BCK per frame is derived in code from the lane constants in `firmware/main/board_config.h`
and passed to `pcm5122_status_is_running_48k_tdm`.

| Reg | Field | Expect (fS = 48 kHz, SCK 384 fS) |
|---|---|---|
| 0x5B (91) | DTFS | 011 (32 to 48 kHz) |
| 0x5B (91) | DTSR | 0111 (SCK = 384 fS; SLAS763C Table 104, ADR 0015) |
| 0x5C and 0x5D | DTBR | 128 on lane 0 (DAC0, DAC1); 64 on lane 1 (DAC2) |
| 0x5E (94) | clock status bits | all zero (valid) |
| 0x5F (95) | CERF | 0 (no clock error) |
| 0x76 (118) | PSTM | 0101 (Run) once clocks run and un-muted |
| 0x72 (114) | MTST | 11 with MUTE high (at or above 0.7 VDD); 00 with MUTE pulled low |

The MTST readback gives a second, firmware-visible check of the XSMT logic level and the
470 ohm pull-down level (steps P3.3 to P3.4 and P5.4), but it does not replace the
multimeter check on the assembled MUTE net. The polarity itself is source-resolved; the
assembled voltage and functional mute/unmute behaviour still require bring-up evidence.

## 5. Things to fix in the other docs once this is accepted

- `hw-pinmap.md` section 4: replace the three UNVERIFIED bullets with items 1 and 2 above.
- `hw-pinmap.md` section 2: change the "UNVERIFIED" I2S routing paragraph to the ESP-IDF finding, keeping the scope check.
- `hw-pinmap.md` section 4: state that no PLL or clock register writes are planned.
- `prebringup.md` Phase 5: add the readback table above as steps P5.8 onward.
