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

## Listener EQ (draft; DSP side built in V2-07c)

Status: draft from the maintainer, 2026-12-03, revised the same day into a character model.
Agreed through Q26 to Q31 (docs/questions.md). V2-07c builds the design and the engine stage with
plain fixed filters (ADR 0037); styles, storage and the API are V2-07d (ADR 0038), the page V2-07e; adaptive shapes and
helpers come later (Q28). The listener EQ is a taste control for anyone on the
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

## App-style user page (implemented, V2-09b)

Status: implemented in web/index.html (V2-09b, 2026-12-04): knob, source selector, Sound page,
Device page, settings sheet with themes and accents, home-screen app mode (manifest and icon).
The volume knob is live since V2-07v (`vol_db`); the Sound page stays disabled until the device API has the EQ (V2-07); a "Preview the
controls" switch in the settings sheet lets them be tried without changing the device. Draft
text below from the maintainer's description, 2026-12-04. The maintainer gave examples ("volume
knob", "source as an analog switch", "EQ as a tap-to-open page", "slide up and down", "themes") and
left the final choices to the design; this section records those choices. It refines "How it
looks" above and covers the whole user page, not only the EQ.

### Feel

- It looks and behaves like a current phone app on iPhone and Android alike: a clean top bar,
  rounded cards, smooth page transitions, and controls that react under the finger. It follows
  neither platform's look so closely that it feels wrong on the other.
- One page layout that adapts to the screen: a single column on a phone (portrait or landscape),
  and on a laptop or tablet the same cards side by side in two or three columns, centred, never
  stretched edge to edge. No horizontal scrolling at any width from 320 px up.
- Text and controls scale with the phone's text-size setting; touch targets at least 44 to 48 px;
  usable with one hand; works with a mouse and keyboard too (arrow keys move the focused control).

### Controls (each matched to what it does)

| Field | Control | Why |
|---|---|---|
| Volume | A large rotary **knob** on the main page: drag around it (or up and down on it), with a ring that fills as it turns and the level in words or steps; tap **-** / **+** either side for fine steps. | A knob is what people expect for volume, and a drag gives fine control. |
| Source | A **switch** drawn like a hardware selector: a lever or rotary switch with one position per source (today only AUX), moving with a short click-like animation. Unavailable sources are shown but cannot be selected. | A source is a choice of one, like an analog input selector. |
| Sound (EQ) | A **card** showing the current style ("Sound: Warm"). Tapping it slides the EQ page in from the side; **Back** slides it out. | EQ is a detail screen, not a main-page control. |
| Style | Tap-to-select **chips** in a row. | Picking one of a few named choices. |
| EQ characters | **Sliders**, one per character, with a centre notch and worded steps. On a phone held upright they run left to right; on a wide screen they may stand upright like mixing-desk faders (slide up and down). | A slider shows "more or less" at a glance. |
| Sub level | The same slider with **Off** at its lowest step. | See "Range" above. |
| Theme and rarely used choices | A **sheet that slides up** from the bottom with a list to tap. | Keeps the main page clean. |
| On/off settings (EQ on, enhancements below) | **Switches**. | Two states. |

### Themes

- **System** (default): follows the phone or computer light or dark setting.
- **Light** and **Dark**, plus a small set of accent colours.
- Optionally one "hardware" look (for example dark brushed metal for the knob and switch) if it
  costs little. The theme is a browser preference stored in that browser, not on the device, so it
  never writes to the device flash.

### Performance

- One self-contained page served by the device from flash: no external fonts, scripts, icons or
  frameworks (X5), plain HTML, CSS and a small script. Target: the page is fully usable within one
  second on a mid-range phone on the device Wi-Fi; compressed size well under 50 KB.
- Animations use only transforms and opacity so they stay smooth (60 frames per second) on modest
  phones; motion is reduced when the phone asks for reduced motion.
- A control sends at most a few updates per second while it moves (the device limit is 4 per
  second, V2-06) and the last value always arrives; the page never waits on the device to redraw.
- Home-screen app (maintainer, 2026-12-04, instead of HTTPS): "Add to Home Screen" opens the page
  full screen without the address bar or the "Not secure" label. iPhone Safari honours this over
  HTTP; whether Android Chrome opens it standalone over HTTP is not verified (UNVERIFIED). A native
  companion app is a V3 option.
- The device serves the page with little RAM; the page must not need large or many parallel
  requests. Today the web server does not yet fit in internal RAM next to Wi-Fi and audio
  (docs/bringup-log.md, V2-08c); that is fixed first (V2-08d).

## Wi-Fi setup over Bluetooth on every platform (requirement)

- Wi-Fi setup over Bluetooth works from iPhone, Android and Windows (maintainer, 2026-12-04).
- iPhone and Android: the Espressif "ESP BLE Provisioning" app (security 2, user `wifiprov`, the
  code from `prov pop`).
- Windows: `esp_prov` works today (agent run 2026-12-04, docs/bringup-log.md, V2-08c). As an
  option for later, a setup page using Web Bluetooth in Chrome or Edge would work on Windows and
  Android without an app; Safari on iPhone does not support Web Bluetooth, so iPhone keeps the app.
- Each platform is tested on the board before this requirement is marked done.

## Sound enhancements (draft for V2 and V3, not implemented)

Status: proposal, 2026-12-04, from the maintainer's list of psychoacoustic and dynamic techniques.
Every enhancement has its own on/off switch, is **off by default** unless noted, and has a
level-matched **Pure** switch that turns all of them off at once for honest comparison. All of
them run before the crossover output chains and before the protection stage; none of them can
change, bypass or loosen protection (S5). Each one adds per-sample work on core 1 and is measured
against the timing budget before it ships (R5).

| Enhancement | What the listener hears | Proposal | Version |
|---|---|---|---|
| **Fuller sound at low volume** (loudness compensation) | Bass and a little treble come back as the volume goes down, so quiet listening is not thin; at normal volume it fades to flat. | Yes. Shelves follow an equal-loudness model against the volume position; folded into the EQ pre-volume rule, so it never makes anything louder than flat EQ at the same volume. | V2 (already in the EQ draft as optional) |
| **Virtual bass** (missing fundamental) | When the sub is off (Sub level Off, or no sub connected), the speakers still give a sense of deep bass: the brain hears the low note from its overtones. | Yes, and it is the one most worth building for "sub not connected". Band-limit the low bass (about 40 to 100 Hz), make 2nd to 4th harmonics with a gentle waveshaper, filter and mix them into the speakers. Automatic when the sub is off, with an on/off switch. | V3 |
| **Bass punch** (transient shaping) | Kick drum and bass attacks feel tighter and more physical, without more bass level. | Maybe: an envelope-follower transient shaper on the bass band only, small range. Could replace or extend the Punch character. | V3 |
| **Night mode** (multiband compression) | Loud moments are tamed and quiet dialogue is lifted, for late-night or background listening. | Yes, as the existing "Night" style made dynamic: 2 or 3 bands, gentle ratios. Off for normal listening. | V3 |
| **Wide stereo** | A wider image from speakers that are close together. | Maybe, for the mids and highs only. Bass stays mono: below about 120 Hz the sub and speakers must stay in phase, so bass widening is rejected. | V3 |
| **Sub-octave synthesis** (sub-harmonics) | Extra deep bass made one octave below the music. | Not recommended: it adds content the recording never had and pushes the most energy into the subs and the protection limits. Only as an off-by-default effect if the maintainer wants it, capped by protection. | V3 at most |
| **Excursion limiting and high-pass** | Speakers protected from bottoming out. | Already covered: the mandatory protection stage (high-pass and limiter per output). A model-based excursion limiter needs driver data that only the maintainer can measure (S1); later, human-owned. | Protection (exists) |

Further proposals in the same spirit:

| Proposal | What it gives | Version |
|---|---|---|
| **Automatic bass routing when the sub is off** | With Sub level Off, the speakers' own safe low limit (from protection) decides how much bass they take; together with virtual bass the sound stays full without the sub. | V3 |
| **Sub phase and delay trim** | A simple "Sub alignment" control (0 or 180 degrees and a few milliseconds) to make the sub and speakers blend at the listening seat. Admin-level, not on the listener page. | V2 (admin) |
| **Dither at the output** | Clean, low-level detail in fades when the 32-bit floating-point audio is reduced to the DAC word length. Very cheap; on by default; inaudible except as an improvement. | V2 |
| **Level-matched A/B** | Turning EQ or an enhancement on or off keeps the same loudness, so "better" is not just "louder". | V2 |
| **Auto standby** | Outputs mute (through the ramp) after a long silence and return when signal returns. | V3, needs the maintainer's choice of timeout |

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
