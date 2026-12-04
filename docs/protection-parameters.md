# Protection parameters: a designer guide

Status: guidance for the speaker designer. Every number derived this way is
UNVERIFIED until a bench measurement of the real driver, amplifier and supply
is recorded (ADR 0014 section 3 caveat, AGENTS V1). Nothing in this guide is
a hardware fact of this project; the worked example uses made-up numbers.

## 1. The trust boundary

The firmware (`dspprot`, ADR 0021) runs generic blocks driven only by the
abstract values in the device JSON `protection.outputs[]` record. It never sees
Xmax, Pe, Re, amplifier gain, rail voltage or a VituixCAD project (ADR 0014
section 1). The designer folds those into five kinds of parameter:

| Physical limit | Firmware block | JSON fields |
|---|---|---|
| Cone excursion (Xmax) | weighted instantaneous peak detector, hold, lookahead limiter | `weighting`, `peak_threshold_dbfs`, `hold_ms`, `release_ms` |
| Voice-coil and magnet heating (Pe) | 1 or 2 unweighted RMS stages | `thermal[].rms_threshold_dbfs`, `thermal[].rms_tau_ms` |
| Amplifier clipping | final sample clamp | `ceiling_dbfs` |
| Stereo image of a matched pair | shared gain | top-level `links` |

The firmware cannot tell whether the values are right. It only checks ranges,
filter stability and the cross-field rules of `configs/schema.json`.

## 2. From sample value to voltage at the driver

All thresholds are in dBFS of the output samples, full scale = 1.0. You need
two numbers from your own hardware (datasheet plus measurement, never a guess):

- `V_FS`: the DAC output peak voltage for a sample of 1.0 (a full-scale sine
  quoted as V rms has peak `sqrt(2)` times that), after any output stage.
- `G`: the amplifier voltage gain in V/V at the setting you will use.

A sample value `s` then gives `v = s * V_FS * G` volts at the speaker terminals
(peak), and a sample RMS `r` gives `r * V_FS * G` volts RMS. Write
`V_1 = V_FS * G` (volts at the driver for full scale).

`dBFS(v) = 20 * log10(v / V_1)`. A result above 0 dBFS means the amplifier
cannot reach that limit from a full-scale signal; use 0 in the JSON then
(schema maximum) and the block is effectively idle.

## 3. Ceiling: amplifier clipping

`ceiling_dbfs = dBFS(V_clip) - M_c`, where `V_clip` is the peak output voltage
at which the amplifier clips into the actual load with the supply loaded (rail
sag included), and `M_c` a margin (for example 0.5 to 1 dB). The ceiling is a
hard sample clamp after the limiter: it stops digital overs and keeps the amp
out of clipping for steady signals. It is not an excursion or thermal limiter
and does not protect a tweeter from low-frequency content (ADR 0014 P5).

## 4. Peak path: excursion (Xmax)

1. In VituixCAD (or any driver simulator) get the cone excursion per volt at
   the terminals, `X_v(f)` in mm/V, for the driver in its enclosure, without
   the crossover. The output chain is editable over the network, so the
   weighting must hold for any chain edit (ADR 0014 P5): model the driver, not
   the crossover.
2. Choose weighting filters `W(f)` (at most 4, the same parametric types as
   output chains, boost at most +12 dB per filter) whose magnitude is an upper
   bound of `X_v(f) / X_ref` over 20 Hz to Nyquist, with `X_ref` a reference
   excursion per volt you pick (usually the low-frequency plateau of a sealed
   box). Never let `|W|` fall below the true curve: a lower weighting reads
   less excursion than happens.
   - Sealed box: `X_v` is a second-order low-pass at the box resonance `Fc`
     with `Qtc`; one `lp2` at `f_hz = Fc`, `q = Qtc` with `X_ref` = the
     plateau below `Fc` is the textbook fit.
   - Vented box: excursion dips at the tuning frequency and rises steeply
     below it. Do not model the dip; use an envelope (for example an `lp2`
     through the upper peak) so the weighting stays above the curve.
   - Tweeter or midrange: excursion per volt rises towards the driver
     resonance and stays high below it, so the weighting must read
     low-frequency content as large (P5). If the crossover high-pass is
     removed by a user, only this weighting protects the driver.
3. `peak_threshold_dbfs = 20 * log10(X_lim / (V_1 * X_ref))` with
   `X_lim = Xmax * 10^(-M_x / 20)`. `M_x` is the excursion margin of ADR 0014:
   1 to 2 dB is a starting suggestion, not a validated value. Verify it with
   burst measurements on the real driver.
4. Group delay rule (ADR 0014 section 3): the weighting's low-frequency group
   delay must stay below L - A = 10 ms (lookahead 12 ms minus attack 2 ms),
   or the limiter acts after the excursion. For a second-order weighting the
   delay is about `1 / (Q * 2 * pi * Fc)`: 7.5 ms at 30 Hz with Q 0.707, so
   sealed weightings down to about 30 Hz fit; lower or vented alignments are
   outside the contract.
5. `hold_ms`: at least half the period of the lowest frequency the driver will
   reproduce, `1000 / (2 * f_low)`, so the gain does not follow the waveform
   within a cycle (17 ms for 30 Hz). The firmware also never holds for less
   than 481 samples (10 ms) so that audio still inside the 12 ms lookahead is
   covered by the gain it caused (ADR 0021).
6. `release_ms` (20 to 5000): how fast the gain recovers once the peak has
   passed. Short values pump audibly, long values hold the level down after
   a transient; 100 to 300 ms is a common starting range. It does not change
   the protection, only the recovery.

## 5. Thermal stages: power handling

The RMS detectors see the unweighted post-chain signal (ADR 0014 section 3).
Each stage is a one-pole average of the squared samples with time constant
`rms_tau_ms`; the gain reduction makes its RMS settle at the threshold.

1. Convert a power rating to a voltage: `V_rms = sqrt(P * R)`. Use the voice-
   coil DC resistance `Re` for `R`: the impedance is never below `Re`, so this
   bounds the dissipated power from above (conservative).
2. `rms_threshold_dbfs = 20 * log10(V_rms / V_1) - M_t`, with a thermal margin
   `M_t`. The RMS reference is the RMS of the samples with full scale 1.0, so
   a full-scale sine reads -3.01 dBFS (schema description).
3. Stage 1 (short `rms_tau_ms`, higher threshold) models the voice coil: its
   thermal time constant from the manufacturer or a measurement (typically
   seconds) and a short-term power such as the rated program power.
   Stage 2 (longer tau, lower threshold) models the magnet and frame with the
   long-term rating `Pe`. Time constants must strictly increase; the schema
   limits them to 100 ms .. 60 s, so a magnet constant of minutes is modelled
   by 60 s with a correspondingly conservative threshold.
4. One stage is allowed when only `Pe` is known.

## 6. Links

`links` groups outputs that must keep the same gain, such as the left and
right woofer of a stereo pair, so the image does not shift when one side is
limited. Every member takes the largest reduction of the group, so linking
only adds attenuation. Do not link different ways of one speaker.

## 7. Worked example (synthetic numbers only)

Not a real driver, amplifier or DAC. Do not flash these values to hardware.

- `V_FS` 2.83 V peak (2.0 V rms full-scale sine), amplifier `G` 10 V/V,
  so `V_1` = 28.3 V.
- Amplifier clips at 25 V peak into the load, supply loaded: `ceiling_dbfs`
  = 20 log10(25 / 28.3) - 0.5 = -1.58 dB.
- Sealed woofer, `Fc` 45 Hz, `Qtc` 0.71, plateau `X_ref` 0.5 mm/V, `Xmax`
  6 mm, `M_x` 1.5 dB: `X_lim` = 5.05 mm, `peak_threshold_dbfs` =
  20 log10(5.05 / (28.3 * 0.5)) = -8.95 dB; weighting `lp2` 45 Hz, q 0.71;
  `hold_ms` 17 (30 Hz lowest), `release_ms` 200.
- `Re` 3.2 ohm, `Pe` 60 W: `V_rms` = 13.9 V, with `M_t` 1 dB the stage-2
  threshold is 20 log10(13.9 / 28.3) - 1 = -7.2 dB at tau 60000 ms; a
  stage 1 at 150 W for a 5 s voice-coil constant gives 21.9 V, -3.2 dB at
  tau 5000 ms.

```json
{"id": "woofer_l", "weighting": [{"type": "lp2", "f_hz": 45, "q": 0.71, "gain_db": 0}],
 "peak_threshold_dbfs": -8.95, "hold_ms": 17, "release_ms": 200,
 "thermal": [{"rms_threshold_dbfs": -3.2, "rms_tau_ms": 5000},
             {"rms_threshold_dbfs": -7.2, "rms_tau_ms": 60000}],
 "ceiling_dbfs": -1.58}
```

## Tool: `tools/protection_designer.py`

It applies sections 3 to 5 to a two-column curve file (Hz, peak excursion in mm, driver in its box
without crossover or EQ, 20 Hz or lower up to at least 1 kHz). Export or convert the simulator's
excursion data to that form and check the unit (peak, not rms) and the drive voltage. Every
number below is a placeholder, not a value to use:

```
python tools/protection_designer.py curve.txt --id subwoofer --sim-vrms 2.83 \
  --v-fs-peak 28.3 --xmax-mm 6 --x-margin-db 1.5 --re-ohm 3.2 --thermal 150:5000 \
  --thermal 60:60000 --thermal-margin-db 1 --v-clip-peak 25 --clip-margin-db 0.5 \
  --f-low-hz 30 --release-ms 200
```

The weighting is one `lp2` scaled so that it never reads below the supplied points; between and
above the points nothing is checked. Read `max_over_read_db_below_200hz`: a large value means the
curve is not sealed-box shaped and the limiter will act earlier than needed. For one amplifier
channel per voice coil, give voltage, power and `Re` per channel, with the curve simulated for
both coils driven.

## 8. What this does not give you

- A linear model: real drivers are non-linear near Xmax, vented boxes below
  tuning excurse more than the model, and the instantaneous-peak detector
  reacts after the excursion by the weighting's group delay (ADR 0014
  section 3 caveat). Keep `M_x` and verify with bursts.
- Independence from hardware protection: mute at boot, DC blocking, a fuse or
  PTC on the subwoofer and a dummy load for first bring-up stay mandatory
  (ADR 0014 section 5).
- Validated limiter timing: lookahead 12 ms and attack 2 ms are host
  screening results; the bench overshoot measurement is the real gate.
