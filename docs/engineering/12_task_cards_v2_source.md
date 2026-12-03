# V2 task cards: user controls (ADR 0028)

ADR 0028 was approved by the maintainer on 2026-12-03 (Q24). V2-04 is open; the others follow in order.

## V2-04 SRC-CLICK: source button and click detector
- **Sonnet, ADR 0028 approved, depends on V2-01 (merged). Branch `task/V2-04-src-click`. Est. 100 LOC + 150 LOC tests.**
- **Read only:** `firmware/components/adminwin/include/admin_window.h`, `prov_gesture.h` and the `admin_task` loop in `adminwin_idf.c` (sampling and masking order); ADR 0027; ADR 0028 decisions 1 and 2.
- **Create:**
  - `firmware/components/adminwin/include/src_click.h`, `src_click.c` (pure C);
  - `host/tests/test_src_click.c`.
- **Change:**
  - `board_config.h`: `XOVER_PIN_SOURCE_BUTTON` (default `XOVER_PIN_ADMIN_BUTTON`) and its pressed level. This file is a CODEOWNERS path; the maintainer approved the macro in Q24.
  - `adminwin_idf.c`: feed the click detector, after the gesture and admin logic when the pins are shared, and post a "next source" event to xoapp.
- **Tests:**
  - a 200 ms click fires once;
  - 1000 ms is the limit (999 fires, 1001 does not);
  - a press that reaches 2 s and arms the gesture is not a click;
  - the gesture's consumed second press is not a click;
  - a 5 s admin hold is not a click and still opens the window;
  - no click while the window is open;
  - clicks 300 ms apart: the second is ignored;
  - uint32 wrap;
  - a separate pin (not shared) works the same;
  - all existing test_admin_window and test_prov_gesture tests pass unchanged.
- **Rules:** S4, C2, C4, C5 (ADR 0028), V1, V3.

## V2-05 SRC-SELECT: source list, web selection and prompt
- **Sonnet, depends on V2-04. Branch `task/V2-05-src-select`. Est. 300 LOC.**
- **Read only:** ADR 0028; `firmware/components/xoapp/xoapp_idf.c` (transactions, mute rules); `firmware/components/dspfeed` (input feed); `firmware/components/xoweb` (routes, token check); `web/index.html`.
- **Create:**
  - the source table, with one entry `aux`;
  - NVS persistence (`xover_app`/`src`);
  - the prompt player: 16 kHz to 48 kHz upsampling, -20 dBFS, fed into the DSP input;
  - the LED blink fallback when muted;
  - the `src` field of `/api/user` (the route itself is V2-06);
  - one prompt clip, `aux`, whose origin and licence are recorded.
- **Tests (host):**
  - the source table skips unavailable entries and wraps;
  - the upsampler is golden against scipy (C2), with peak <= -20 dBFS;
  - the prompt goes only through the DSP input path; a test proves it never writes the DAC buffers directly;
  - an unknown source gives `E_RANGE`;
  - muted means no prompt and the blink count matches the index.
- **Evidence:** CI image size; on the board (human): click, prompt heard through the protected chain, web switch.
- **Docs:** api.md, user guide section.
- **Rules:** S2, S5, S7, X2, X3, X4 (clip licence), C2, C5, C7, V1, V2.

## V2-06 USER-AP: user access point and user routes
- **Sonnet, depends on V2-05. Branch `task/V2-06-user-ap`. Est. 250 LOC.**
- **Read only:** ADR 0028 decision 4; `xonet` (`xonet_ap_start`/`stop`); `adminwin_idf.c` (AP hand-over); `xoweb` (route table, `xoweb_req.c` pure checks); `xosec_nvs.h`.
- **Create / change:**
  - user AP start and stop, WPA2-PSK, SSID `xover-XXXX`;
  - passphrase in NVS `xover_sec`, generated at first boot;
  - console commands `userap set|show|off|on`;
  - hand-over: the admin window stops the user AP before it starts the admin AP, and the user AP restarts after the window closes;
  - `GET`/`PUT /api/user` on both servers;
  - the user panel in index.html;
  - a log of the internal heap with the user AP up.
- **Tests (host, pure):**
  - `/api/user` body parse and bounds: unknown keys, out-of-range values, partial updates;
  - a hand-over state machine where the user AP and admin AP are never both requested, and the user AP comes back after the window closes for every close reason;
  - rate limit of 4 per second;
  - admin routes are never registered on the user AP server.
- **Evidence (human, board):** internal heap with AP+STA and a client connected.
- **Rules:** S4, X2, X3, X5, C5, C7, V1, V2.

## V2-07 USER-EQ: user volume, bass and treble
- **Sonnet, depends on V2-06. Branch `task/V2-07-user-eq`. Est. 200 LOC.**
- **Read only:** ADR 0028 decision 5; `dspchain` (pre stage, `dspchain_design_filter`); `dspengine` (swap and ramps); ADR 0026 (prime).
- **Create / change:**
  - the user layer: volume, bass shelf at 100 Hz, treble shelf at 8 kHz;
  - boost compensation so the net gain is never above 0 dB;
  - design on core 0, atomic swap, ramps;
  - NVS `xover_app`/`user`.
- **Tests (host, golden against scipy, C2):**
  - shelf responses at the bounds;
  - the combined user layer peak gain is <= 0 dB at every grid point for every allowed setting;
  - a volume step ramps for >= 5 ms down and >= 20 ms up;
  - protection still runs after the user layer, and a violating chain is still rejected (S6).
- **Rules:** S5, S6, S7, R1, R2, R4, C2, V3.
