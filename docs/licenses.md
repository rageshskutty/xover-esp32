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
