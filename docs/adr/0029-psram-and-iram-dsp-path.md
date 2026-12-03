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

## Amendment 2026-12-03 (V2-08b): internal RAM budget, measured on the board
The first board boot with PSRAM (and the firmware before it) panicked in the Wi-Fi soft-AP start
(`alloc eb len=752 fail`, then LoadProhibited in `ieee80211_hostap_attach`), and the audio input task
failed with `ESP_ERR_NO_MEM`. Debug heap logs (agent capture on the board, product firmware, not
HW-VERIFIED; raw logs in docs/bringup-logs/product-boot-20261203-heap-*.txt) showed:
- before: internal free 57623 bytes before `tdmout_init`, 10451 after it (I2S DMA about 47 KB);
- PSRAM had switched the IDF Wi-Fi defaults to 16 static RX and 16 static TX buffers (internal).

Decision: 10 static RX buffers, dynamic TX buffers (PSRAM first), and Wi-Fi and lwIP code in flash
(`ESP_WIFI_IRAM_OPT`, `ESP_WIFI_RX_IRAM_OPT`, `LWIP_IRAM_OPTIMIZATION` off). The I2S DMA sizes are
unchanged (verified by the loopback runs). After: internal free 86147 bytes before `tdmout_init`;
audio task running (engine muted); user AP up with 22463 bytes internal free, largest block 14336;
no panic in 25 s. Static DIRAM use 275095 of 341760 bytes (80.49 %). Peak Wi-Fi throughput is lower,
which the control page does not need. Margin above about 20 KB internal is still small: new core 0
features must log internal heap with the user AP up.

## Amendment 2026-12-04 (V2-08c): console, Bluetooth RAM and station buffers

Measured on the board (docs/bringup-log.md, V2-08c entry). Starting the USB console (it was never
started before) costs about 9 KB of internal RAM. With 10 static RX buffers the station could no
longer associate (management frame allocation failed). The normal boot now releases the Bluetooth
controller and host RAM (`esp_bt_mem_release`, only the provisioning boot uses Bluetooth and it is
entered by a reboot) and uses 6 static RX buffers with a block-ack window of 6. Result: the station
connects and 20755 B of internal heap stay free (largest block 12288 B). The web server's 32 KB
internal stack still does not fit; that is V2-08d.

## Amendment 2026-12-04 (V2-08d): web server stack and start order

Measured on the board (docs/bringup-log.md, V2-08d entry). The validate path used 21.3 KB of stack
because `dspprot_static_check` and `xocfg_response_json` held whole 983-point double arrays. They now
walk the grid in 64-point chunks (public addition `dspprot_static_grid_hz`, `DSPPROT_STATIC_CHUNK`,
api.md 2.2d). LOOPBACK-DSP measured 6668 B of stack used for validate plus build, so the port 80 and
admin server stacks drop from 32768 B to 10240 B. Three more internal RAM changes were needed before the
task could be created: ordinary allocations above 512 B go to PSRAM first
(`SPIRAM_MALLOC_ALWAYSINTERNAL=512`), 8 static Wi-Fi TX buffers instead of 16 (about 13 KB), and
`xoweb_start` runs in boot step 6 before the user AP and the admin task take their RAM (app_task still
retries if it fails). Result: "main server listening on port 80" on every boot, 24183 B internal heap
free after the user AP (largest block 15872 B). The stack stays internal because handlers write flash.
