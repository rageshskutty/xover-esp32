# Third-Party Licenses

## cJSON
- URL: https://github.com/DaveGamble/cJSON
- Version: 1.7.18 (pinned commit acc76239bee01d8e9c858ae2cab296704e52d916)
- License: MIT License
- Copyright (c) 2009-2017 Dave Gamble and cJSON contributors
- Purpose: Configuration JSON parsing on host and target (T06a2)
- Notes: Parsed on core 0; no cJSON calls are used by real-time code.

## ESP-IDF wifi_provisioning, protocomm, NimBLE (V2-02)
- Part of the pinned ESP-IDF 5.5.6 (no new third-party source in this repository, ADR 0027).
- License: Apache-2.0 (ESP-IDF components; NimBLE is Apache-2.0).
- Purpose: BLE Wi-Fi provisioning boot mode.
- Notes: the licence of the vendored NimBLE copy inside ESP-IDF 5.5.6 was not checked in this session.

## espressif/tinyusb (V2-10a)
- URL: https://components.espressif.com/components/espressif/tinyusb
- Version: 0.21.0~6 (pinned `==0.21.0~6` in firmware/components/xousb/idf_component.yml)
- License: MIT (LICENSE file of the 0.21.0~6 package; the registry lists it as "Custom"; upstream
  hathach/tinyusb commit ab2826e0a23c14545e82aba1f3d4c68828937d91)
- Purpose: USB device stack for the USB speaker (UAC1, ADR 0031).
- Notes: fetched by the ESP-IDF component manager at build time; no source is vendored into this
  repository. Only the audio class is enabled (`tusb_config.h`).

## espressif/mdns (V2-08e)
- URL: https://components.espressif.com/components/espressif/mdns
- Version: 1.15.1 (pinned `==1.15.1` in firmware/components/xoweb/idf_component.yml)
- License: Apache-2.0 (LICENSE file of the 1.15.1 package; upstream commit 587888b46aa6a6fd31d69144a6d36079b7adcbb0)
- Purpose: mDNS responder so the user page opens at http://xover.local/ (ADR 0030).
- Notes: fetched by the ESP-IDF component manager at build time; no source is vendored into this
  repository. Runs on core 0 only.
