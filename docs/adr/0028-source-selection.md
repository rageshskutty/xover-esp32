# ADR 0028: audio source selection by button and web page, with a spoken prompt

Status: Proposed (V2-00b). Adds a user control and puts prompt audio on the outputs. Needs the
maintainer's approval (docs/questions.md Q24) before cards V2-04 and V2-05 start.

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
4. **Web selection (station network).**
   - `GET /api/source` returns `{"src":"aux","list":["aux"]}`; no token needed, like status.
   - `PUT /api/source` with `{"src":"aux"}` needs the upload token (same check and limiter as
     `PUT /api/config`).
   - Unknown or unavailable names give `E_RANGE`. A change while the app is not in RUN or MUTED
     gives `E_BUSY`.
   - The main page `index.html` gains a source selector.
   - The admin access point (port 8080) does not get these routes: it stays protection-only (S4).
5. **Prompt audio.**
   - The prompt is a short mono clip in flash (16 kHz, 16-bit, at most 1 s each), upsampled to
     48 kHz. It is fed into the DSP input in place of the source for its duration, so it passes
     through the output chains and the protection stage like music (S5). It never goes straight
     to the DAC.
   - Fixed level: -20 dBFS peak at the input.
   - If the outputs are muted (unprovisioned, admin window, fault), no prompt plays. The LED shows
     the source number as short blinks instead (1 blink = first source).
   - The clips' origin and licence are recorded in docs/licenses.md (X4).
6. **No automatic detection in this version.** Two possible later paths:
   - a switched jack wired to a spare GPIO (a hardware change);
   - signal-present detection on each source, with a hold time.

   Either needs its own ADR.

## Consequences
- BOOT carries three gestures: click (source), 2 s + 2 s (provisioning) and a 5 s hold (admin).
  The click must be released within 1 s, the gesture needs 2 s holds and the admin needs 5 s, so
  they do not overlap. V2-04's tests prove it.
- The prompt clips add flash, but no RAM beyond one block buffer.
- A web client with the token can change the source. It cannot change protection (S4).

## Alternatives considered
- Pure LED feedback without a voice prompt: kept as the muted fallback only.
- Generating speech on the device: too large; clips are enough.
- Putting source routes on the admin AP: rejected, because the admin AP is for protection only
  and muted.
