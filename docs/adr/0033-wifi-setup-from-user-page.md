# ADR 0033: Home Wi-Fi setup from the user access point page

Status: Accepted. The maintainer asked on 2026-12-04 for a way to give the device the home Wi-Fi
name and password that works on every phone and laptop without an app ("Yes, add it", after the
options were compared: Bluetooth provisioning needs the Espressif app on phones and `esp_prov` on
laptops; Web Bluetooth does not exist on iPhone; Wi-Fi Easy Connect does not exist on iPhone).

## Context
- Station credentials can be set by the USB console (`wifi set`, V1-15) and by BLE provisioning
  (ADR 0027), which needs an app. Every device with a browser can already reach the user access
  point page (`xover-XXXX`, WPA2, ADR 0028 decision 4) at `http://192.168.4.1/`.
- On 2026-12-04 the board kept retrying a stale network: the station logged nothing on failure, so
  the cause (ESP-IDF reason 201, no AP found) was invisible.
- X3 caps network strings at 32 characters. A WPA2 passphrase is 8..63 characters, or 64 hex digits.

## Decision
1. Routes, on the user AP table only (`xoweb_route_userap`): `GET /api/wifi` returns
   `{"configured":bool,"connected":bool,"ip":"a.b.c.d"}` (no network name, no password);
   `PUT /api/wifi` takes `{"ssid":"...","pass":"...","code":"..."}`. The station table and the admin
   server never serve them, so a client on the home network cannot move the device to another
   network.
2. Access control: the WPA2 user AP (only people with its passphrase reach the page) plus the
   device setup code, the 10-character BLE proof of possession (`xoprov_pop_get`, ADR 0027; read
   with `prov pop` on the console). One secret for both setup paths. Compared in constant time.
   After 5 wrong codes the route answers `E_BUSY` until reboot. No upload token: the token protects
   the audio configuration, and a new user has no token yet.
3. Body (pure, host-tested `xoweb_wifi_parse`): at most 512 bytes, `application/json`, exactly the
   three string keys (no unknown or duplicate key), `ssid` 1..32 bytes, `pass` empty (open network)
   or 8..64 bytes, `code` exactly 10 characters, lengths after JSON unescaping, no `\u0000`. Any
   other body is `E_SCHEMA` and nothing is stored. X3 deviation: `pass` may be up to 64 characters
   because that is the WPA2 limit; the other bounds of X3 hold.
4. Effect: `xosec_nvs_wifi_set`, then `xonet_sta_reload` joins the new network without a reboot
   (APSTA while the user AP is up). The user AP stays up; in APSTA its channel follows the home
   network, so the phone may reconnect once. Audio, outputs and protection are not touched (S2, S4).
5. Secrets: the password and code are never logged or returned, request buffers, the parsed request
   and cJSON's copy of the password are overwritten after use (X2). Wrong codes and stores are logged
   without values.
6. Diagnostics: `xonet` logs `STA disconnected: reason N, rssi R` when the reason changes, so a
   failing join shows why (201 no AP found, 15 wrong password, and so on). `GET /api/wifi` returns
   the same reason and the page explains it.
7. No station retries while a client is on the soft-AP. Measured on 2026-12-04: with a stale saved
   network the station retried every 5 s; each failed join scans every channel, and a laptop on the
   user AP failed its handshake (reason 15) or lost the link. Retries now back off (5 s doubling to
   120 s, reset by a join or a reload) and wait while the soft-AP has clients (a client counts only
   after its handshake, so back-off is what protects the handshake itself); `xonet_sta_reload` still
   joins at once.

## Consequences
- The page gets a password input on plain HTTP. Browsers may mark the field as not secure; the link
  itself is WPA2-encrypted on the user AP, the only place the form is served.
- `xonet.h` gains `xonet_sta_configured`, `xonet_sta_reload` and `xonet_sta_last_reason`; `xoweb_req.h` gains
  `XOWEB_ROUTE_WIFI_GET`, `XOWEB_ROUTE_WIFI_PUT` and `XOWEB_WIFI_PUT_MAX`; new `xoweb_wifi.h`.
- Runtime behaviour on the board is UNVERIFIED until run with a phone.
