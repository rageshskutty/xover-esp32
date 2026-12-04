# V2 task cards: later features (Q12, Q21, Q30, Q31)

Recorded on 2026-12-04 from the maintainer's answers. V2-17 and V2-19 are `blocked`; V2-18 follows V2-07. V2-16 was blocked on Q36
(answered: Spotify Connect and AirPlay) and is now open as a plan; V2-17 is planned for later (the current
start order is accepted for now).

## V2-16 DEC-PLAN: streaming decoder plan (Spotify Connect, AirPlay)
- **Opus. Open as a plan (no firmware code). Branch `task/V2-16-dec-plan`.**
- **Q36 answer (2026-12-04):** the sources will be Spotify Connect and AirPlay 1, perhaps AirPlay 2
  with only the necessary features. The protocol fixes the audio format, so decoders are needed.
- **Deliverable:** a plan document and an ADR draft, each fact cited (X1; nothing from memory):
  - formats per protocol: Spotify Connect (Ogg Vorbis, as generally documented), AirPlay 1 (ALAC,
    44.1 kHz), AirPlay 2 (ALAC or AAC); confirm each from a primary source;
  - decoders: Vorbis and ALAC first, AAC only with AirPlay 2; candidates with licence and pinned
    version (X4, no GPL/AGPL vendored); WAVDEC stays parked, the WAV path is not needed here;
  - a 44.1 to 48 kHz resampler on core 0 before the SPSC ring (R2, R4), with a host golden test
    (C2), because the DSP runs at 48 kHz only;
  - receivers per Q37 (answered 2026-12-04): Spotify's official embedded SDK if the project can get
    access (find the programme's terms, certification steps and licence from Spotify's own pages;
    a proprietary binary needs an ADR and a docs/licenses.md entry, X4); AirPlay 1 first, then
    AirPlay 2 with only the features needed for quality audio; memory budget against the 8 MB
    PSRAM the maintainer stated; core and task
    placement, Wi-Fi jitter buffering, and the source-table entry (ADR 0028);
  - outbound traffic and mDNS adverts to list in docs/api.md before any code (X5);
  - "safe" outbound traffic (maintainer's condition, Q37): TLS with certificate checks; only the
    listed endpoints; no new inbound port beyond Connect and AirPlay discovery on the local
    network; credentials never logged or committed (X2), stored in NVS; streaming off by default
    until the user turns it on; decoded audio always goes through the protection stage (S5);
  - if Spotify does not give access to its SDK, stop and report the alternatives (do not pick one).
- **Then:** split into implementation cards (resampler, Vorbis, ALAC, Spotify receiver, AirPlay
  receiver), each with host tests and its own PR.
- **Rules:** X1, X4, X5, R2, R4, C2, C5, V1, V2.

## V2-17 I2S-SYNC: start I2S0 and I2S1 together
- **Opus. Later (Q21). Branch `task/V2-17-i2s-sync`.**
- **Today:** clocks first, then DAC init with running BCK/MCLK and silent data; the two lanes
  start one after the other (ADR 0018 skew budget 100 us).
- **Step 1, find out (no code):** is the start skew from the ESP-IDF driver path
  (`i2s_channel_enable` per channel: DMA set-up, FIFO reset, then the TX start bit) or from the
  hardware? From the ESP32-S3 TRM (I2S chapter, register summary), find whether I2S0 and I2S1 TX
  start bits share a register. Cite the section; do not assume (S1).
- **Step 2, if it helps and is possible:**
  - option A, a wrapper: do everything `i2s_channel_enable` does for both controllers except
    setting the start bit, then set both start bits back to back (or in one write if the TRM shows
    a shared register), with interrupts off for those few instructions;
  - option B, a small driver of our own for this case, written carefully against the TRM.
  Prefer A; B only if A cannot reach the internals without patching IDF.
- **RTOS review (maintainer, 2026-12-04), required before any code that disables interrupts or
  task switching.** Check and record each combination:
  - the ESP32-S3 has two cores: a critical section (`portENTER_CRITICAL`) masks interrupts and
    takes a spinlock on the calling core only, and `vTaskSuspendAll` stops the scheduler on the
    calling core only; the other core keeps running (confirm in the ESP-IDF FreeRTOS docs);
  - which core runs the start (core 0 app task or core 1 DSP task), and what the other core is
    doing then (DSP task, Wi-Fi, USB, HTTP);
  - what may not run inside a critical section: anything that blocks or takes a mutex, which
    likely includes `i2s_channel_enable` itself, so only the final start-bit writes can go inside;
  - interrupt levels that stay enabled (high-priority and debug interrupts), and the I2S/DMA
    interrupts of both lanes;
  - flash writes or cache-disabled periods (NVS, config commit, OTA) that stall both cores, and
    whether the start can coincide with one;
  - holding the other core briefly with `esp_ipc` if the measured skew shows it matters;
  - the boot path, a config swap (S7 ramps), a restart after a fault, and a USB or source switch.
  Each combination gets a short verdict (safe, needs a guard, not allowed) in the plan, and the
  critical section is kept to a few instructions with a WCET entry in docs/design.md (R5).
- **Evidence:** lane skew measured on the bench (logic analyser on WS0/WS1) before and after;
  that is a human or "agent, loopback" measurement (V1, ADR 0024).
- **Rules:** S1, S2, S7, R1, R2, C5 (if a header changes), V1, V2.

## V2-18 LOUDNESS: volume-tracking loudness compensation
- **Opus. After V2-07 (Q31). Branch `task/V2-18-loudness`.**
- **Why:** at low volume the ear hears bass (and some treble) less than mid frequencies, so the
  same mix sounds thin when quiet. The maintainer wants the device to follow the volume.
- **Design (to confirm in an ADR):**
  - a low shelf (and a smaller high shelf) whose gain is a function of how far `vol_db` is below a
    reference level, shaped after the equal-loudness contours (ISO 226; cite the edition used and
    take the numbers from it, not from memory, X1);
  - the boost is never larger than the volume cut, so the total gain never exceeds flat at full
    volume: the static peak-gain cap and the limiters stay valid (ADR 0017, S5);
  - redesigned on core 0 when the volume changes (R4), swapped atomically, ramped (S7), at most a
    few redesigns per second; on and off switch and reference level on the user page;
  - it runs in the user layer, before protection.
- **Low-volume sound (starting points for tuning by ear, UNVERIFIED; the ADR fixes the final curve):**
  - this boost is not a limiter: "never larger than the volume cut" only bounds it;
  - cut below reference d = max(0, ref_db - vol_db);
  - bass: low shelf near 100 Hz, about 0.25 dB per dB of d, at most 8 dB;
  - treble: high shelf near 9 kHz, about 0.1 dB per dB of d, at most 2 dB;
  - mids stay unchanged, so voices keep their level;
  - the total boost is also held at or below the volume cut together with the listener EQ;
  - gain changes smoothed over about 100 ms;
  - the reference level is set by the listener at the volume where the system sounds balanced;
  - it follows the volume only: a quietly recorded song is not detected (V2-22 covers level);
  - listening check: at 10, 20 and 30 dB below reference, compare on and off at equal volume
    setting and record the preferred slopes.
- **Tests (host, golden, C2):** gain curve against the contour table at several volumes; boost <=
  volume cut at every grid point; full volume gives exactly flat; ramps; S6 (a violating chain is
  still rejected).
- **Rules:** S5, S6, S7, R1, R2, R4, C2, C5, V1.

## V2-19 NIGHT-TIMER: Night style on a schedule
- **Sonnet. Blocked on Q38 (time source). Branch `task/V2-19-night-timer`.**
- **What:** switch the Night style on and off at set hours (Q30). Needs the time of day: SNTP
  (outbound, list in docs/api.md first, X5), the phone's time from the page, or an RTC (hardware,
  human-only).
- **Rules:** S7 (style changes ramp), X5, C5, V1.

## Common rules for V2-20 to V2-23 (ADR 0037, proposed)
- Runtime gain only attenuates. Any static boost or makeup is part of the designed response and
  counts in the peak-gain cap (ADR 0017).
- The blocks run before protection. Protection is unchanged and cannot be bypassed (S5).
- Every block has a bypass, bounded parameters, ramped changes (S7) and host tests first (C2).
- On-target CPU time is measured before a block is enabled by default (R5).
- All numbers below are starting points, UNVERIFIED.

## V2-20 SUB-EXT: dynamic sub extension (rumble at low level, kick at high level)
- **Opus. Blocked on ADR 0037. Branch `task/V2-20-sub-extension`.**
- A predicted-excursion detector (designer-exported weighting and threshold, no driver data in
  firmware) drives a cut-only low shelf on the sub output, corner about 45 Hz.
- At low level the cut is 0 dB and the full designed extension plays. As the detector approaches
  its threshold the deep bass is reduced first, so the kick region keeps its level.
- Start: engage 3 dB below the protection peak threshold, at most 9 dB cut, attack 5 ms,
  release 300 ms.
- **Tests:** no change below the engage level; cut monotonic with level; never above 0 dB;
  burst vectors; protection output still within threshold.

## V2-21 DYN-EQ: cut-only dynamic EQ (input side and output side)
- **Opus. Blocked on ADR 0037. Branch `task/V2-21-dynamic-eq`.**
- One block, two placements. Input side (corrects the recording, before volume): boom 60-150 Hz
  (4 dB, 30/250 ms) and harshness 2.5-5 kHz (3 dB, 5/100 ms) first; band level is compared with
  broadband level, with a silence gate.
- Output side (level-dependent speaker resonance, after volume): at most two bands per output,
  absolute threshold, extra cut at most 3 dB, 10/150 ms; disabled until a level sweep shows a
  need (V2-24).
- **Tests:** idle below threshold; cut bounded; detector golden vectors; silence gate.
- Further input bands (mud, sibilance): `15_sound_design_notes.md` section 2.

## V2-22 NIGHT-LEVEL: night and level compressor
- **Opus. Blocked on ADR 0037 and V2-18. Branch `task/V2-22-night-level`.**
- Optional, off by default. Wideband first, 2:1, at most 6 dB reduction, 20/300 ms. Evens out
  level differences, which loudness compensation does not do. Today's Night style is a static EQ.
- Any makeup gain stays within the volume cut, as for V2-18.
- **Tests:** static curve, timing, bypass identity, makeup bound.

## V2-23 XO-ADJ: listener-adjustable sub crossover, 70-120 Hz
- **Opus. Blocked on ADR 0037. Branch `task/V2-23-crossover-adjust`.**
- Step 1: check what `@var` frequency support the chain parser already has (Q1).
- Mains high-pass and sub low-pass move together (LR4 as two stacked sections), within limits set
  by the designer in the config. Protection is never edited from the listener page.
- Redesign on core 0, atomic swap with ramps (R4, S7). Delay and polarity are verified per preset.
- **Tests:** summed response per step; out-of-limit values rejected (S6).

## V2-24 TUNE-GUIDE: speaker and room tuning guide (documentation only)
- **Sonnet. Open. Branch `task/V2-24-tuning-guide`.**
- Box checks (leaks, bracing, damping, tap test, internal standing waves f = 343 / 2L).
- Near-field and gated measurements; level sweeps at about 70, 80, 85, 90 dB at 1 m, overlaid
  after level subtraction, to separate linear from level-dependent resonance.
- The speaker config carries a subsonic high-pass for the sub (no separate firmware stage,
  ADR 0014). Sub delay and polarity at the crossover; room cuts below 200 Hz.
- Static tone starting point, kept apart from speaker correction.
- Acceptance listening: level-matched within 0.2 dB, one change at a time.
- Follows S3: no speaker connected until HW-VERIFIED protection limits are recorded.

## V2-25 PROT-DESIGN: protection record from simulation data (PC tool)
- **Opus. Branch `task/V2-25-protection-designer`.** No firmware change.
- `tools/protection_designer.py`: curve file plus measured limits give one `protection.outputs[]`
  record (docs/protection-parameters.md). The weighting never reads below the supplied points.
- **Tests (host, synthetic):** the guide's worked example; upper-bound property; record accepted by
  schema and checker, and a violating variant rejected (S6); bad inputs and over-long group delay
  rejected.
- **Left for the maintainer:** a real simulator export, driver data and measured amplifier voltages.

## Order
V2-07, V2-18, V2-24 on real speakers, V2-20, V2-23, V2-21, V2-22. Punch transient shaping and
bass harmonics stay in the backlog without a card.

## V2-26 DESIGN-RECORD: sound design notes (documentation only)
- `15_sound_design_notes.md`: tone starting values, extra dynamic EQ bands, sub power limit method,
  tuning targets and open hardware inputs. All proposals, UNVERIFIED.

## V2-27 USERAP-DEFAULT-OFF: only xover-connect by default
- Maintainer 2026-12-05: the always-on WPA2 `xover-XXXX` network confuses users; the device should
  show only `xover-connect`, when no Wi-Fi is set or on the BOOT button.
- `USERAP_ENABLED_DEFAULT false`; NVS `uap_on` absent means off; `userap on` keeps the old behaviour.
- Test: `test_userap_plan` boots with the default and sees no network until the setup network opens,
  and none after it closes. Board: boot log shows no user AP; the BOOT gesture opens `xover-connect`.

## V2-28 SETUP-RAM: xover-connect joins fail for lack of internal RAM
- Board 2026-12-05: with `xover-connect` up, internal heap was 1163 bytes (largest block 576) and
  every join failed with "m f auth" / "m f assoc rsp" (Wi-Fi management frame allocation).
- Wi-Fi static TX buffers 8 -> 6, static RX 6 -> 4, block-ack window 6 -> 4 (sdkconfig.defaults).
  Measured: 8003 bytes free, largest block 7680, with the setup network up.
- V2-28b: the main web server started only with the station connected or the user AP up, so
  with the user AP off by default (V2-27) the `xover-connect` page had no server, and once the setup
  network is up the largest internal block (7680 bytes) is too small for its 10 KB stack. It now
  starts at boot whatever the network state.
