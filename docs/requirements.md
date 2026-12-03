# Requirements

## Product requirements

- Initial product: a 2.1 active crossover with stereo input and six output
  channels (left woofer, left tweeter, right woofer, right tweeter, sub A,
  sub B). The architecture must extend to 5.1 without a general-purpose
  graph editor.
- Target: ESP32-S3 with I2S TDM DAC output. Initial sample rate is 48 kHz.
- DSP executes on the ESP32-S3. The external speaker-design tool calculates
  crossover and equalization values; firmware validates and executes them.
- Configuration is uploaded as JSON over the device network interface.
- A speaker designer defines optional shared input pre-chains, per-output
  input mixes, and ordered per-output DSP chains.
- Each output receives a compiler-appended mandatory protection pipeline,
  system-wide power-budget enforcement, final clamp, ramp, and mute.
- The initial DSP block catalog reuses tested crossover, PEQ, shelf, all-pass,
  notch, biquad, gain, delay, polarity, and mix primitives where appropriate.
  FIR remains deferred.
- DSP processing runs on core 1; networking, decoding, configuration,
  validation, and chain construction run on core 0.

## Configuration rules

- Top-level configuration version key is `v`; sample-rate key is `fs`.
  Both are mandatory. The exact units and allowed values are defined in the
  schema.
- Unit-bearing key names are required for physical quantities.
- Every output must declare its input mix and ordered user chain and must
  match exactly one separately provisioned protected output record.
- The optional designer `protect` object may select only attack/release
  shape within provisioned bounds; omission uses provisioned defaults.
- Unknown keys and invalid/missing protected records reject.
- Uploaded configuration cannot change the separately provisioned protected
  block or weaken any device protection limit.
- A filter/model sample-rate mismatch, unstable coefficients, non-finite
  values, or unsupported model rejects the configuration.
- Room-correction boost is limited to approximately +3 dB in v1; cut is
  preferred. Exact enforcement is defined by the schema and validation task.
- Automatic trim is disabled in chain v1 because `auto_trim` is not in the
  schema. Over-limit candidates reject; user gain is never silently changed.
- The conservative static response bound is `Σ |w| · |H|`; phase
  cancellation between input channels is not credited.

## Protection requirements

- Protected data is provisioned separately as `drv`, `amp`, and
  `supply`; it is not part of uploaded speaker JSON.
- Each physical output has a provisioned frequency-dependent limit curve.
- Runtime limiters are gain-only and cannot boost.
- Sealed-box excursion protection uses the approved model based on
  `fc_hz`, `Qtc`, and `mm_per_v`; unsupported or invalid models fail closed.
- A required subsonic high-pass stage must be structurally present, and the
  actual chain response must also satisfy the provisioned curve at and around
  `min_freq_hz`. Presence alone is not proof of attenuation.
- User-authored limiter stages are rejected; the compiler owns mandatory
  protection stages.
- The final sample clamp must satisfy
  `abs(y) <= configured_ceiling`.
- The hardware volume/gain setting is pinned. Validate
  `vpk_at_0dbfs <= clip_v` against provisioned amplifier data.
- Missing or invalid protected data leaves outputs muted.

## Configuration lifecycle and safety

- Configuration changes are serialized. A concurrent mutation returns
  `E_BUSY` before building or writing a candidate.
- Persistence occurs only on an explicit user commit; slider edits and
  previews must not cause flash writes.
- The DSP owner acknowledges configuration transitions at a safe boundary.
  A timeout is fail-closed; the 250 ms value remains provisional pending
  human approval.
- `FAULT_MUTED` is currently assumed to remain latched until power-cycle and
  fresh validation. This is provisional and requires human safety review.
- Every start, stop, configuration transition, and fault uses controlled
  ramps and mute.
- No network/API path may modify protected data.

## Listener EQ (draft, not implemented)

Status: draft from the maintainer, 2026-12-03, revised the same day into a character model. Not
built yet; V2-07 waits until this is agreed. The listener EQ is a taste control for anyone on the
user page. It is not speaker tuning: the crossover, room correction and protection stay with the
admin.

### Design principles (how an audio engineer would build it for most listeners)

- **Styles first, fine-tuning second.** Most listeners never touch individual bands; they pick a
  sound they like. The EQ page opens with a row of styles. The character controls fine-tune the
  chosen style; moving one turns the style into **Custom**.
- **Characters, not frequencies.** Each name (Presence, Body, ...) is a character of the sound.
  Behind each name the engineer has shaped the region of sound it stands for, so one control does
  what the listener means, not what one filter does.
- **The shape adapts as the control moves.** A character is not a fixed filter turned up and down:
  - boosts are broad and gentle; cuts get narrower and more targeted, because a wide boost sounds
    natural and a narrow cut removes a problem without dulling the rest;
  - where it sounds better, the centre of a character moves a little with the amount (for
    example, more Air reaches higher so it adds sheen instead of harshness);
  - some characters bring a small helper: more Presence brings a light Sibilance guard (voices
    forward without hiss), more Body brings a light Boxiness guard (fuller without going boxy),
    more Punch tightens Rumble a little (a harder kick without boom).
- **Neighbours do not pile up.** When neighbouring characters are both turned up, their overlap
  is limited, so the combined sound never builds a hump that neither control asked for.
- **Small, safe range.** Every setting, alone or combined, stays pleasant for music, speech and
  film. No setting can make the system louder or push the drivers harder (see Volume and driver
  protection).

### Styles

| Style | What it does |
|---|---|
| Flat | The sound exactly as the speaker designer tuned it. |
| Warm | A little more Body and Punch, a little less Air. Relaxed, for long listening. |
| Clear voice | More Presence, less Body and Boxiness, with the Sibilance guard. For TV, podcasts, film dialogue. |
| Bright | More Air and a little more Presence. Open and detailed. |
| Bass+ | More Rumble and Punch, within the small range. |
| Night | Sub level low, Rumble down, Clear voice on. Keeps dialogue clear without shaking the room. |
| Custom | Shown when the listener has moved any control. |

### Characters

**Sub** (below 80 Hz, the subwoofers)

| Character | What you hear | Typical use |
|---|---|---|
| Rumble | The deepest bass, felt more than heard: film rumble, organ, deep synth. | More for weight; less if the room booms or things rattle. |
| Punch | The thump of a kick drum and the attack of a bass guitar. | More for a tighter, harder hit; less if it sounds thick. |
| Sub level | How loud the subs are against the speakers, down to **Off**. | Match the subs to the room; Off removes all deep bass and vibration (night, neighbours, or music you want without it). |

**Speakers** (above 80 Hz, the left and right speakers)

| Character | What you hear | Typical use |
|---|---|---|
| Body | The warmth and fullness of voices and instruments. | Careful: a little more feels fuller; too much sounds muddy. |
| Boxiness | A hollow, cardboard-box sound. | Less to remove the boxy sound. |
| Mids | The middle of most instruments and voices, where clarity lives. | Careful: too much sounds honky or nasal. |
| Presence | How close and forward voices sound. | More to bring vocals forward. |
| Sibilance | The hiss in "s", "t" and "ch" sounds. | Less when these sound harsh or spitty. |
| Air | Sparkle and openness at the very top. | More for brightness and sheen. |

Optional switch, off by default: **Fuller sound at low volume**. Ears hear less deep bass and
less top at low volume; when on, a little Rumble, Punch and Air are added as the volume goes down,
inside the same limits.

### How it looks (like an Android app)

- Follows the Android Material look: a top bar, cards, chips, sliders and switches; follows the
  phone's light or dark theme; touch targets at least 48 dp; usable with one hand.
- **Main page:** source as chips, a large volume slider, and a **Sound** card showing the current
  style (for example "Sound: Warm") with an arrow. Tapping the card opens the EQ page.
- **EQ page:**
  - top bar with a back arrow, the title "Sound", and an **EQ on/off** switch for an instant
    compare with Flat;
  - a scrolling row of style chips;
  - a small live curve that shows the overall shape, with no numbers or axes;
  - two cards, **Sub** and **Speakers**, each listing its characters with the name, the one-line
    description and a horizontal slider with a centre notch. The value is shown in words: "less",
    "a little less", "flat", "a little more", "more". Sub level shows "Off" at its lowest step.
- Changes are heard live while a slider moves, smoothly, with no clicks or jumps in level.
- The setting is saved when the listener leaves the EQ page (no flash write per slider move) and
  is kept across a power cycle.
- The page is served by the device and works with no internet: no external fonts, scripts or
  icons (X5).

### Range

- Each character moves a few worded steps either side of flat. Turning down may go a little
  further than turning up, because a cut rarely sounds bad and a boost easily does.
- One exception: **Sub level** goes all the way down to **Off**, which silences the subwoofers so a
  listener can avoid all vibration. Turning it back up returns to the level it had before. Upward,
  Sub level stays within the same small range as the characters.

### Volume and driver protection

- The listener volume keeps one locked range and the same feel whatever the EQ does. Behind it
  sits a hidden **pre-volume** at the input that makes room for the EQ:
  - when the EQ boosts anywhere, the pre-volume drops by the highest point of the combined EQ
    curve, so no frequency reaches the drivers louder than it would with the EQ flat at the same
    volume;
  - when boosts are reduced, or a cut overlaps a boost and lowers that highest point, the
    pre-volume comes back up by the same amount;
  - it never goes above its flat-EQ level (0 dB). Cuts alone cannot raise it, because the
    frequencies that are not cut would then play louder than with flat EQ, beyond what the
    protection settings were made for. If a cut-heavy setting sounds quieter, the listener turns
    the volume up within its normal range.
- The listener never sees the pre-volume. The mandatory protection stage still runs after the EQ,
  the crossover and the output chains, and nothing in the EQ can change or bypass it (S5).

### Where it runs

- The EQ runs once on the stereo input, before the crossover, so every output gets the same
  character and the cost is one set of filters per input channel, not per output. Sub level is
  the exception: it is a gain on the sub outputs.
- The two processor cores share the work:
  - core 0 (the Wi-Fi and web core) does the thinking: when a control moves, it works out the
    new filters, the adaptive shapes, the neighbour limit and the pre-volume;
  - core 1 (the audio core) runs the filters on every sample. Per-sample work stays on core 1
    because only that core can promise no dropouts while Wi-Fi is busy.
  - Core 0 hands the finished filters to core 1 in one atomic swap with a short gain ramp (R1,
    R2, R4, S7).
- The per-sample cost is small (about 16 filters in total, see the note below); it is measured on
  the board when built (R5).

### Technical note (for the implementer, not shown on the page)

Proposed starting points; listening tests set the final values, and ADR 0028 decision 5 is
amended to this model before V2-07 starts.

| Character | Region | Boost shape | Cut shape | Helper on boost |
|---|---|---|---|---|
| Rumble | below about 40 Hz | gentle low shelf | steeper low shelf | none |
| Punch | about 50 to 70 Hz | broad peak, Q about 0.7 | narrower peak, Q about 1.4 | Rumble trimmed by about a third of the boost |
| Body | about 100 to 250 Hz | broad peak near 150 Hz, Q about 0.7 | Q about 1.2 | Boxiness trimmed by about a quarter of the boost |
| Boxiness | about 250 to 500 Hz | Q about 0.9 | Q about 1.6 near 350 Hz | none |
| Mids | about 500 Hz to 1.5 kHz | Q about 0.8 | Q about 1.4 | none |
| Presence | about 1.5 to 4 kHz | broad peak near 2.5 kHz, Q about 0.7, centre moving up slightly with the amount | Q about 1.2 | Sibilance trimmed by about a third of the boost |
| Sibilance | about 5 to 8 kHz | Q about 1.0 | narrow, Q about 2, near 6.5 kHz | none |
| Air | above about 8 kHz | high shelf near 10 kHz, corner moving up with the amount | shelf near 8 kHz | none |

- Helpers are folded into the neighbour's own filter gain, so they add no filters: 8 biquads per
  input channel, 16 in total.
- Limits: at most 6 dB cut and 3 dB boost per character at its strongest point (3 dB matches the
  room-correction boost limit), in steps of about 1.5 dB. The neighbour limit scales boosts down
  until the combined curve is within +3 dB everywhere on the log grid from 20 Hz to Nyquist.
- Pre-volume: `-max(0, peak of the combined curve)` on that grid, including the loudness switch.
- Sub level: a gain on the sub outputs, in the same steps, with Off as a ramped mute of those
  outputs (S7).
- Design in double precision on core 0, coefficients in internal SRAM (R3), swapped atomically.

## Human-owned decisions

- Exact ESP32-S3 module, flash size, PSRAM availability, and memory budget.
- ESP-IDF version and target I2S TDM API.
- GPIO map, MCLK/BCLK/WS/DOUT, I2C pins, DAC board model, addresses, straps,
  and slot mapping.
- Driver protection limits and cited driver data.
- Amplifier voltage/clip data, hardware gain setting, and supply budget.
- Protected `lim_bounds` and `lim_default` values for attack/release,
  sourced from owner-approved safety data. The designer may choose only
  attack/release shape within those bounds; omitted values use protected
  defaults. Non-zero look-ahead is rejected in v1.
- Flash endurance budget and final commit/persistence ordering.
- Hardware measurements and target timing/CPU budget.

No hardware value or protection limit may be inferred by an implementation
agent. See ADRs 0012 and 0013.
