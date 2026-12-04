# ADR 0028: user controls (source, EQ, volume) on a user access point and web page

Status: Accepted. The maintainer approved it as drafted on 2026-12-03 (docs/questions.md Q24).
Amended 2026-12-03 by the maintainer: the source is selected on the web page (user access point
or station network) only. The BOOT click (decisions 1 and 2) and the spoken prompt (decision 6)
are withdrawn, and card V2-04 is dropped. Cards V2-05 to V2-07 may start in order.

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
1. **Configurable pin.** Withdrawn (amendment 2026-12-03). No source button; BOOT keeps only
   the provisioning gesture (ADR 0027) and the 5 s admin hold (ADR 0022).
2. **Click.** Withdrawn (amendment 2026-12-03). The source is changed with `PUT /api/user`
   from the user panel (decision 4).
3. **Source list.**
   - A fixed table in firmware: `{id, name, available()}`.
   - This version has one entry, `aux`; `wifi` and `usb` are added by later cards without changing
     the selection code.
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
   - Amendment 2026-12-05 (V2-27, maintainer: "the name of the AP is wrong it was renamed as
     xover-connect ... it will come only if the wifi password is not set, or if we press boot
     button"): the WPA2 user AP `xover-XXXX` is **off by default** (`USERAP_ENABLED_DEFAULT`,
     NVS `uap_on` absent means off). The only network a new device shows is the open setup network
     `xover-connect` (ADR 0034), when no home network is stored or on the BOOT gesture. `userap on`
     still turns the WPA2 user AP on for setups without a home router; the choice is remembered.
     Controls are reached on the home network (`http://xover.local/`).
   - User routes need **no upload token**. Joining the WPA2 network (or being on the home network)
     is the access control. The upload token stays required for `PUT /api/config` and commit.
   - Routes, identical on the station server and the user AP server:
     - `GET /api/user`: `{"src":"aux","list":["aux"],"vol_db":-20,"eq":{"rumble":0,"body":0,"boxiness":0,"mids":0,"presence":0,"sibilance":0,"air":0}}`;
     - `PUT /api/user`: any subset of `src`, `vol_db`, `eq`;
     - `index.html` gains a user panel (source, volume and the seven named EQ bands).
   - The admin routes (`/admin`, port 8080) are never on the user AP or the station server (S4).
   - Amendment 2026-12-03 (V2-06b, maintainer: "use port 80"): there is one HTTP server on port
     80, not a second server on 8081. Each request picks its route table with `xoweb_pick_table`
     (public in `xoweb_req.h`, host-tested): station clients get the station routes, user AP
     clients get only the user routes while the user AP is up, and admin AP clients get 404. The
     user page is `http://192.168.4.1/`.
   - Amendment 2026-12-04 (V2-09b, maintainer chose "app mode, no warning" over HTTPS): the
     page can be added to the home screen as an app. Two GET-only routes are added to both
     tables, `GET /manifest.json` (`XOWEB_ROUTE_MANIFEST`) and `GET /icon.png`
     (`XOWEB_ROUTE_ICON`), with no token and no body. HTTPS was rejected: no public certificate
     can be issued for 192.168.4.1 or a home-network address, a self-signed certificate shows a
     full-page warning, and TLS costs about 40 KB of internal RAM. The page holds no password
     field, so the browser shows no insecure-form warning.
   - The user AP serves only the user panel (with its manifest and icon) and `GET /api/status`. Config upload and commit stay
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
   - Amendment 2026-12-04 (V2-07v, maintainer: "proceed, keep the EQ questions"): volume ships
     on its own ahead of the EQ, which stays deferred. Public header changes: `dspchain.h` gains
     `dspengine_set_volume` and `DSPENGINE_VOL_RAMP_FRAMES` (1000 frames, both directions, S7);
     `xouser.h` gains `vol_db` in the request, `XOUSER_VOL_MIN_DB`/`MAX_DB`/`DEFAULT_DB` (-60, 0,
     -20) and a `vol_db` argument to `xouser_get_json`. The gain is applied in the engine right
     after the chain instead of in `pre`: for a linear chain this is the same signal, it costs no
     filter redesign, and the protection hook and ceiling still run after it (S5). Attenuation
     only: the engine refuses a gain above 1. Stored in NVS `xover_app`/`vol_db`, first-boot
     default -20 dB.
   - Seven named bands (amendment 2026-12-03, from the maintainer's band chart). Each band is
     -12 to +6 dB in 1 dB steps, default 0. Centre frequencies are the geometric centre of the
     band; peak Q is centre / bandwidth:

     | Key | Band | Filter | Typical use |
     |---|---|---|---|
     | `rumble` | 20-80 Hz | low shelf at 80 Hz | cut low-end noise and plosives |
     | `body` | 80-200 Hz | peak 126 Hz, Q 1.05 | fullness; too much sounds muddy |
     | `boxiness` | 200-500 Hz | peak 316 Hz, Q 1.05 | cut a "cardboard" sound |
     | `mids` | 500 Hz-1 kHz | peak 707 Hz, Q 1.41 | clarity; too much sounds honky |
     | `presence` | 1-4 kHz | peak 2 kHz, Q 0.67 | bring vocals forward |
     | `sibilance` | 4-7 kHz | peak 5.3 kHz, Q 1.76 | cut harsh "s", "t", "ch" |
     | `air` | 8-16 kHz | high shelf at 8 kHz | brightness and sheen |

     The "typical use" column is guidance shown on the page only; every band can cut or boost.
   - No net boost: after designing the seven bands, core 0 computes the combined magnitude on a
     log grid from 20 Hz to Nyquist and lowers the volume by the peak (when it is above 0 dB), so
     the user layer never adds net gain above 0 dB, including where neighbouring boosts overlap
     (S5: the protection weighting stays conservative for any in-spec edit).
   - Cost: seven biquads per input channel (14 in total) in the `pre` stage; the WCET budget in
     design.md section 8 is updated by V2-07 (R5).
   - The new coefficients are designed on core 0 (R4) and swapped atomically (R2), with a gain
     ramp of at least 5 ms down and 20 ms up for volume steps above 1 dB (S7).
   - Stored in NVS (`xover_app`/`user`) and restored at boot.
   - Deferred (amendment 2026-12-03): the maintainer paused V2-07. The listener EQ draft in
     docs/requirements.md asks for a smaller range (proposed at most 6 dB cut and 3 dB boost)
     and an EQ page reached from a button. This decision is amended to match before V2-07 starts.
   - Amendment 2026-12-05 (V2-07c, Q26 to Q29): ADR 0037 replaces the seven bands, their range and
     their place in `pre`. The EQ is eight named characters (Punch added) plus Sub level and three
     optional parametric bands, -6 to +3 dB in five steps, filtered by the engine on input channels
     0 and 1 before the chain; the boosts are limited to +3 dB on the combined curve and the
     pre-volume and Sub level ride on the listener volume ramps. The no-net-boost rule above is
     kept and now also covers the Sub level. NVS `xover_app`/`user` stays the store (V2-07d).
6. **Prompt audio.** Withdrawn (amendment 2026-12-03). The web page shows the selected
   source, so no spoken prompt, clip or LED source blink is needed.
7. **No automatic detection in this version.** Two possible later paths:
   - a switched jack wired to a spare GPIO (a hardware change);
   - signal-present detection on each source, with a hold time.

   Either needs its own ADR.

## Consequences
- BOOT keeps two gestures only: 2 s + 2 s (provisioning) and a 5 s hold (admin). Selecting a
  source needs a phone on the user AP or the home network.
- Anyone who joins the user AP (WPA2) or the home network can change the source, volume and user
  EQ, but nothing else. Protection, configuration and the token stay out of reach (S4, S5).
- An always-on user AP plus the station costs internal RAM (AP+STA; no PSRAM). V2-06 must log the
  internal heap with the user AP up and a client connected, and the maintainer measures it. If it
  does not fit, the fallback is a user AP only while no station network is configured or
  connected.
  Update 2026-12-03: PSRAM is now on (ADR 0029), which moves the Wi-Fi and web buffers out of
  internal RAM.

## Alternatives considered
- A BOOT click with a spoken prompt (the original decisions 1, 2 and 6): withdrawn by the
  maintainer, who prefers switching from the access point page. It can come back with a
  dedicated button in a later ADR.
