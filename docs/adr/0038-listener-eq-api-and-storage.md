# ADR 0038: listener EQ in /api/user, its storage and the sub outputs

Status: Accepted 2026-12-05 (V2-07d; agent under the maintainer's autonomy grant, open points in
docs/questions.md Q41). It builds on ADR 0037 (EQ design and engine stage) and ADR 0028
decision 4 (`/api/user`).

## Context
- ADR 0037 designs the listener EQ on core 0 (`usereq`) and runs it in the engine. V2-07d adds the
  part the listener uses: the settings in `/api/user`, storage across a power cycle, the styles of
  docs/requirements.md "Styles", and the choice of which outputs get the Sub level.
- Internal RAM is short (V2-07c, V2-28): the design scratch (`usereq_work_t`, about 16 KB) cannot
  live in internal RAM.

## Decision
1. **`eq` object in `/api/user`.** `GET` adds
   `"eq":{"on":true,"style":"flat","rumble":0,...,"air":0,"sub":0,"peq":[{"on":false,"f":1000,"q":1.00,"g":0},...]}`.
   `PUT` takes any subset of these keys. Characters are whole steps -2..2 (-6, -3, 0, +1.5, +3 dB),
   `sub` -3..2 (Off, -6, -3, 0, +1.5, +3 dB). `peq` is always all three bands, each exactly
   `{on, f, q, g}`: `f` whole Hz 20..20000, `q` 0.5..4 in 0.01 steps, `g` -6..+3 dB in 0.5 dB steps.
   Wrong types, duplicates and a malformed `peq` are `E_SCHEMA`; unknown keys and values out of
   range are `E_RANGE`; nothing changes on an error. The `PUT` body limit rises from 256 to 640
   bytes (a full `eq` with the other keys fits; X3 still holds).
2. **Styles are applied on the device.** `"style":"warm"` (flat, warm, voice, bright, bass, night)
   sets that preset's steps and Sub level; explicit steps in the same body then apply on top. When
   the steps or Sub level differ from the style's preset, the style becomes `custom`; it stays
   `custom` until a style is picked again. EQ on/off and the bands do not change the style. The
   preset steps are starting points for listening tests (xoeq.c), not a contract:
   | Style | Steps |
   |---|---|
   | Flat | all 0 |
   | Warm | Punch +1, Body +1, Air -1 |
   | Clear voice | Body -1, Boxiness -1, Presence +2, Sibilance -1 |
   | Bright | Presence +1, Air +2 |
   | Bass+ | Rumble +2, Punch +1 |
   | Night | Clear voice plus Rumble -1, Sub level -6 dB |
3. **Storage.** A 31-byte record (version, settings, checksum) in NVS `xover_app`/`eq`, written once
   the settings have been still for 3 s, so a slider drag costs one flash write (the requirement
   says "saved when the listener leaves the EQ page"; the device cannot see the page, and a quiet
   period gives the same result). A record with a wrong version, checksum or any value out of range
   is ignored and the EQ starts flat.
4. **Sub outputs.** An output that has a low-pass (LP1 or LP2) at or below 200 Hz is a sub and gets
   the Sub level. No config field is added; the crossover already says which outputs carry only the
   low end. In a 2.1 system that is the subwoofer, and in a setup with low-passed woofers those
   woofers too, which matches the requirement's "Sub (below 80 Hz)" section.
5. **Where it runs.** `xoapp` designs on core 0 with the scratch and the result in PSRAM
   (`EXT_RAM_BSS_ATTR`; core 0 only). `dspengine_set_eq` copies the result into the engine's
   internal mailbox (R3). If the engine is still busy with a change (`E_BUSY`), the app loop retries
   every 100 ms (its period) with the latest settings. The EQ is applied before the volume in a `PUT`, because it
   sets the pre-volume. After a config change the sub outputs are recomputed and the EQ redesigned
   if they changed.
   To pay for the larger app, the 32 KB active configuration text in `xoapp` moves to PSRAM too
   (core 0 only, like the xoweb upload buffer). Without it the soft-AP start ran out of internal
   RAM and crashed in `ieee80211_hostap_attach`; with it 40 KB stays free once the setup network
   is up (about 8 KB before).
6. **Public headers (C5).** New `xoeq.h`; `xouser_req_t` gains `has_eq`/`eq`;
   `xouser_get_json` gains `const xoeq_t *eq` (NULL omits it); `XOUSER_BODY_MAX` and
   `XOWEB_USER_BODY_MAX` become 640.

## Safety (S5, S6, S7)
- The EQ can only lower the level (ADR 0037): every setting reachable through this API goes through
  `usereq_design` and `dspengine_set_eq`, whose checks are unchanged. Protection still runs last.
- `test_route_userap` proves a 641-byte body is still rejected; `test_xouser` and `test_xoeq` prove
  out-of-range and malformed `eq` values are rejected with nothing changed.
- Changes are crossfaded by the engine (ADR 0037 decision 6), so slider moves do not click.

## Consequences
- The EQ page (styles, the nine controls, the Advanced panel) is the next card, V2-07e. Until then
  the EQ is reachable through the API only.
- The low-volume "fuller sound" switch and adaptive shapes come later (Q28).

## Alternatives considered
- **A `sub` field on each output in the config.** Explicit, but it changes the config schema and
  the designer export, and a wrong flag would raise a non-sub output. Rejected for now; Q41 asks.
- **Styles applied by the page.** Keeps the firmware smaller, but two pages could disagree on what
  "Warm" means. Rejected.
