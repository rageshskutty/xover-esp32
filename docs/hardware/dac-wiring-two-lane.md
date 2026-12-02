# PCM5122 x3 wiring for the two-lane feed (ADR 0018)

Status: PROPOSED. Nothing here is HW-VERIFIED. Every number below is from
`firmware/main/board_config.h` or ADR 0018 (Accepted 2026-12-01, D-LANE1 = L1-B),
and every hardware statement is UNVERIFIED until a human records the wiring
check in `docs/bringup-log.md`. Re-baselined by T33 on 2026-12-03; the earlier
version of this note described ADR 0015 Option A (I2S1 as a slave on the lane 0
BCLK and WS pads) and is in the git history.

Sources: `firmware/main/board_config.h`, `docs/adr/0018-tdm-two-masters.md`,
`docs/adr/0015-tdm-feed-two-lanes.md` (TRM and datasheet checks),
`docs/hardware/adafruit-pcm5122-breakout.md` (pad names, straps, CLK Dir
jumper), TI SLAS763C as cited in those files, and the front and back photos of
the breakout supplied on 2026-11-25 (PHOTO-OBSERVED).

## 1. What ADR 0018 changes on the DAC side

| Item | One-bus plan (historical, before ADR 0015) | ADR 0018 (current) |
|---|---|---|
| Controllers | I2S0 only | I2S0 master (lane 0) and I2S1 master (lane 1) |
| Lane 0 frame | one frame for all three DACs | TDM, 4 slots x 32 bit = 128 BCK, BCK 6.144 MHz |
| Lane 1 frame | none | plain I2S, 2 slots x 32 bit = 64 BCK, BCK 3.072 MHz |
| MCLK (MCK pad) | 256 x fS | 384 x fS = 18.432 MHz on each lane |
| Clocks of DAC2 | shared with DAC0 and DAC1 | its own lane 1 pins (GPIO13, 11, 12) |
| DIN of DAC2 | shared data line | its own data line, DOUT2 (GPIO15) |
| DAC offsets (Reg 0x29) | three TDM offsets | DAC0 = 0, DAC1 = 64; DAC2 plain I2S, no offset |
| Jumper between lanes | none | none; no pad is shared between the lanes |

The ESP32-S3 caps a TDM frame at 128 BCK (ADR 0015, TRM check), which is why the
one-bus frame cannot be built. The two lanes start from two back-to-back
`i2s_channel_enable()` calls (ADR 0018 decision 4); the constant offset between
them has a 100 us budget (decision 6) and is checked by T40.

## 2. Wiring table

Pins approved by the maintainer on 2026-12-01 (ADR 0018) and set in
`board_config.h`.

| ESP32 signal | GPIO | DAC0 pad | DAC1 pad | DAC2 pad | Notes |
|---|---:|---|---|---|---|
| Lane 0 MCLK | 4 | MCK | MCK | not connected | 33 ohm series at the ESP32 end |
| Lane 0 BCLK | 5 | BCK | BCK | not connected | 33 ohm series |
| Lane 0 WS | 6 | WSEL | WSEL | not connected | 33 ohm series |
| Lane 0 DOUT0 | 7 | DIN | DIN | not connected | 33 ohm series; DAC0 and DAC1 share this line |
| Lane 1 MCLK1 | 13 | not connected | not connected | MCK | 33 ohm series; also PCM1808 SCKI |
| Lane 1 BCLK1 | 11 | not connected | not connected | BCK | 33 ohm series; also PCM1808 BCK |
| Lane 1 WS1 | 12 | not connected | not connected | WSEL | 33 ohm series; also PCM1808 LRCK |
| Lane 1 DOUT2 | 15 | not connected | not connected | DIN | 33 ohm series |
| I2C SDA | 8 | SDA | SDA | SDA | no external pull-up |
| I2C SCL | 9 | SCL | SCL | SCL | no external pull-up |
| DAC mute | 10 | MUTE | MUTE | MUTE | One shared 470 ohm pull-down from GPIO10/MUTE net to GND; per-board 10 kΩ pull-ups and active-low truth table in hw-pinmap.md section 6.1 |
| 3V3 | | VIN | VIN | VIN | |
| GND | | GND | GND | GND | star ground; both GND pads |

The PCM1808 aux ADC (data on GPIO16) is in `shield-wiring.md`.

Straps, CLK Dir jumper and addresses are unchanged from `hw-pinmap.md`
section 3 (MOD1 open, MOD2 to 3V3, A1/A2 as 0x4C / 0x4D / 0x4E, "CLK Dir Sel"
open on all three, so every board takes its clock from the ESP32 as secondary).

DAC2 must not be tied to any lane 0 line. Wiring DIN, MCK, BCK or WSEL of DAC2
to GPIO4 to 7 and then enabling lane 1 would put two drivers on one DAC2 input.

## 2a. Pad order on the breakout (PHOTO-OBSERVED)

Front photo, bottom edge, left to right (labels alternate above and below the
pads, so each label belongs to the pad nearest it):

VIN, GND, WSEL, DIN, BCK, MCK, MUTE, Lout, GND, Rout

So the four I2S signals sit side by side: WSEL, DIN, BCK, MCK. The audio-side
GND is the second GND (between Lout and Rout), next to the line outputs; the
first GND, beside VIN, is the power-side ground.

Front photo, top edge: the printed labels are FMT, A1, AGN, A2, MOD1, MOD2,
SDA, SCL, ATT0, FILT, DEEM, alternating above and below the pads. I count 10
pads against 11 printed labels, and the photo's resolution does not settle
which label belongs to which pad. Do not wire the strap and I2C pads from this
photo alone; check the Adafruit Pinouts page or the board itself first, and
photograph the wired board for the bring-up log.

Back photo: "CLK Dir Sel" jumper pad is at the top centre, under the
"PCM5122 I2S DAC" title. The board markings read "112-dB 16/20/24/32-Bit",
"I2S, LJ, RJ, TDM/DSP", "Hardware / I2C / SPI Control", "3.3V Logic,
MCLK-optional" and "Line Out 1KΩ Min. Not AC-coupled", which agree with
`adafruit-pcm5122-breakout.md` section 2. The photos do not show whether the
jumper is open on the three boards actually bought.

## 3. Slot plan

| Lane | Data pin | DAC | Slots | Reg 0x29 AOFS | Reg 0x28 |
|---|---|---|---|---:|---|
| 0 | GPIO7 | DAC0 | 0, 1 | 0 | AFMT 01 (TDM), ALEN 11 (32 bit) |
| 0 | GPIO7 | DAC1 | 2, 3 | 64 | same |
| 1 | GPIO15 | DAC2 | I2S left, right | not used | AFMT I2S, ALEN 32 bit; code not recorded (`docs/questions.md` Q14) |

Output assignment (low/high/sub) is still the earlier placeholder and is not
decided here.

## 4. What to re-check on the real boards

1. Each board's DIN, MCK, BCK and WSEL pads: continuity to the intended ESP32
   header pin of its lane before power, and none to the other lane.
2. DAC2 has no connection to GPIO4, 5, 6 or 7.
3. CLK Dir jumper open on all three (photograph each).
4. Scope: MCK = 18.432 MHz on both lanes; BCK = 6.144 MHz on lane 0 and
   3.072 MHz on lane 1; the lane 1 WS edge against the lane 0 WS edge is a
   constant offset inside the 100 us budget (ADR 0018). Take setup/hold limits
   from the datasheet timing table, not from memory.
5. Clock status (Reg 0x5F, mask 0x05) reads valid on all three boards.
6. Record everything in `docs/bringup-log.md`; that file is the only source of
   HW-VERIFIED.

## 5. Not decided here

The Reg 0x28 code for DAC2 (`docs/questions.md` Q14), the lane offset with
Wi-Fi active (T40) and the output assignment per channel.
