# V2 task cards: Wi-Fi credentials over Bluetooth LE (ADR 0027)

Both cards wait for the maintainer to approve ADR 0027 (Q23). Do not start them before that.

## V2-01 PROV-GESTURE: button gesture state machine (pure C)
- **Sonnet, depends on ADR 0027 approval. Branch `task/V2-01-prov-gesture`. Est. 120 LOC + 150 LOC tests.**
- **Read only:** `firmware/components/adminwin/include/admin_window.h` and `admin_window.c` (button sampling, hold timing, LED patterns, time-wrap style); ADR 0027 decision 1.
- **Create:** `firmware/components/adminwin/include/prov_gesture.h`, `prov_gesture.c`, `host/tests/test_prov_gesture.c`.
- **Interface:** feed button samples and a millisecond clock. Outputs:
  - an LED pattern (off, double-blink armed, steady);
  - a one-shot "enter provisioning" event;
  - "consumed" for a press the admin hold detector must ignore.

  Constants: `PROV_GESTURE_HOLD_MS` 2000, `PROV_GESTURE_GAP_MS` 3000; the admin hold stays 5000.
- **Change:** `adminwin` ignores a press that `prov_gesture` marks consumed. The gesture runs only while the admin window is closed.
- **Tests:**
  - the full gesture fires once;
  - first hold released before 2 s does nothing;
  - first hold to 5 s opens the admin window and never fires the gesture;
  - no second press within 3 s cancels;
  - second hold released before 2 s cancels;
  - a second press held 5 s never opens the admin window;
  - a 5 s hold after a cancel opens the admin window;
  - the gesture does nothing while the window is open;
  - uint32 millisecond wrap is harmless;
  - debounce matches `admin_window.c`.
- **Rules:** S4 (local action only), C2, C4, C5 (public header: ADR 0027), V1.

## V2-02 BLE-PROV: provisioning boot mode
- **Sonnet, depends on V2-01. Branch `task/V2-02-ble-prov`. Est. 250 LOC.**
- **Read only:** ADR 0027; `firmware/components/xosec/include/xosec_nvs.h` (`xosec_nvs_wifi_set`); `firmware/components/xoapp/xoapp_idf.c` (boot steps); `firmware/components/xocons` (command table); ESP-IDF 5.5.6 `wifi_provisioning` docs.
- **Create:** a `xoprov` component (glue only, no audio), Kconfig to turn on BT with NimBLE only for this mode, and the boot flag.
- **Change:**
  - xoapp boot step 1 checks and clears the flag and runs `xoprov_run()` instead of the normal path;
  - xocons adds `prov start` and `prov pop`;
  - the proof of possession is generated at first boot and stored in NVS `xover_sec`.
- **Tests (host):**
  - flag handling is one-shot (pure part);
  - the PoP is generated once and stays stable;
  - a console `prov pop` never logs it through `ESP_LOG`.
- **Evidence:**
  - CI image size against the 0x300000 app partition;
  - on the board (human): internal heap free during provisioning;
  - pairing with the ESP BLE Provisioning app;
  - the device joining the new network after the reboot.

  The board results are HW-VERIFIED only when a human records them.
- **Docs:** api.md "BLE provisioning" section, user-guide section, X5 list.
- **Rules:** S2 (muted throughout), X2, X4 (ESP-IDF component, licence note in docs/licenses.md), X5, C5, C7, V1, V2.
