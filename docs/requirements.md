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

Status: draft from the maintainer, 2026-12-03. Not built yet; V2-07 waits until this is
agreed. Sub handling added the same day at the maintainer's request. The listener EQ is a small taste control for anyone on the user page. It is not
speaker tuning: the crossover, room correction and protection stay with the admin.

### What the listener sees

- The main user page shows the source and the volume, plus one **EQ** button.
- Tapping **EQ** opens a separate EQ page, the way a phone app opens a settings screen. That page
  has a **Back** button to the main page and a **Flat** button that sets every band to its
  middle position.
- The EQ page has two groups, because the subwoofers and the main speakers play different parts
  of the sound:
  - **Speakers**: six bands for the left and right speakers;
  - **Sub**: its own bands for the subwoofers only. They never change the main speakers, and the
    speaker bands never change the subs.
- Each band has a name and one line saying what it does. The page shows no frequencies or dB
  numbers. Bands are listed from the deepest sound to the highest.

**Sub**

| Band | What you hear | Typical use |
|---|---|---|
| Rumble | The deepest bass, felt more than heard: film rumble, organ, deep synth. | Turn up for more weight; turn down if the room booms or things rattle. |
| Punch | The thump of a kick drum and the attack of a bass guitar. | Turn up for a tighter, harder hit; turn down if it sounds thick. |
| Sub level | How loud the subs are against the speakers, down to **Off**. | Match the subs to the room; set Off to remove all deep bass and vibration (at night, for neighbours, or for music you want without it). |

**Speakers**

| Band | What you hear | Typical use |
|---|---|---|
| Body | The warmth and fullness of voices and instruments. | Careful: a little more feels fuller; too much sounds muddy. |
| Boxiness | A hollow, cardboard-box sound. | Turn down to remove the boxy sound. |
| Mids | The middle of most instruments and voices, where clarity lives. | Careful: too much sounds honky or nasal. |
| Presence | How close and forward voices sound. | Turn up to bring vocals forward. |
| Sibilance | The hiss in "s", "t" and "ch" sounds. | Turn down when these sound harsh or spitty. |
| Air | Sparkle and openness at the very top. | Turn up for brightness and sheen. |

### How far a band can move

- Each band moves in a few small steps from its middle (flat) position, labelled in words, for
  example "less", "a little less", "flat", "a little more", "more". It is not a free slider with
  a large range.
- The range is deliberately small: only as far as still sounds good. No setting of any band, or
  of all bands together, may make an ordinary source (music, speech, film) unpleasant: no
  boominess, muddiness, harshness or audible distortion.
- One exception to the small range: **Sub level** goes all the way down to **Off**, which silences
  the subwoofers completely, so a listener can avoid all vibration. Turning it back up returns to
  the level it had before. Upward, Sub level stays within the same small range as the bands.
- Turning a band down may go a little further than turning it up, because a cut rarely sounds
  bad and a boost easily does.
- Turning bands up never makes the system louder overall: the device lowers the volume to make
  room, so a boost cannot cause clipping or push the speakers harder (protection rules above).
- Changes are smooth, with no clicks or jumps in level.
- The setting is kept across a power cycle.

### Technical note (for the implementer, not shown on the page)

- ADR 0028 decision 5 put all seven bands on the input, before the crossover. This draft
  instead puts Rumble, Punch and Sub level on the sub outputs only, and the six speaker bands on
  the speaker outputs only, all before the protection stage (S5). The sub band shapes are new.
- The Sub group covers everything below 80 Hz (maintainer, 2026-12-03); the speaker bands work
  above it. As a proposal, both sub bands stay below 80 Hz: Rumble a low shelf for the deepest
  octave (roughly below 40 Hz), Punch a broad peak on the kick drum fundamental (roughly 50 to
  70 Hz). Sub level is a plain gain on the sub outputs.
- The speaker band shapes in ADR 0028 decision 5 stay. Its range of -12 dB to +6 dB is too wide for
  this requirement. The proposed limits are a cut of at most 6 dB and a boost of at most 3 dB
  per band (the same +3 dB boost limit as room correction), in steps of about 1.5 dB. Listening
  tests decide the final figures, and the ADR is amended before V2-07 starts.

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
