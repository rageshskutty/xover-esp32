# ADR 0029: PSRAM on, DSP task path in IRAM

Status: Accepted. The maintainer decided on 2026-12-03 ("Yes, enable PSRAM"; "load and run [the DSP
functions] from RAM to meet deadline and performance"). Flash and PSRAM size are human-owned
(AGENTS.md section 2); the module is ESP32-S3-WROOM-1-N16R8 with 8 MB octal PSRAM (docs/hw-pinmap.md,
datasheet v1.8 Table 1-1; docs/bom.md).

## Context
- Until now the firmware ran without PSRAM. Internal SRAM (shared DRAM and IRAM) was the limit:
  V2-02 overflowed static DRAM by 1264 bytes and was fixed by moving the BLE controller to flash;
  the BT + user AP build used 94.69 % of DIRAM.
- PSRAM and flash share the CPU cache. Once core 0 uses PSRAM for Wi-Fi and web buffers, DSP code
  executed from flash on core 1 can see more cache misses, which adds to its worst case (R5).

## Decision
1. Enable the 8 MB octal PSRAM at 80 MHz (`CONFIG_SPIRAM`, `CONFIG_SPIRAM_MODE_OCT`). `malloc`
   may use it for large blocks; Wi-Fi, lwIP and the NimBLE host prefer it.
2. Only core 0 data may live in PSRAM. The first static buffer moved is the 32 KB web document
   buffer in xoweb (`EXT_RAM_BSS_ATTR`). Flash writes from it go through the esp_flash bounce
   buffer.
3. DSP data stays in internal SRAM (R3, unchanged): coefficients, stage tables, filter state, the
   input ring, the DSP task stack and DMA buffers. No DSP component uses `EXT_RAM_BSS_ATTR`.
4. The DSP task path runs from IRAM through linker fragments (`rt_iram.lf`, `noflash`) in
   dspblocks, dspchain, dspprot, dspfeed and audiosrc: every `*_rt.c` object, the task loop
   (`dsptask_idf.c`) and the ring read (`audiosrc_ring`, `audiosrc_read`, `audiosrc_available`).
   Their constants go to internal DRAM. The functions themselves are unchanged.
5. Still in flash: the I2S write (`tdmout_write` and the ESP-IDF driver) and FreeRTOS calls. The
   I2S write is the allowed blocking call (R1) and waits for DMA anyway.
6. If PSRAM is not found, the boot stops before the app starts (`CONFIG_SPIRAM_IGNORE_NOTFOUND`
   off, required by decision 2). The outputs are never unmuted (S2).

## Consequences
- Internal heap gains the Wi-Fi, lwIP, NimBLE and web buffers; the measured figures are in the PR
  that adds this ADR. The user AP RAM concern of ADR 0028 is reduced.
- IRAM use grows by the DSP path (about 6 KB of code).
- WCET: the DSP path no longer depends on the flash cache. The timing assertions (V1-28, design.md
  section 8) must be re-run on the board with PSRAM on and Wi-Fi active. UNVERIFIED until then.
- PSRAM init and the boot with it are UNVERIFIED until the board is flashed.

## Alternatives considered
- `IRAM_ATTR` on each function: same result, but spreads a target attribute through host-tested
  pure C files. Linker fragments keep the sources unchanged.
- Leave PSRAM off: rejected by the maintainer; every new feature competed for the same 512 KB.
