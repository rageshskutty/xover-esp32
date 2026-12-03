# xover-esp32

Config-driven active crossover for a 2.1 speaker system.
ESP32-S3 + 3x PCM5122 over I2S TDM. DSP runs on core 1 at 48 kHz.

Precompiled DSP blocks live in firmware. A JSON config wires blocks together and sets parameters, so changing speakers does not require rebuilding firmware.

See docs/requirements.md, docs/architecture.md, docs/audio-source.md, and docs/hw-pinmap.md. firmware/partitions.csv is a 16 MB layout for the ESP32-S3-WROOM-1-N16R8; the flash size reported by the product firmware boot log is UNVERIFIED (T39).

## Status
The architecture is chain-per-output (ADR 0012 and ADR 0014; both are Proposed).
The DSP block library, the chain executor, the protection checks, the configuration loader and the V1 web and admin API are on main. Their hardware behaviour is UNVERIFIED except the agent loopback results in `docs/bringup-log.md` (digital path only).
`idf.py build` is configured for the bring-up modes; the target-build CI status is shown by the GitHub checks.
Do not connect speakers: outputs remain fail-closed and bring-up signals are limited to -30 dBFS until human verification (AGENTS S2 and S3).
The user guide for V1 is `docs/user-guide.md`. The live task state is tracked in `docs/engineering/task_state.json`.

## Build order
1. TDM bring-up: three PCM5122 DACs and six-channel sine test.
2. DSP block engine and host tests against scipy.
3. Streaming source integration.
4. JSON loader, protection checks, and web UI.
5. VituixCAD export tooling.

## Quick start
```sh
cd firmware
idf.py set-target esp32s3
idf.py build
```
