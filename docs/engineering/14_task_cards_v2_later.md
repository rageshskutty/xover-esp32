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
