# V2 task cards: later features (Q12, Q21)

Recorded on 2026-12-04 from the maintainer's answers. Both cards are `blocked`: V2-16 waits for a
source decision (Q36), V2-17 is planned for later (the current start order is accepted for now).

## V2-16 DEC-PLAN: decoder feature plan
- **Opus. Blocked on Q36. Branch `task/V2-16-dec-plan` when unblocked.**
- **Why blocked:** a decoder only adds value with a source that delivers files or compressed
  streams. Today the sources are aux (PCM1808) and USB audio, both PCM. WAVDEC
  (`firmware/components/wavdec`, `test_wavdec`) is already on main and waits here.
- **Plan once Q36 names a source:**
  - source adapter (SD card, web radio or DLNA) feeding the existing source table (ADR 0028);
  - codecs: WAV/AIFF (WAVDEC), then MP3/AAC/FLAC, preferably through the pinned ESP32-audioI2S
    submodule (AGENTS X4: licence and pin check first);
  - decoding on core 0 into the SPSC ring (R2, R4), resampling only if a stream is not 48 kHz;
  - outbound traffic, if any, listed in docs/api.md first (X5).
- **Tests (host):** each codec against golden PCM; malformed headers rejected; bounded buffers.
- **Rules:** R2, R4, X3, X4, X5, C2, C5, V1, V2.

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
- **Evidence:** lane skew measured on the bench (logic analyser on WS0/WS1) before and after;
  that is a human or "agent, loopback" measurement (V1, ADR 0024).
- **Rules:** S1, S2, S7, R1, R2, C5 (if a header changes), V1, V2.
