# V2 task cards: audio source selection (ADR 0028)

Both cards wait for the maintainer to approve ADR 0028 (Q24).

## V2-04 SRC-CLICK: source button and click detector
- **Sonnet, depends on ADR 0028 approval and V2-01. Branch `task/V2-04-src-click`. Est. 100 LOC + 150 LOC tests.**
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
  - `GET /api/source` and `PUT /api/source`;
  - a selector in index.html;
  - one prompt clip, `aux`, whose origin and licence are recorded.
- **Tests (host):**
  - the source table skips unavailable entries and wraps;
  - the upsampler is golden against scipy (C2), with peak <= -20 dBFS;
  - the prompt goes only through the DSP input path; a test proves it never writes the DAC buffers directly;
  - PUT with a bad or missing token is rejected; an unknown source gives `E_RANGE`;
  - muted means no prompt and the blink count matches the index.
- **Evidence:** CI image size; on the board (human): click, prompt heard through the protected chain, web switch.
- **Docs:** api.md routes, user guide section, ADR 0023 route table amendment.
- **Rules:** S2, S5, S7, X2, X3, X4 (clip licence), C2, C5, C7, V1, V2.
