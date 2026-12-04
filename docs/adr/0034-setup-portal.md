# ADR 0034: Open Wi-Fi setup network `xover-connect` with a captive page

Status: Accepted. On 2026-12-04 the maintainer found the V2-12 setup (join `xover-XXXX` with its
passphrase, open the page, type the setup code from the console) too hard ("This current setup is
difficult") and proposed an open access point whose page opens by itself. The simpler version below
was proposed and accepted ("Ok"). A full button and LED menu comes later.

## Context
- ADR 0033 puts a Home Wi-Fi form on the user AP page. It needs two secrets the user does not have
  at hand: the user AP passphrase and the setup code (both read on the USB console).
- Phones and laptops probe a known URL after joining a network. If the answer is not the expected
  one, they open a "sign in to network" sheet (captive portal). This works on iPhone, Android,
  Windows, macOS and most Linux desktops without an app.
- The ESP32-S3 has one soft-AP. The admin AP (ADR 0022) and the user AP (ADR 0028 decision 4)
  already share it through the pure hand-over in `userap_plan`.
- The board has one LED (GPIO21) and the BOOT button (GPIO0), which must not be held at power-on.

## Decision
1. **Setup network.** SSID `xover-connect`, open (no password), visible, at most 1 client. While it
   is up, it replaces the user AP on the soft-AP (APSTA mode, so the station can scan). The admin
   window outranks it: when the window opens, the setup network closes.
2. **When it opens.**
   - At boot when no home network is stored.
   - When a stored home network has not been joined for 2 minutes. This happens at most once per
     outage: it re-arms after a join or after a save.
   - On request: the BOOT button (hold 2 s, release, then wait 3 s without pressing; the LED
     double-blinks while it waits) or the console command `userap setup`.
3. **When it closes.** After 5 minutes, 3 s after a save (so the answer reaches the phone), or when
   the admin window opens. A 5-minute timeout without a save does not re-arm the automatic opening.
4. **Captive page.** A DNS responder on UDP 53 answers every A query from a setup client with
   192.168.4.1 (AAAA and other types get an empty answer). On port 80, setup clients get their own
   route table: `GET /` (setup page), `GET /api/scan` (networks found when the network opened),
   `PUT /api/setup`. Every other `GET` is answered `302` to `http://192.168.4.1/`, which makes the
   phone show the page. The setup table never serves the audio configuration, `/api/user`,
   `/api/wifi` or the admin routes.
5. **Save.** `PUT /api/setup` takes `{"ssid":"...","pass":"..."}`, with the ADR 0033 bounds and
   checks (512-byte body, exactly these keys, `ssid` 1..32, `pass` empty or 8..64, no `\u0000`).
   No setup code. It stores with `xosec_nvs_wifi_set`; when the setup network has closed, the station
   joins with `xonet_sta_reload` (no reboot), and the user AP comes back.
6. **Station during setup.** The station does not retry while the setup network is up (a failed
   join scans all channels and breaks a phone's handshake, ADR 0033 decision 7).
7. **LED.** Fast blink (2 Hz) while the setup network is up; steady while the station is connected;
   off otherwise. Admin window and button gesture patterns take precedence.
8. **Audio is not touched.** The setup network opens no path to audio, outputs or protection, so it
   neither mutes nor unmutes (S2, S4 and S7 unchanged).

## Security
An open network means anyone in range can join while it is up and store a network of their choice.
Limits: it is up only on the triggers above, for at most 5 minutes, one client, and it closes on the
first save. The worst outcome is that the device joins another network: the station routes still
need the upload token for any configuration change, and protection is still locked (S4). The page is
plain HTTP on an open network, so the home password crosses the air unencrypted during those
minutes; the page says so. A user who wants no open network can still use the console (`wifi set`),
BLE provisioning, or the V2-12 form on the WPA2 user AP.

## Consequences
- Deviations from the proposal accepted on 2026-12-04: the board joins without a reboot (decision 5);
  audio is left as it is instead of muted (decision 8); the button gesture is "hold 2 s, release,
  wait 3 s" because a plain long hold already arms the admin window (5 s) and the BLE gesture uses
  "hold, release, hold".
- Public header changes: `xonet.h` (`xonet_ap_start_setup`), `xoweb_req.h` (portal routes,
  `xoweb_route_portal`, `XOWEB_TABLE_PORTAL`, an extra `portal_up` argument of `xoweb_pick_table`),
  `xoweb_wifi.h` (`xoweb_wifi_parse_setup`), `userap_plan.h` (portal events and actions),
  `prov_gesture.h` (`prov_gesture_take_portal`), `adminwin_idf.h` (`adminwin_idf_set_portal`),
  `xouserap.h` (portal entry points), `xocons_parse.h` (`XOCONS_CMD_USERAP_SETUP`), new
  `portal_plan.h` (pure: trigger rules, DNS answer, scan list JSON).
- Runtime behaviour on phones and laptops is UNVERIFIED until a person runs it.

## Amendment 2026-12-04 (V2-13b, internal RAM)
On the board, V2-13 left too little internal RAM: the main web server failed to start
(ESP_ERR_HTTPD_TASK) and the admin window task could not be created. V2-13b changes:
- The setup task exists only while the setup network is open. A 200 ms esp_timer runs the
  trigger rules and creates the task on an OPEN action; the task deletes itself after the close.
  If the task cannot be created, the open is reported as failed and logged with the largest
  free internal block. Its stack is 3072 bytes (912 bytes unused at close on the board).
- The scan list, the DNS buffers and the scan JSON buffer live in PSRAM (`EXT_RAM_BSS_ATTR`).
- `xoapp_run` returns after it starts the app task, so `app_main` returns and IDF frees the
  main task stack. Public header change: the `xoapp.h` comment only; the signature is unchanged.
- A manual open (console or button) also uses up the current outage's automatic open, so the
  setup network does not reopen by itself after it times out.

## Amendment 2026-12-05 (V2-27, user AP off by default)
ADR 0028 now leaves the WPA2 user AP off unless `userap on` was given, so on a default device
`xover-connect` is the only network it ever shows. "The user AP comes back" in decisions 1 and 5
applies only when it is turned on. The triggers in decision 2 are unchanged; whether the 2-minute
rule should stay is docs/questions.md Q40.
