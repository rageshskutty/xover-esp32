# Chain timing bench (V1-28)

Times `dspfeed_process_block` for the worst-case V1 chain on the target: 2 inputs with 3 pre
filters each, 6 outputs with 15 PEQ sections each (96 sections, the `DSPCHAIN_MAX_SECTIONS` cap),
protection on all six slots with 4 weighting filters and 2 thermal stages each. 10000 timed blocks
per phase: phase 1 without Wi-Fi, phase 2 with the station connected (Wi-Fi tasks on core 0).

Build (ESP-IDF v5.5.6): `idf.py set-target esp32s3 && idf.py build`. Optional Wi-Fi phase: set
`CHAINBENCH_WIFI_SSID` and `CHAINBENCH_WIFI_PASS` in `idf.py menuconfig` (local sdkconfig only,
never committed). With an empty SSID the second phase is skipped.

Flash and `idf.py monitor`, then paste the printed `CHAIN-BENCH` table into
`docs/bench/chain-timing.md` and `docs/design.md` section 8. The bench never starts I2S and never
drives the DAC pins or the mute pin, but keep amplifiers and speakers disconnected anyway.
