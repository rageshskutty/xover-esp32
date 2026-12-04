# ADR 0024: I2S internal loopback self-test and the agent loopback label

Status: accepted by the maintainer (2026-12-03, chat approval "Yes, add that label").

## Context

The DAC boards are not soldered yet. Every hardware result so far needs a human
at the bench, and AGENTS V1 lets only a human write HW-VERIFIED. The ESP32-S3
alone can still prove the digital audio path: ESP-IDF 5.5.6 routes an I2S data
out pin back into the same controller's data in when a channel's `din` equals
its `dout` (`i2s_gpio_loopback_set`, used by `i2s_tdm_set_gpio` and
`i2s_std_set_gpio`). An agent with the board on USB can build, flash and read
the serial log itself.

## Decision

1. Add a bring-up mode LOOPBACK (Kconfig `XOVER_BRINGUP_MODE_LOOPBACK`). In that
   build only, `tdmout` allocates lane 0 as a TX + RX pair and sets `din` equal
   to `dout` on both lanes (GPIO7 for lane 0, GPIO15 for lane 1). Lane 1 RX then
   reads its own TX instead of the PCM1808. The DAC mute pin stays low for the
   whole run (S2), so nothing reaches an amplifier.
2. `tdmout.h` gains `tdmout_lane0_rx_read()`, with the same contract as
   `tdmout_lane1_rx_read()`. Outside a loopback build it returns
   `ESP_ERR_NOT_SUPPORTED`.
3. The test pattern is `((slot + 1) << 22) | (frame & 0x3FFFFF)`. Its largest
   value, 33554431, is -36.1 dBFS, below the S3 cap of -30 dBFS. Zero (the
   preload silence) is never a valid pattern word.
4. New result label **HW-VERIFIED (agent, loopback)**. An agent may write it only
   for a result printed by the LOOPBACK firmware on the real board and captured
   by `tools/hil_loopback.py`, with the captured log committed under
   `docs/bringup-logs/` and linked from a `docs/bringup-log.md` entry. It covers
   only what the loopback can observe: slot mapping, bit-exact data, frame rate,
   dropped frames, and (V1-31) the DSP chain's digital output. It never covers
   analog output, DAC or ADC behaviour, straps, protection limits (S3), speaker
   safety or listening tests. Those stay HW-VERIFIED by a human only.

## Consequences

- Digital-path regressions are caught on the board without solder or test gear.
- tdmout is a CODEOWNERS path. The loopback change is compiled only into
  LOOPBACK builds, and CI builds that mode in the target matrix.
- AGENTS.md V1 is amended to name the new label and its limits.

## Amendment: LOOPBACK-DSP (V1-31)

A second self-test mode, `CONFIG_XOVER_BRINGUP_MODE_LOOPBACK_DSP`, runs a validated
configuration through the real path and reads the result back through the same
internal loopback: tone producer, `dsptask` on core 1, `dspfeed_process_block`,
engine and protection, `tdm_pack`, `tdmout`, readers on core 0. Decisions:

- D1 `dsptask` is used unchanged. Its source is `audiosrc`, so in this mode
  `audiosrc_start()` creates a tone producer (core 0, priority 5, one tick per
  fill, keeps 768 frames queued) instead of the PCM1808 RX producer. Lane 1 RX
  reads lane 1 TX here, so the RX producer would feed the output back into the
  input.
- D2 Public contract added in `audiosrc_tone.h`: `audiosrc_tone_fill`
  (pure, host-tested) and `audiosrc_tone_set` (this mode only). The tone is
  capped at -30 dBFS (AGENTS S3); the DAC mute pin is never touched (S2).
- D3 The loopback paths in `tdmout.c` are enabled for LOOPBACK and
  LOOPBACK-DSP through one local macro; LOOPBACK behaviour is unchanged.
- Fixture `configs/examples/loopback_dsp.json` is synthetic and may be
  committed. Expected levels are `-30 + dspprot_static_bound_db`, proved on the
  host by `test_loopback_dsp_model`. PASS rules and result lines are those of
  card V1-31. The label HW-VERIFIED (agent, loopback) covers the digital chain
  output only, as in item 4 above.

## Amendment 2: LOOPBACK-USB (V2-10c)

A third mode, `CONFIG_XOVER_BRINGUP_MODE_LOOPBACK_USB` (USB audio on, console on
UART0), checks the USB speaker input of ADR 0031 end to end without a DAC.
Decisions:

- E1 The audiosrc producer is the ring-paced one of LOOPBACK-DSP (D1); in this
  mode each fill comes from the pull function instead of the tone. The pull
  function is `xousb_pull` followed by an arithmetic shift right by 5
  (-30.10 dB), so even a full-scale stream from the computer stays below the
  S3 cap of -30 dBFS. The DAC mute pin is never touched (S2).
- E2 Fixture `configs/examples/loopback_usb.json`: passthrough, slot 0 = L,
  slot 1 = R, unity gain, with a protection block whose thresholds the scaled
  stream never reaches, so the chain is bit-exact (24-bit in, float, q31 out).
- E3 Three meters (`lbusb_meter`, pure, host-tested): CRC-32 (zlib) over the
  3-byte little-endian L,R samples from the first to the last non-zero frame,
  so latency and host padding do not matter. Taps: USB samples, scaled
  samples, slots 0/1 read back (`word >> 8`). A playback ends after one second
  of silence on both the USB and read-back taps; the board prints
  `LOOPBACK-USB RESULT PASS` when scaled and read-back CRCs and frame counts
  match and nothing clipped, then restarts the meters for the next playback.
- E4 `tools/hil_loopback.py --mode usb` plays a WAV or a synthetic signal with
  `tools/usb_play.py` (winmm, nothing to install) and requires, besides the
  board's PASS, that the board's USB and scaled CRCs equal the ones computed
  for the samples sent. That needs host volume 100 % and no Windows audio
  processing; the board logs the host volume and mute. A file with silent gaps
  of one second or more gives one board result per segment; the player splits
  the file the same way and every segment must match. With `--no-flash` the
  tool resets the board through RTS so the ready line is printed again.
- The label HW-VERIFIED (agent, loopback) covers the digital path from the USB
  samples to the TDM words only (item 4). Listening, analog output and the
  host's own audio path are not covered.
