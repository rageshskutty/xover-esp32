# Sound design notes (V2-26): proposals and open inputs

Recorded 2026-12-05 from design discussion. Everything here is a PROPOSAL or a calculation,
UNVERIFIED. Nothing is a hardware fact, a protection limit or a flashable value.

## 1. Static tone starting values (tune by ear after speaker correction)

| Filter | f | Q | Gain |
|---|---|---|---|
| Low shelf | 105 Hz | 0.7071 | +4 dB |
| Peak (mud) | 300 Hz | 1.0 | -2 dB |
| Peak (presence) | 3 kHz | 0.8 | +1.5 dB |
| High shelf | 9 kHz | 0.7071 | +1 dB |
| Optional peak (boxiness) | 500 Hz | 1.4 | -1.5 dB |

- Input trim about -7 dB, then check the combined peak gain (ADR 0017).
- These belong in the designer configuration, with a bypass. The listener EQ range (+3 / -6 dB,
  Q26) cannot express the +4 dB shelf.
- Keep a boxiness or mud cut only if measurement or listening supports it for that speaker.

## 2. Dynamic EQ bands in addition to those in V2-21 (input side, cut only)

| Band | Max cut | Attack / release |
|---|---|---|
| Mud, 200-500 Hz | 3 dB | 30 / 200 ms |
| Sibilance, 6-10 kHz | 4 dB | 2 / 80 ms |

Add after boom and harshness, and only if listening shows a need.

## 3. Sub power limit: 150 W continuous, 250 W peaks (method)

Assumes two voice coils, one amplifier channel each. Use the DC resistance Re
(docs/protection-parameters.md section 5). `V1` = measured amplifier output at 0 dBFS, V peak.

- Continuous, 75 W per coil: `Vrms = sqrt(75 * Re)`;
  `rms_threshold_dbfs = 20 log10(Vrms / V1)`, minus the chosen thermal margin.
- Peaks, 125 W sine per coil: `Vpk = sqrt(2 * 125 * Re)`;
  `ceiling_dbfs = 20 log10(Vpk / V1)`, never above the amplifier clip limit (section 3).

Illustration only, Re = 3.3 ohm and V1 = 45 V both ASSUMED: 15.7 Vrms gives -9.1 dBFS;
28.7 V peak gives -3.9 dBFS.

RMS stages act over their time constants, so short bursts can exceed 150 W. This does not limit
excursion; that is the weighted peak detector. Protection changes need the admin window (S4).

## 4. Tuning targets

- In-room response within +/-3 dB of the chosen target, 30 Hz to 10 kHz. A cancellation null may
  only be fixable by moving the speaker or seat.
- No audible distress at maximum volume; tonal choices compared level-matched within 0.2 dB.
- Calculated first axial room modes for the intended room: about 38, 59 and 63 Hz, and the second
  length mode at 75 Hz (c / 2L, rigid walls). Confirm by measurement at the seat.

## 5. Open hardware inputs (human only, S1)

| Input | Needed for |
|---|---|
| Amplifier output at 0 dBFS and clipping voltage under load, V peak, per channel type | all dBFS thresholds and ceilings |
| Sub driver data (Re, Xmax, power rating, thermal data if any), wiring, and an excursion export without crossover or LT | sub protection record (V2-25) |
| Official woofer datasheet | confirming Xmax, Re, Bl, Mms, power rating |
| Measured impedance of each built box (f0, Q) | Linkwitz transform and excursion weighting (Q35) |
