# ADR 0028: user controls (source, EQ, volume) by button, user access point and web page

Status: Proposed (V2-00b). Adds a user control and puts prompt audio on the outputs. Needs the
maintainer's approval (docs/questions.md Q24) before cards V2-04 to V2-07 start.

## Context
V1 has one input, the PCM1808 AUX ADC (`audiosrc`, ADR 0020). Nothing selects between sources.
The maintainer wants:
- one button press to step through the sources;
- a prompt that says the selected source ("aux", "wifi", "usb");
- selection from the web page over Wi-Fi as well;
- a button pin that is easy to change, so a dedicated button can be added later.

For this version only AUX exists.

Facts this depends on:
- The only readable button is BOOT (GPIO0). RST is the EN reset (ADR 0027). BOOT already has:
  - a continuous 5 s hold: admin window (ADR 0022);
  - hold 2 s, release, hold 2 s: BLE provisioning gesture (ADR 0027, `prov_gesture`).
- The PCM1808 has no jack-detect output, so plugging a cable cannot be seen without new
  hardware.
- Outputs are muted until a committed protection block and a validated config exist (S2). The
  protection stage runs after every output chain and cannot be bypassed (S5).

## Decision
1. **Configurable pin.**
   - `board_config.h` gains `XOVER_PIN_SOURCE_BUTTON`, defaulting to `XOVER_PIN_ADMIN_BUTTON`
     (GPIO0), plus a pressed level.
   - The glue reads the source pin separately. When the two pins are the same, the click detector
     is fed from the same sample, after the admin and gesture logic.
   - Moving to a dedicated button later is a one-line change in board_config.h (a human-only
     pin-map decision, AGENTS section 2).
2. **Click (pure state machine, host-tested).**
   - A click is a press released within 1000 ms.
   - It is not a click if the press is consumed by the provisioning gesture, or if the gesture
     becomes armed during it (the hold reached 2 s).
   - No click is accepted while the admin window is open (outputs are muted there anyway).
   - A press that becomes the admin 5 s hold or the gesture is never a click.
   - Each click selects the next source in the list, wrapping around. Clicks within 300 ms of the
     previous one are ignored, so a bounce cannot skip a source.
3. **Source list.**
   - A fixed table in firmware: `{id, name, prompt clip, available()}`.
   - This version has one entry, `aux`; `wifi` and `usb` are added by later cards without changing
     the click or prompt code.
   - Unavailable sources are skipped.
   - The selection is stored in NVS (namespace `xover_app`, key `src`) and restored at boot.
   - Switching sources ramps the output down (>= 5 ms) and up (>= 20 ms) through the existing
     engine ramp (S7).
4. **User access point and user web page (for every listener, not only the admin).**
   - Two roles exist:
     - the **admin** sets the speaker-specific configuration and protection (S4, admin window,
       unchanged);
     - a **user** picks the source and adjusts a small user EQ and volume.
   - User controls are served on the station network (port 80) and on a **user access point**,
     so a phone can connect without a home router.
   - The ESP32-S3 has one soft-AP interface (`xonet_ap_start`/`xonet_ap_stop`), so the user AP
     and the admin AP never run at the same time. When the admin window opens, the user AP is
     stopped and the admin AP takes over. When the window closes, the user AP comes back.
   - The user AP is **not open**: WPA2-PSK. The passphrase is set from the USB console
     (`userap set <pass>`, at least 8 characters, never logged), and a random one is generated at
     first boot and shown with `userap show`.
   - SSID `xover-XXXX` (same MAC suffix rule as the admin AP), visible (not hidden).
   - The user AP can be turned off (`userap off`), for example when the station network is used.
   - User routes need **no upload token**. Joining the WPA2 network (or being on the home network)
     is the access control. The upload token stays required for `PUT /api/config` and commit.
   - Routes, identical on the station server and the user AP server:
     - `GET /api/user`: `{"src":"aux","list":["aux"],"vol_db":-20,"eq":{"bass_db":0,"treble_db":0}}`;
     - `PUT /api/user`: any subset of `src`, `vol_db`, `eq`;
     - `index.html` gains a user panel (source, volume, bass, treble).
   - The admin routes (`/admin`, port 8080) are never on the user AP or the station server (S4).
   - The user AP serves only the user panel and `GET /api/status`. Config upload and commit stay
     on the station server with the token.
   - Bounds (X3):
     - unknown keys or out-of-range values give `E_RANGE`, and nothing changes;
     - a change while the app is not in RUN or MUTED gives `E_BUSY`;
     - at most 4 user changes per second.
5. **User EQ and volume (bounded, always under protection).**
   - The user layer is separate from the admin's configuration document. It is not part of the
     device JSON and cannot change outputs, crossover filters, links or protection.
   - It is applied in the `pre` stage, before every output chain, so the protection stage still
     runs after it (S5).
   - Volume: -60 to 0 dB in 1 dB steps. 0 dB is the admin's configured level; the user can only
     turn down from there.
   - Bass: low shelf at 100 Hz; treble: high shelf at 8 kHz. Each is -12 to +6 dB in 1 dB steps.
     A boost is pre-compensated by lowering the volume by the same amount, so the user layer never
     adds net gain above 0 dB (S5: the protection weighting stays conservative for any in-spec
     edit).
   - The new coefficients are designed on core 0 (R4) and swapped atomically (R2), with a gain
     ramp of at least 5 ms down and 20 ms up for volume steps above 1 dB (S7).
   - Stored in NVS (`xover_app`/`user`) and restored at boot.
6. **Prompt audio.**
   - The prompt is a short mono clip in flash (16 kHz, 16-bit, at most 1 s each), upsampled to
     48 kHz. It is fed into the DSP input in place of the source for its duration, so it passes
     through the output chains and the protection stage like music (S5). It never goes straight
     to the DAC.
   - Fixed level: -20 dBFS peak at the input.
   - If the outputs are muted (unprovisioned, admin window, fault), no prompt plays. The LED shows
     the source number as short blinks instead (1 blink = first source).
   - The clips' origin and licence are recorded in docs/licenses.md (X4).
7. **No automatic detection in this version.** Two possible later paths:
   - a switched jack wired to a spare GPIO (a hardware change);
   - signal-present detection on each source, with a hold time.

   Either needs its own ADR.

## Consequences
- BOOT carries three gestures: click (source), 2 s + 2 s (provisioning) and a 5 s hold (admin).
  The click must be released within 1 s, the gesture needs 2 s holds and the admin needs 5 s, so
  they do not overlap. V2-04's tests prove it.
- The prompt clips add flash, but no RAM beyond one block buffer.
- Anyone who joins the user AP (WPA2) or the home network can change the source, volume and user
  EQ, but nothing else. Protection, configuration and the token stay out of reach (S4, S5).
- An always-on user AP plus the station costs internal RAM (AP+STA; no PSRAM). V2-06 must log the
  internal heap with the user AP up and a client connected, and the maintainer measures it. If it
  does not fit, the fallback is a user AP only while no station network is configured or
  connected.

## Alternatives considered
- Pure LED feedback without a voice prompt: kept as the muted fallback only.
- Generating speech on the device: too large; clips are enough.
- Putting user routes on the admin AP: rejected, because the admin AP is for protection only
  and muted.
- An open (passwordless) user AP: rejected, because anyone in range could change the volume.
- User EQ inside the device JSON: rejected, because every listener change would be a config
  transaction and would touch the admin's document.
