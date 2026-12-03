# Worst-case chain timing on ESP32-S3 (V1-28)

Status: **UNVERIFIED**. This is a template. The table is empty until a human runs the binary
(H-BENCH) and records the run in `docs/bringup-log.md`. An agent never writes HW-VERIFIED.

Tool: `tools/chain-bench/`; binary built by the `Firmware binaries` workflow (artifact
`chain-bench-esp32s3`).

## Workload
| Item | Value |
|---|---|
| Call timed | `dspfeed_process_block` (mix, pre, output chain, protection, float to int32, TDM pack), 64 frames |
| Chain | 2 inputs x 3 pre PEQ, 6 outputs x 15 PEQ: 96 sections (`DSPCHAIN_MAX_SECTIONS`) |
| Protection | 6 slots, 4 weighting biquads and 2 thermal stages each, no link groups |
| Signal | LCG white noise, -12 dBFS peak, both inputs |
| Method | 200 warm-up blocks, 10000 timed blocks with `esp_cpu_get_cycle_count()`, yield every 64 blocks outside the timed region |
| CPU | 240 MHz (`CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ_240`), task on core 1, priority 20 |
| Wi-Fi on | station connected with local Kconfig credentials, idle apart from the stack's own traffic, Wi-Fi tasks on core 0 |
| Block period | 64 / 48000 = 1333.33 us = 320000 cycles at 240 MHz |

## Results
Paste the `CHAIN-BENCH` table here. `engine state` 2 means RUN.

| phase | min | p50 | p99 | max | stack free B | heap free B | heap min B | engine state |
|---|---|---|---|---|---|---|---|---|
| wifi off | | | | | | | | |
| wifi on | | | | | | | | |

Load figure: max cycles / 320000 (one core). Copy the p99 and max rows into `docs/design.md`
section 8 (R5 budgets).
