# ADR 0027: Wi-Fi credentials over Bluetooth LE, entered by a button gesture

Status: Proposed (V2-00). Adds a radio interface and a new way to change device settings; needs the
maintainer's approval (docs/questions.md Q23) before cards V2-01 and V2-02 start.

## Context
Today the station Wi-Fi network is set only from the USB console (`wifi set <ssid> [<pass>]`,
ADR 0023 D10). The maintainer wants a phone-only path: a button gesture puts the device into a
Bluetooth pairing mode, and a phone (or laptop) sends the Wi-Fi name and password.

Facts this depends on:
- The board has two keys, RST and BOOT. RST drives the chip enable (EN) line and resets the chip,
  so firmware cannot read it as a button. BOOT (`XOVER_PIN_ADMIN_BUTTON`, GPIO0) is the only
  readable button. There is one LED
  (`XOVER_PIN_ADMIN_LED`, GPIO21); both pins are in `firmware/main/board_config.h`. Their levels are Q19 (open).
  The LED colour is not recorded, so this ADR does not assume a blue LED.
- The same button already opens the admin window with one continuous 5 s hold (ADR 0014 P3,
  ADR 0022). A second 5 s hold closes an open window.
- ESP-IDF 5.5.6 ships `wifi_provisioning` (with `protocomm`) and a BLE transport. Espressif
  publishes the "ESP BLE Provisioning" app for Android and iOS, and the `esp-prov` Python tool
  for laptops. This is part of the pinned ESP-IDF, so it is not a new third-party dependency (X4).
- There is no PSRAM. The V1-23 review estimated internal DRAM is already tight while the admin
  window is open (not measured). A BLE host and controller need tens of KB of internal RAM
  (estimate; to be measured by V2-02 on the board).
- Credentials are stored with `xosec_nvs_wifi_set(ssid, pass)` (ssid 1..32, pass 0..64) and are
  never logged (X2).

## Decision
1. **Gesture (pure state machine, host-tested).** Only in normal operation, with the admin window
   closed:
   - Press and hold the button for 2 s: the LED starts a "provisioning armed" pattern (double blink,
     distinct from the admin 5 Hz and 1 Hz patterns).
   - Release before 5 s. Releasing before 2 s does nothing; holding to 5 s is the existing admin
     hold, unchanged.
   - Within 3 s of the release, press and hold again for 2 s: the LED turns on steadily and the
     device reboots into provisioning mode (decision 2).
   - Anything else (no second press within 3 s, second press released before 2 s) cancels with no
     effect and the LED goes back to off.
   - While the gesture is armed, the second press belongs to the gesture: it never counts as the
     start of an admin 5 s hold. A 5 s hold that begins after a cancel works as before.
2. **Provisioning is a separate boot mode.** The gesture writes a one-shot flag (RTC memory or an
   NVS key, decided in V2-02) and reboots. On the next boot the app sees the flag, clears it at
   once, and runs provisioning instead of the normal path:
   - outputs stay muted for the whole mode (S2); the DSP engine, I2S output and HTTP servers are
     not started;
   - BLE advertises as `xover-prov-XXXX` (last two bytes of the BT MAC, like the admin SSID);
   - the LED stays on steadily while advertising and blinks 1 Hz while a phone is connected;
   - on success the credentials go to `xosec_nvs_wifi_set`, the BLE memory is released, and the
     device reboots into normal mode;
   - after 180 s without success, or on any error, it reboots into normal mode with the old
     credentials unchanged.

   BLE and the audio path never run at the same time, so the V1 memory budget is untouched and
   there is no Wi-Fi/BLE coexistence load during audio.
3. **Security.**
   - Use `wifi_provisioning` security 2 (SRP6a with AES-GCM).
   - Proof of possession: a per-device random secret generated at first boot and stored in NVS
     namespace `xover_sec`. It is shown only on the USB console (`prov pop`) and can also be printed
     on a label by the maintainer.
   - Security 0 and security 1 without a proof of possession are not allowed.
   - Provisioning can change only the station SSID and password. It cannot read or change the
     protection block, the upload token or any configuration.
   - The flag can be set only by the physical gesture or by a USB console command `prov start`.
     Nothing over HTTP or JSON can set it, matching S4's rule for local arming.
   - Every entry, success, timeout and failure is logged, but never the SSID password or the
     proof of possession.
4. **Laptops.** Laptops are supported through `esp-prov`. A Web Bluetooth page is out of scope for
   V2-01 and V2-02 (it would also not work in Safari on iOS).
5. **Docs.** docs/api.md gains a "BLE provisioning" section (service, security level, what it can
   write), the user guide gains a section, and X5's list of radio interfaces is extended.

## Consequences
- Firmware image grows by the BLE stack. V2-02 must report the CI image size against the
  0x300000 app partition.
- GPIO0 is a strapping pin. Holding it during reset enters download mode, so the gesture is only
  read after boot (as for the admin hold).
- If Q19 changes the button or LED levels, the gesture timings are unchanged.

## Alternatives considered
- BLE running alongside the normal app: rejected, because of the RAM risk with no PSRAM and
  coexistence during audio.
- SoftAP captive-portal provisioning: possible with the same component, but the maintainer asked
  for Bluetooth.
- No proof of possession: rejected, because anyone in range could redirect the device's Wi-Fi
  while the mode is open.
