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
