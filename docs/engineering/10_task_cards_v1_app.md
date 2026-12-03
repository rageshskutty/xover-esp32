# V1 task cards, part 2: target glue, application, API, UI, bench (waves 2-5) and human cards

Authority: ADR 0023, `08_v1_plan_hld.md` (rules 1-11), part 1 (`09_task_cards_v1_core.md`, card conventions and "Read only" meaning). Target-only code has no host test; its evidence is the green CI `target-build` matrix (V2: no local ESP-IDF, so local target claims are UNVERIFIED). Hardware behaviour is always UNVERIFIED (V1). ESP-IDF version is 5.5.6 (pinned in CI); use only APIs of that version, never `i2s_ll_*` or other private HAL calls.

Common ESP-IDF conventions for these cards:
- `static const char *TAG = "<component>";` and `ESP_LOGx` only on core 0; never log secrets, tokens, Wi-Fi passwords or protection values (X2, ADR 0014 P3).
- Every `esp_err_t` is checked; a failure that leaves outputs in an unknown state drives the mute pin low (S2).
- Tasks are created with `xTaskCreatePinnedToCore`; static task memory is not required in v1.

---

## V1-14 CFG-STORE-IDF: partition backend for `cfgstore`
- **Wave 2, Sonnet, depends on V1-03. Branch `task/V1-14-cfg-store-idf`. Est. 90 LOC.**
- **Read only:** `cfgstore.h` (V1-03, `cfgstore_io_t`); `firmware/partitions.csv` (rows `xocfg_a`, `xocfg_b`); `protstore/prot_store_nvs.c` (whole, 69 lines, style template).
- **Create:** `firmware/components/xocfg/include/cfgstore_part.h`, `firmware/components/xocfg/cfgstore_part.c`. Modify `xocfg/CMakeLists.txt`: add the source and `PRIV_REQUIRES esp_partition` (and `spi_flash` if the linker asks).
```c
#include "esp_err.h"
#include "cfgstore.h"
#define CFGSTORE_PART_SUBTYPE_A 0x40
#define CFGSTORE_PART_SUBTYPE_B 0x41
/* Finds the two data partitions by subtype (ESP_PARTITION_TYPE_DATA) and fills io.
 * ESP_ERR_NOT_FOUND if either is missing or smaller than CFGSTORE_SLOT_BYTES. */
esp_err_t cfgstore_part_io(cfgstore_io_t *io);
```
Callbacks: `read` -> `esp_partition_read(p, off, buf, len)`; `erase` -> `esp_partition_erase_range(p, 0, p->size)` (size is 64 KiB, sector aligned); `write` -> `esp_partition_write(p, off, buf, len)` (raw NOR write, no encryption in v1). Slot 0 = subtype 0x40, slot 1 = 0x41. Return 0 on `ESP_OK`, -1 otherwise.
- **Acceptance:** target-build green; `docs/api.md` 2.5 gets 2 lines. **Rules:** C3, C4, S1, V2, X2. **Stop:** flash encryption is enabled in `sdkconfig.defaults` (then NOR marker writes are not bit-exact; write to `docs/questions.md`).

## V1-15 SECRETS-NVS: token and Wi-Fi credentials in NVS
- **Wave 2, Haiku, depends on V1-07. Branch `task/V1-15-secrets-nvs`. Est. 120 LOC.**
- **Read only:** `xosec.h` (V1-07); ADR 0023 D9, D10; `protstore/prot_store_nvs.c` (NVS usage template).
- **Create:** `firmware/components/xosec/include/xosec_nvs.h`, `xosec_nvs.c`; CMake `PRIV_REQUIRES nvs_flash esp_hw_support` (for `esp_fill_random`).
```c
#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"
#include "xosec.h"
#define XOSEC_NVS_NS_SEC  "xover_sec"   /* key "token", blob 32 bytes */
#define XOSEC_NVS_NS_NET  "xover_net"   /* keys "ssid" (str), "pass" (str) */
esp_err_t xosec_nvs_token_load(uint8_t tok[XOSEC_TOKEN_BYTES], bool *have); /* missing -> ESP_OK, *have=false */
esp_err_t xosec_nvs_token_set(const uint8_t tok[XOSEC_TOKEN_BYTES]);
esp_err_t xosec_nvs_token_gen(uint8_t tok[XOSEC_TOKEN_BYTES]);   /* esp_fill_random, then set */
esp_err_t xosec_nvs_token_clear(void);
esp_err_t xosec_nvs_wifi_load(char ssid[33], char pass[65], bool *have);
esp_err_t xosec_nvs_wifi_set(const char *ssid, const char *pass); /* ssid 1..32, pass 0..64 else ESP_ERR_INVALID_ARG */
esp_err_t xosec_nvs_wifi_clear(void);
```
`nvs_commit` after every set/clear. A blob of the wrong length loads as missing. Callers keep the token in RAM (`xoapp`) and never log it.
- **Acceptance:** target-build green. **Rules:** X2, C4, C3, V2, S4.

## V1-16 AUDIT-NVS: audit backend
- **Wave 2, Haiku, depends on V1-10. Branch `task/V1-16-audit-nvs`. Est. 80 LOC.**
- **Read only:** `xoaudit.h` (V1-10); ADR 0023 D12.
- **Create:** `firmware/components/xoaudit/include/xoaudit_nvs.h`, `xoaudit_nvs.c`. `esp_err_t xoaudit_nvs_open(xoaudit_t *a);` opens namespace `xover_aud`, keys `e00`..`e63` (blob 16), `head` (u32), fills a static `xoaudit_io_t`, calls `xoaudit_open`. `void xoaudit_nvs_log(uint8_t event, uint8_t reason, uint32_t detail);` appends with `uptime_s = esp_timer_get_time() / 1000000`, guarded by a FreeRTOS mutex (core 0 only), and logs one `ESP_LOGI` line `audit seq=%u ev=%u reason=%u detail=%08x`.
- **Acceptance:** target-build green. **Rules:** X2, C4, C3, V2, R2 (never called from core 1).

---

## V1-17 DSP-TASK (T41): the core-1 audio task
- **Wave 3, Sonnet, depends on V1-06. Branch `task/V1-17-dsp-task`. Est. 200 LOC.** Supersedes the T41 addendum of `07_task_cards_chain_runtime_v1.md` (its open contract is ADR 0023 D1-D3).
- **Read only**
| File | Symbols |
|---|---|
| `dspfeed.h` | whole (V1-06) |
| `firmware/components/tdmout/include/tdmout.h` | `tdmout_start`, `tdmout_stop`, `tdmout_write`, `TDMOUT_LANE*` |
| `firmware/components/audiosrc/include/audiosrc.h` | `audiosrc_start`, `audiosrc_stop`, `audiosrc_read`, `AUDIOSRC_RING_CAPACITY` |
| `firmware/components/audiosrc/internal/audiosrc_ring.h` | `audiosrc_frame_t`, `audiosrc_ring_count` (contract only) |
| `dspchain.h` | `dspengine_t`, `dspengine_init`, `dspengine_state`, `dspengine_request_stop` |
- **Create:** `firmware/components/dspfeed/include/dsptask.h`, `firmware/components/dspfeed/dsptask_idf.c` (CMake: add source, `PRIV_REQUIRES tdmout audiosrc freertos esp_timer`; the idf file is built only when `ESP_PLATFORM`).
- `audiosrc` needs a count query for D2: add `size_t audiosrc_available(void);` to `audiosrc.h` (returns `audiosrc_ring_count`) in this card; one line in `docs/api.md` 2.3.
```c
#include <stdint.h>
#include "esp_err.h"
#include "dspchain.h"
#define DSPTASK_CORE        1
#define DSPTASK_PRIO        20
#define DSPTASK_STACK       6144
#define DSPTASK_PREFILL     128U    /* frames, ADR 0023 D2 */
#define DSPTASK_PREFILL_MS  50U
#define DSPTASK_BACKLOG_MAX 1024U
#define DSPTASK_WRITE_TIMEOUT_MS 20U
typedef struct {
    uint32_t underrun_blocks, resync_count, tx_timeouts, blocks;
} dsptask_stats_t;
/* Creates the task. The engine must be initialised (dspengine_init) and outlive the task.
 * tdmout_init and audiosrc_init must have succeeded. ESP_ERR_INVALID_STATE if already running. */
esp_err_t dsptask_start(dspengine_t *e);
void dsptask_get_stats(dsptask_stats_t *out);  /* any task; reads atomics */
```
Task body:
1. `tdmout_start()`, then `audiosrc_start()`; on error log once, set a `start_failed` flag, delete the task (outputs stay muted, mute pin is the app's).
2. Prefill wait: poll `audiosrc_available()` every 1 ms (`vTaskDelay(1)`) until >= 128 or 50 ms.
3. Loop forever: if `audiosrc_available() > 1024` read and discard (in 64-frame chunks) until 128 remain, `resync_count++`. `n = audiosrc_read(buf, 64)` (`buf` is `audiosrc_frame_t[64]` cast to `dspfeed_frame_t` with `_Static_assert` on size and member offsets). `dspfeed_process_block(&feed, e, buf, n)`. `tdmout_write(0, feed.lane0, sizeof feed.lane0, NULL, 20)` and lane 1 likewise; on `ESP_ERR_TIMEOUT` `tx_timeouts++` and `dspengine_request_stop(e)` (ignore its E_STATE). `blocks++`.
4. No logging, no heap inside the loop (R1 applies to the loop body even though the file is `_idf.c`).
- **Acceptance:** target-build green; `check.py` PASS. Runtime UNVERIFIED until H-BRINGUP. **Rules:** R1, R2, R3, S7, V1. **Stop:** `tdmout_write` blocks longer than one block in the design (cannot be known without hardware: do not tune, ship as specified).

## V1-18 DAC-INIT: PCM5122 init at boot
- **Wave 3, Sonnet, depends on nothing (can start in wave 1). Branch `task/V1-18-dac-init`. Est. 120 LOC.**
- **Read only:** `pcm5122/internal/pcm5122_ctl.h` (whole, 20 lines); `firmware/main/board_config.h` (`XOVER_PIN_I2C_*`, `XOVER_I2C_FREQ_HZ`, `XOVER_DAC*_I2C_ADDR`, `XOVER_DAC*_TDM_OFFSET_BCK`, `XOVER_TDM_*`, `XOVER_I2S1_*`); `firmware/main/main.c` lines of the I2CSCAN block (`i2c_master_bus_config_t`, about lines 95-110) as the bus template.
- **Create:** `firmware/components/pcm5122/include/pcm5122_boot.h`, `firmware/components/pcm5122/pcm5122_boot_idf.c` (CODEOWNERS path; S6 test not applicable beyond the existing `test_pcm5122_ctl`, state that in the PR). CMake: add source, `PRIV_REQUIRES esp_driver_i2c` and the include path of `firmware/main` is not visible from a component: pass the board values in.
```c
#include <stdint.h>
#include "esp_err.h"
typedef struct {
    int sda_gpio, scl_gpio; uint32_t i2c_hz;
    uint8_t addr[3];             /* DAC0, DAC1, DAC2 */
    uint32_t tdm_offset_bck[2];  /* DAC0, DAC1 */
    uint16_t lane_bck[3];        /* 128, 128, 64 */
    bool init_dac2;              /* false until H-Q14 records the I2S AFMT code */
} pcm5122_boot_cfg_t;
/* Creates the I2C master bus (internal pull-ups off), adds three devices, runs
 * pcm5122_ctl_init_tdm for DAC0 and DAC1. DAC2 is skipped while init_dac2 is false. */
esp_err_t pcm5122_boot_init(const pcm5122_boot_cfg_t *cfg);
/* Reads status of DAC i and returns pcm5122_status_is_running_48k_tdm(st, lane_bck[i]). */
esp_err_t pcm5122_boot_running(uint8_t i, bool *running);
```
Bus adapter: `pcm5122_bus_t.write` = `i2c_master_transmit(dev, {reg, val}, 2, 50)`, `read` = `i2c_master_transmit_receive(dev, &reg, 1, val, 1, 50)`. The app (V1-21) fills the cfg from `board_config.h`; `init_dac2 = false` and the boot log says `DAC2 init skipped (docs/questions.md Q14)`.
- **Acceptance:** target-build green. **Rules:** S1, C5, C3, V1, V2. **Stop:** any register value not already in `pcm5122_regs.c` is needed (S1).

## V1-19 NET-WIFI: `xonet` owns Wi-Fi; admin glue uses it
- **Wave 3, Sonnet, depends on V1-15. Branch `task/V1-19-net-wifi`. Est. 250 LOC (150 new, 100 changed).**
- **Read only**
| File | Symbols / lines |
|---|---|
| `adminwin/adminwin_idf.c` | `wifi_prepare` (169-203), `ap_ssid` (204-228), `ap_start` (229-262), `ap_stop` (263-279), `wifi_event` (94-108), the `HTTPD_DEFAULT_CONFIG` line in `ap_start` |
| `main/bringup_laneoffset.c` | `lo_wifi_event`, `lo_wifi_start` (141-198) as the STA template |
| `xosec_nvs.h` | `xosec_nvs_wifi_load` |
| ADR 0023 | D8, D10 |
- **Create:** `firmware/components/xonet/{CMakeLists.txt, include/xonet.h, xonet_idf.c}` (`PRIV_REQUIRES esp_wifi esp_netif esp_event nvs_flash xosec`).
```c
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
/* esp_netif_init, default event loop, both netifs, esp_wifi_init. Loads credentials;
 * if present: STA mode, connect, auto-reconnect every 5 s on disconnect. Idempotent. */
esp_err_t xonet_start(void);
/* Admin AP on (APSTA if STA credentials exist, else AP): hidden, open, max 1 station. */
esp_err_t xonet_ap_start(const char *ssid, uint8_t channel);
esp_err_t xonet_ap_stop(void);                 /* back to STA (or Wi-Fi off without credentials) */
uint32_t xonet_sta_ip(void);                   /* network byte order as lwIP stores it; 0 if none */
uint32_t xonet_ap_ip(void);
uint32_t xonet_ap_mask(void);
bool xonet_sta_connected(void);
```
- **Modify `adminwin_idf.c`:** delete the Wi-Fi init and mode code in `wifi_prepare`, `ap_start`, `ap_stop`; call `xonet_ap_start(ssid, CONFIG_XOVER_ADMIN_AP_CHANNEL)` / `xonet_ap_stop()`; keep the station-count events by registering for `WIFI_EVENT_AP_STACONNECTED/DISCONNECTED` as now. Admin httpd: `hc.server_port = 8080; hc.ctrl_port = 32769;` and log `admin page http://<ap ip>:8080/` (ADR 0023 D8). `adminwin/CMakeLists.txt` adds `xonet` to `PRIV_REQUIRES`. Update ADR 0022 "Consequences" with one line pointing to ADR 0023 D8.
- `main.c` NONE mode: call `xonet_start()` before `adminwin_idf_start()`.
- **Acceptance:** target-build green (all four modes); `test_admin_window` unchanged and green. **Rules:** S4, X2, X5, C3, V2. **Stop:** the pure `admin_window.c` would need a change (it must not).

## V1-20 CONSOLE (T43): USB Serial/JTAG console
- **Wave 3, Sonnet, depends on V1-08, V1-15, V1-19. Branch `task/V1-20-console`. Est. 180 LOC.** Supersedes T43's card text in `03_task_catalog.md`.
- **Read only:** `xocons_parse.h` (V1-08), `xosec.h`, `xosec_nvs.h`, `adminwin_idf.h` (`adminwin_idf_serial_arm`), ADR 0023 D9, D10.
- **Create:** `firmware/components/xocons/include/xocons.h`, `xocons_idf.c` (`PRIV_REQUIRES esp_driver_usb_serial_jtag xosec adminwin esp_system`).
```c
#include "esp_err.h"
typedef void (*xocons_status_fn)(char *out, size_t cap); /* app fills a one-line status */
/* Installs the USB Serial/JTAG driver (rx/tx buffers 512) and starts task "xo_cons" on core 0, prio 3, stack 4096. */
esp_err_t xocons_start(xocons_status_fn status);
```
Loop: read bytes (`usb_serial_jtag_read_bytes`, timeout 100 ms), echo printable bytes except while the current line starts with `wifi set` or `token set` (after the second word, echo `*`), assemble lines up to 160 bytes (longer: discard until newline, reply `ERR E_TOO_LONG`), parse, act, reply on the console with `OK` / `ERR <code>` written by `usb_serial_jtag_write_bytes` (never `ESP_LOG`):
| cmd | action |
|---|---|
| HELP | write `xocons_help_text()` |
| STATUS | call `status` callback, write the line |
| WIFI_SET / WIFI_CLEAR | `xosec_nvs_wifi_set/clear`; reply `OK reboot to apply` |
| TOKEN_SET | `xosec_hex_to_token` then `xosec_nvs_token_set`; app reload hook (see V1-21: `xoapp_reload_token()`) |
| TOKEN_GEN | `xosec_nvs_token_gen`, reply `OK <64 hex>` once |
| TOKEN_CLEAR | `xosec_nvs_token_clear` |
| ADMIN_ARM | `adminwin_idf_serial_arm()`; reply its result |
| REBOOT | reply `OK`, `vTaskDelay(100 ms)`, `esp_restart()` |
`xoapp_reload_token` is declared weak in this card (`__attribute__((weak)) void xoapp_reload_token(void) {}`) so V1-20 can merge before V1-21.
- **Acceptance:** target-build green. **Rules:** S4 (serial arm only via the existing entry point), X2, C3, V2, C4.

---

## V1-21 APP-CORE: product boot path, transactions, mute pin, status
- **Wave 4, Sonnet with an Opus review of the PR, depends on V1-04, V1-05, V1-13, V1-14, V1-16, V1-17, V1-18 (V1-19/V1-20 optional at merge time). Branch `task/V1-21-app-core`. Est. 400 LOC.**
- **Read only**
| File | Symbols |
|---|---|
| HLD | sections 3.2, 3.3, 3.4 |
| ADR 0023 | D4, D5, D6, D7, D11 |
| `appsm.h`, `xomute.h`, `xocfg.h`, `xocfg_build.h`, `cfgstore.h`, `cfgstore_part.h`, `dsptask.h`, `pcm5122_boot.h`, `xoaudit_nvs.h`, `xosec.h`, `xosec_nvs.h`, `xonet.h` | whole headers |
| `protstore/include/prot_store.h`, `prot_store_nvs.h` | `prot_store_load`, `prot_store_save`, `prot_store_scratch_t`, `prot_store_nvs_io` |
| `adminwin_idf.h` | whole |
| `dspchain.h` | engine functions |
| `main/main.c` | `app_main` NONE branch (last 12 lines) |
- **Create:** `firmware/components/xoapp/include/xoapp.h`, `xoapp_idf.c`, `xoapp_status.c` (CMake `REQUIRES xocfg dspfeed protstore adminwin xosec xoaudit pcm5122 xonet`, `PRIV_REQUIRES driver esp_timer esp_app_format`). Modify `main.c` NONE branch to call `xoapp_run()` (which never returns) instead of the idle loop; `main/CMakeLists.txt` REQUIRES `xoapp`.
```c
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "xocfg.h"
void xoapp_run(void);                                           /* boot sequence HLD 3.2, then app loop */
xo_err_t xoapp_apply(const char *json, size_t len);             /* D6 apply; blocks up to 1 s */
xo_err_t xoapp_commit(uint32_t *seq);                           /* D6 commit */
xo_err_t xoapp_admin_commit(const char *json, size_t len);      /* D7, only while the window is open */
size_t xoapp_status_json(char *out, size_t cap);                /* D11 keys exactly, returns length */
size_t xoapp_active_config(char *out, size_t cap);              /* 0 if none */
xo_err_t xoapp_check_token(const char *auth_header, size_t len); /* xosec_check_bearer + 1/s limit */
void xoapp_reload_token(void);                                  /* strong definition of V1-20's weak symbol */
```
Rules inside `xoapp_idf.c`:
- One FreeRTOS mutex `s_tx` (core 0 only) guards `appsm_tx_*` and the document buffers; `appsm_tx_begin` decides `E_BUSY`.
- Document buffers: `static char s_active[32769]`, `s_committed_crc` (CRC-32 of the committed bytes, `dirty` = CRC of active differs).
- Mute pin: a 10 ms `esp_timer` periodic callback (core 0) computes `xomute_pin_high` from current inputs and writes the GPIO only on change; fault or `adminwin_idf_mute_required()` -> low within that tick.
- Activation wait: after `dspengine_request_activate`, poll `dspengine_state()` every 5 ms up to 250 ms for `RAMP_UP` or `RUN`; else `APPSM_EV_ACTIVATE_TIMEOUT` (FAULT, pin low, audit FAULT).
- Apply: `appsm_tx_begin(APPLY)` -> `xocfg_validate(NETWORK)` -> `xocfg_build` -> `dspengine_request_activate` (engine swaps with its own ramp) -> wait ack -> `xocfg_release(take_retired)` within 100 ms (poll) -> copy doc to `s_active` -> audit CFG_APPLY -> `appsm_tx_end(ACKED)`. Any validation/build error -> `appsm_tx_end(REJECTED)`, `xocfg_discard`, return the code.
- Commit: `appsm_tx_begin(COMMIT)` -> `cfgstore_save(s_active)` -> audit CFG_COMMIT -> `tx_end(DONE)`; IO/VERIFY -> `tx_end(FAILED)`, return `XO_E_IO`.
- Admin commit: `appsm_tx_begin(ADMIN_COMMIT)` -> `xocfg_validate(ADMIN)` -> build into a free arena (proves it builds) then `xocfg_discard` -> `prot_store_save` -> `cfgstore_save` -> audit PROT_COMMIT (detail = record CRC) -> `adminwin_idf_report_commit()` -> `tx_end(DONE)`. When the window closes (poll `adminwin_idf_window_open()` in the app loop every 100 ms): `appsm_event(ADMIN_CLOSED)` and rerun boot steps 6-7 (record reload, stop engine if running, re-install protection while MUTED).
- Never calls `dspengine_clear_fault` (ADR 0011).
- Status JSON built with `snprintf`, keys in the D11 order.
- **Acceptance:** target-build green; host suite unchanged; `check.py` PASS; a PR section "Boot trace (expected)" listing the log lines in order. Runtime UNVERIFIED. **Rules:** S2, S4, S7, R2, V1. **Stop:** a needed function is missing from a merged header (do not add it to another component; write a question).

## V1-22 CTRL-API: main HTTP server
- **Wave 4, Sonnet, depends on V1-09, V1-19, V1-21. Branch `task/V1-22-ctrl-api`. Est. 300 LOC.**
- **Read only:** `xoweb_req.h` (V1-09), `xoapp.h` (V1-21), `xonet.h` (`xonet_sta_ip`), `adminwin_idf.c` `sockaddr_ipv4` and `request_from_admin_ap` (109-151, to copy the local-address lookup), ADR 0023 D8.
- **Create:** `firmware/components/xoweb/include/xoweb_srv.h` (`esp_err_t xoweb_start(void);`), `xoweb_idf.c`. `xoweb/CMakeLists.txt`: `REQUIRES esp_http_server` `PRIV_REQUIRES xoapp xonet lwip` and `EMBED_TXTFILES "../../../web/index.html"` (V1-24 fills the file). Remove the unused `json` REQUIRES.
- Server: `HTTPD_DEFAULT_CONFIG()`, port 80, ctrl 32768, `max_uri_handlers 8`, `lru_purge_enable true`, started from `xoapp_run` once `xonet_sta_connected()` (retry every 1 s). One generic handler per method (`uri = "/*"`, `uri_match_fn = httpd_uri_match_wildcard`) that does: `xoweb_request_on_sta` else 404 body `{"err":"E_NONE"}`; `xoweb_route`; UNKNOWN -> same 404; token routes -> `xoapp_check_token(Authorization header)`; body routes -> `xoweb_check_body(route, req->content_len, Content-Type)`; receive the body into a static 32769-byte buffer guarded by the app transaction (the handler runs one request at a time: `max_open_sockets` default, server task single-threaded); dispatch:
| route | call | response |
|---|---|---|
| INDEX | embedded `index.html` | `text/html` |
| STATUS | `xoapp_status_json` | 200 |
| CONFIG_GET | `xoapp_active_config` (0 -> 404 `E_NONE`) | 200 `application/json` |
| CONFIG_PUT | `xoapp_apply` | `{"ok":true}` or error |
| CONFIG_COMMIT | `xoapp_commit` | `{"ok":true,"seq":N}` |
| RESPONSE | 404 `E_NONE` until V1-26 | - |
Errors: status `xoweb_http_status(name)`, body `xoweb_err_body(name)`. Never echo request bodies in logs.
- **Acceptance:** target-build green. CODEOWNERS path: S6 evidence = V1-09's tests plus V1-12's fixture loop (both called on this path). **Rules:** X3, X5, S4, S6, V2.

## V1-23 ADMIN-API: admin routes on the window server
- **Wave 4, Sonnet, depends on V1-21, V1-22. Branch `task/V1-23-admin-api`. Est. 150 LOC.**
- **Read only:** `adminwin_idf.c` `status_get` (152-168), `ap_start` httpd part, `request_from_admin_ap`; `xoweb_req.h`; `xoapp.h`; ADR 0014 P3 "Access control" (line 115).
- **Modify:** `adminwin_idf.c`: replace the placeholder `/` handler with routes `GET /`, `GET /admin` (embedded `web/admin.html`, `EMBED_TXTFILES` in `adminwin/CMakeLists.txt`) and `PUT /admin/config`. Each handler first `request_from_admin_ap` (else unknown-path answer). PUT: `adminwin_auth_allowed` (rate limit; else 409 `E_BUSY`), `Host` header must equal the AP IP string (and `Origin`, if present, `http://<ap ip>:8080`) else 403 `{"err":"E_AUTH"}`, token via `xoapp_check_token` (failure -> `adminwin_idf_report_auth_fail()`, audit AUTH_FAIL, 401), body checks, then `xoapp_admin_commit`. `adminwin` PRIV_REQUIRES gains `xoapp xoweb`; to avoid a cycle `xoapp` must not REQUIRE `adminwin`'s private parts (it uses only `adminwin_idf.h`) - if CMake reports a cycle, move the three handlers to `xoweb/xoweb_admin_idf.c` and register them through a new `adminwin_idf_set_routes(const httpd_uri_t *routes, size_t n)` (one-line api.md change).
- **Acceptance:** target-build green; `test_admin_window` unchanged. **Rules:** S4, X2, X3, S6, V2.

---

## V1-24 WEB-UI: `web/index.html`
- **Wave 5, Haiku, depends on V1-22. Branch `task/V1-24-web-ui`. Est. 300 lines HTML/JS, no external resources (X5), at most 24 KB.**
- **Read only:** ADR 0023 D8 (endpoints), D11 (status keys); `configs/example_2way_sub.json` (sample to show the format).
- **Modify:** `web/index.html` (replace the placeholder). One file, inline CSS and JS, no framework, no CDN.
- Content: status panel polling `GET /api/status` every 2 s (show `app`, `engine`, `mute_pin`, `dirty`, counters; red banner when `app` is `FAULT`: "Fault latched: power-cycle the device"); token input stored in `sessionStorage` only; file picker + textarea for the JSON; buttons "Validate and apply" (`PUT /api/config`), "Commit to flash" (`POST /api/config/commit`, enabled when `dirty`), "Download active" (`GET /api/config`); error display maps the `err` code to a one-line explanation (table of the D8 codes). No protection editing on this page.
- **Acceptance:** file under 24 KB (`wc -c`), target-build green (embedded), manual check UNVERIFIED. **Rules:** X5, X2, C7, V1, C1.

## V1-25 ADMIN-UI: `web/admin.html`
- **Wave 5, Haiku, depends on V1-23. Branch `task/V1-25-admin-ui`. At most 12 KB.**
- Content: warning paragraph (ADR 0014 P3 "Warning"), a checkbox "I understand that changing protection can damage speakers and amplifiers" that enables the upload control, token field, JSON upload to `PUT /admin/config`, result line. Shows that the window closes after one successful commit.
- **Rules:** S4, X5, X2, C7, V1.

## V1-26 RESP-API: magnitude response endpoint
- **Wave 5, Sonnet, depends on V1-01, V1-22. Branch `task/V1-26-resp-api`. Est. 120 LOC.**
- **Create:** `firmware/components/xocfg/include/xocfg_resp.h`, `xocfg_resp.c`, `host/tests/test_xocfg_resp.c` (owned).
```c
#include "xocfg.h"
/* JSON {"id":"<id>","f_hz":[983 numbers %.6g],"db":[983 numbers %.3f]} for the output with
 * that id in cand. Returns length, 0 if id unknown or cap too small (needs about 20 KB). */
size_t xocfg_response_json(const xocfg_candidate_t *cand, const char *id, char *out, size_t cap);
```
Uses `dspprot_static_grid` and `dspprot_static_bound_db`. The app keeps the active candidate (V1-21 stores it in a static) and the RESPONSE route calls this with `xoweb_query_id`.
- **Tests:** 2way example, id `left_woofer`: 983 points, `max(db)` = -3.5266 within 0.05; unknown id -> 0; cap 100 -> 0.
- **Rules:** C2, X3, C5, R4, V3.

## V1-27 TONE-2LANE: bring-up tone through both lanes
- **Wave 5, Haiku, depends on V1-17, V1-18. Branch `task/V1-27-tone-2lane`. Est. 90 LOC.**
- **Read only:** `main/bringup_tone.h` (whole); `main/Kconfig.projbuild` (choice block); `dspfeed.h` (`dspfeed_t` lane buffers); `tdm_pack.h`; `tdmout.h`.
- **Create:** `firmware/main/bringup_tone2.c/.h`; Kconfig choice `XOVER_BRINGUP_MODE_TONE` ("tone at <= -30 dBFS on all six channels, speakers and amps disconnected (AGENTS S3)"). The mode: mute pin stays LOW for the whole run unless `CONFIG_XOVER_BRINGUP_TONE_UNMUTE` (default n, help text repeats S3) is set; `tdmout_init`, `tdmout_start` from a core-1 task; per 64-frame block `bringup_tone_fill(CONFIG_XOVER_BRINGUP_MAX_DBFS, CONFIG_XOVER_BRINGUP_MAX_DBFS, ...)` into six int32 channels, pack with `tdm_pack_4slot/2slot`, write both lanes. No engine, no protection (bring-up only, S3 cap enforced by `bringup_tone_fill` and the existing `_Static_assert` in `main.c`).
- CI: add mode `tone` to the `target-build` matrix in `.github/workflows/ci.yml` (`CONFIG_XOVER_BRINGUP_MODE_TONE=y`).
- **Rules:** S3, S2, C3, V1, V2.

## V1-28 BENCH-CHAIN: on-target timing of the worst-case block
- **Wave 5, Sonnet, depends on V1-17. Branch `task/V1-28-bench-chain`. Est. 150 LOC.** Human runs it (H-BENCH).
- **Read only:** `tools/biquad-bench/main/` file list and its main source (structure template); `docs/bench/biquad-throughput.md` (report format); `dspchain.h`, `dspprot.h`, `dspfeed.h`.
- **Create:** `tools/chain-bench/` (ESP-IDF project like `biquad-bench`, `EXTRA_COMPONENT_DIRS` to the firmware components) and `docs/bench/chain-timing.md` (template with empty result table). Workload: 6 outputs x 16 PEQ (96 sections), 2 pre filters per input... capped at 96 total: use 6 x 15 + 6 pre = 96; protection 6 slots, 4 weighting, 2 thermal; Wi-Fi off and on (connect with Kconfig creds, never committed). Measure `esp_cpu_get_cycle_count()` around `dspfeed_process_block` for 10000 blocks: min, p50, p99, max cycles and microseconds (240 MHz), stack high-water of the task, free internal heap. Print one table; the human pastes it into `docs/bench/chain-timing.md` and `docs/design.md` section 8.
- CI: build-only job entry like `biquad-bench` in `firmware-binaries.yml`.
- **Rules:** R5, C6, V1, V2, X2.

## V1-29 DOCS-V1: user guide and final api.md pass
- **Wave 5, Haiku, depends on V1-22 to V1-25. Branch `task/V1-29-docs-v1`.**
- **Create:** `docs/user-guide.md`: first boot (USB console: `wifi set`, `token gen`, `reboot`), provisioning protection (hold button 5 s, LED fast blink, join `xover-admin-XXXX`, open `http://192.168.4.1:8080/`, upload), normal use (browse to the device IP, apply, commit), faults (power-cycle), safety (S3, ADR 0014 section 5). **Modify:** `README.md` status section, `docs/api.md` section 4 final. No new claims of verification.
- **Rules:** C7, V1, X2, C1, V4.

## V1-30 LOOPBACK-RAW: I2S internal loopback self-test (ADR 0024)
- **Wave 1 (no card dependencies), Sonnet. Branch `task/V1-30-loopback-raw`. Est. 330 LOC (90 pure checker, 160 run mode, 40 tdmout, 40 tool).** CODEOWNERS paths: `tdmout/`, `.github/`, `docs/api.md` (S6 satisfied by the checker tests below plus the unchanged non-loopback tdmout path).
- **Read only:** `docs/adr/0024-loopback-self-test-and-agent-label.md` (whole); `tdmout.h` (whole); `tdmout.c` `tdmout_init` (grep `esp_err_t tdmout_init`, about 100 lines), `tdmout_start`, `tdmout_stop`, `tdmout_release_handles`, `tdmout_lane1_rx_read`; `main/main.c` (the `#if defined(CONFIG_XOVER_BRINGUP_MODE_...)` chain); `main/Kconfig.projbuild` (choice block and `XOVER_LANEOFFSET_*` as a template); `main/CMakeLists.txt`; `main/bringup_laneoffset.h` (header style); `.github/workflows/ci.yml` (`target-build` matrix, lines about 84-115); `firmware/local_target_build.bat` is untracked, ignore it.

**1. Pure checker (host tested).** Create `firmware/main/loopback_check.h` and `loopback_check.c` (no ESP-IDF includes):
```c
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define LB_SLOT_SHIFT 22U
#define LB_FRAME_MASK 0x003FFFFFU   /* 22-bit frame counter, wraps every 87.4 s */
#define LB_TAG_MASK   0x7U
/* Pattern word for output slot 0..5 at frame counter f: ((slot + 1) << 22) | (f & mask). */
int32_t lb_pattern(uint32_t slot, uint32_t frame);
typedef struct {
    uint32_t first_slot;   /* 0 for lane 0, 4 for lane 1 */
    uint32_t slots;        /* 4 for lane 0, 2 for lane 1 */
    bool synced;
    uint32_t pos;          /* slot position inside the frame, 0..slots-1 */
    uint32_t expect_frame;
    uint32_t frames;       /* complete frames checked after sync */
    uint32_t bad;          /* words that are not the expected pattern */
    uint32_t gaps;         /* frame counter jumps (dropped or repeated frames) */
    uint32_t skipped;      /* words discarded before sync */
    uint32_t words;        /* words seen after sync */
    uint32_t first_bad_index; /* value of `words` at the first bad word, UINT32_MAX if none */
    int32_t first_bad_got;
    int32_t first_bad_want;
} lb_check_t;
void lb_check_init(lb_check_t *c, uint32_t first_slot, uint32_t slots);
void lb_check_words(lb_check_t *c, const int32_t *w, size_t n);
```
Algorithm of `lb_check_words`, per word `x`:
- Not synced: if `((uint32_t)x >> 22) & 7 == first_slot + 1`, set `synced = true`, `pos = 0`, `expect_frame = (uint32_t)x & LB_FRAME_MASK`, and fall through to check this word. Otherwise `skipped++` and continue.
- Synced: `words++`. `want = lb_pattern(first_slot + pos, expect_frame)`.
  - If `x == want`, it is good.
  - Else, if `pos == 0` and x's tag is `first_slot + 1`, it is a gap: `gaps++`, `expect_frame = x & mask`, and the word counts as good.
  - Else it is bad: `bad++`. On the first bad word, record `first_bad_index = words - 1`, `first_bad_got = x` and `first_bad_want = want`.
- Then `pos++`. When `pos == slots`, set `pos = 0`, `frames++` and `expect_frame = (expect_frame + 1) & mask`.

No allocation, no logging, no double.

**Host test** `host/tests/test_loopback_check.c`, added to `host/CMakeLists.txt` (library `loopback_check`). Expected values:

| Case | Expected |
|---|---|
| `lb_pattern(0, 0)` | 4194304 |
| `lb_pattern(5, 0x3FFFFF)` | 29360127 |
| `lb_pattern(0, 0x400000)` | 4194304 (wraps) |
| largest value over all slots 0..5 and frames | 29360127, which is < 67,000,000 (-30 dBFS of 2^31 is 67,906,000) |
| lane 0: 3 zero words, then frames 10..13 (16 words) | synced, frames 4, bad 0, gaps 0, skipped 3, words 16 |
| lane 0: stream starts at the slot 2 word of frame 9, then frames 10..11 | skipped 2, frames 2, bad 0 |
| lane 0: frames 10, 11, 13 | gaps 1, bad 0, frames 3 |
| lane 0: frames 10..12, word 5 XOR 1 | bad 1, first_bad_index 5, first_bad_got = pattern ^ 1, first_bad_want = `lb_pattern(1, 11)` |
| lane 1 (first_slot 4, slots 2): frames 0x3FFFFE, 0x3FFFFF, 0, 1 | gaps 0, frames 4 |
| lane 1: words fed one at a time give the same result as one call | same struct fields |

**2. tdmout loopback (target only).**
- In `tdmout.c`, under `#if defined(CONFIG_XOVER_BRINGUP_MODE_LOOPBACK)`:
  - Lane 0 is allocated with `i2s_new_channel(&chan_cfg0, &s_tx_chan[0], &s_rx_chan0)`.
  - `tdm_cfg.gpio_cfg.din = XOVER_PIN_I2S_DOUT`.
  - `s_rx_chan0` is initialised with the same `tdm_cfg`.
  - Lane 1 uses `std_cfg.gpio_cfg.din = XOVER_PIN_I2S1_DOUT`, and `rx_cfg = std_cfg` (din equals dout, so no PCM1808).
- `tdmout_start` enables `s_rx_chan0` after both TX channels; stop, deinit and release handle it.
- Non-loopback builds compile exactly as before.
- Add `tdmout_lane0_rx_read` to `tdmout.h`, with the same contract and argument checks as `tdmout_lane1_rx_read`. It returns `ESP_ERR_NOT_SUPPORTED` (define it as 0x106 if the host shim lacks it) when not a loopback build.
- Document it in `docs/api.md` next to `tdmout_lane1_rx_read`, citing ADR 0024.

**3. Run mode.** Kconfig choice `XOVER_BRINGUP_MODE_LOOPBACK` ("LOOPBACK: I2S internal loopback self-test, DAC mute held low"). Add `XOVER_LOOPBACK_RUN_S` (int, range 5..600, default 60). Create `firmware/main/bringup_loopback.c/.h` with `void bringup_loopback_run(void);`, which never returns. Call it from `main.c` in a new `#elif` like LANEOFFSET, after the mute pin is driven low.
- **Writer:** a task pinned to core 1, priority 20, stack 6144.
  - Run `tdmout_init` and `tdmout_start`.
  - Then loop on 64-frame blocks: fill static `int32_t l0[64*4]` and `l1[64*2]` with `lb_pattern(slot, n)` for frame counter n (slots 0..3 on lane 0, 4..5 on lane 1).
  - `tdmout_write` lane 0, then lane 1, each with timeout 20 ms; count non-OK returns in `write_err`.
  - Stop when the run flag clears.
- **Readers:** two tasks pinned to core 0, priority 10, stack 4096.
  - Each calls `tdmout_laneN_rx_read` into a static 256-word buffer with timeout 50 ms.
  - It feeds `lb_check_words`, using bytes_read even on ESP_ERR_TIMEOUT.
  - It records `esp_timer_get_time()` at sync and at the last frame.
- **Main flow:** after `CONFIG_XOVER_LOOPBACK_RUN_S` seconds, clear the run flag. Wait 200 ms, then `tdmout_stop`, `tdmout_deinit`. Compute `rate_hz = frames * 1e6 / (t_last - t_sync)` (float, core 0, not RT). Log exactly:
  - `LOOPBACK lane0 frames=%lu bad=%lu gaps=%lu skipped=%lu rate_hz=%.2f`
  - the same line for `lane1`
  - `LOOPBACK write_err=%lu`
  - then `LOOPBACK RESULT PASS`, or `LOOPBACK RESULT FAIL <first failed rule>`. For lane0 also log `first_bad_index`, `first_bad_got` and `first_bad_want` in hex when bad > 0.
- **PASS rules,** each lane:
  - bad == 0;
  - gaps == 0;
  - frames >= 0.99 * 48000 * (RUN_S - 1);
  - 47976 <= rate_hz <= 48024;
  - and write_err == 0.
- After the result, repeat the result line every 10 s forever. The mute pin stays LOW throughout. Log "outputs muted (S2), DACs not driven" at start.

**4. HIL tool.** `tools/hil_loopback.py`, run from the ESP-IDF 5.5.6 environment (pyserial is available there).
- **Arguments:** `--port COMn` (required), `--run-s 60`, `--log PATH` (default `docs/bringup-logs/loopback-<YYYYMMDD-HHMM>.txt`).
- **Build:** `idf.py -B build/loopback -DIDF_TARGET=esp32s3 -DSDKCONFIG=build/loopback/sdkconfig "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;build/loopback/mode.defaults" build flash`, from `firmware/`, with `mode.defaults` holding `CONFIG_XOVER_BRINGUP_MODE_LOOPBACK=y` and the run time.
- **Capture:** open the port at 115200 and capture until a `LOOPBACK RESULT` line, or until run-s + 60 s.
- **Output:** write the full log and print the three summary lines.
- **Exit code:** 0 on PASS, 1 on FAIL, 2 on timeout or tool error.
- It never prints Wi-Fi credentials or tokens (X2).
- Create an empty `docs/bringup-logs/.gitkeep`.

**5. CI.** Add mode `loopback` to the `target-build` matrix with `overrides="CONFIG_XOVER_BRINGUP_MODE_LOOPBACK=y"`.

- **Evidence:** host test failing first, then passing; check.py; CI target-build (loopback) green. The board run is not part of this card. The dispatcher runs `tools/hil_loopback.py` when the board is connected and records the result with the ADR 0024 label.
- **Rules:** S2, S3 (pattern peak -36.1 dBFS), S6, C2, C5 (ADR 0024 exists), R2 (flags are atomics or volatile bools set by one writer), V1, X2.

## V1-31 LOOPBACK-DSP: DSP chain through the loopback (outline, refined when V1-17 merges)
- **Wave 4, Sonnet, depends on V1-17, V1-30. Branch `task/V1-31-loopback-dsp`.** The dispatcher expands this outline into a full card (exact config, tones and expected levels) once `dsptask.h` is merged, because the feed path it drives does not exist yet.
- **Scope:**
  - A LOOPBACK-DSP run mode that feeds a generated tone through `dspfeed_process_block` and `dsptask` (not raw patterns) into the loopback.
  - A validated example config: `configs/examples/2way_stereo.json` or the fixture V1-12 names.
  - The DAC mute pin stays low.
  - The tone is at most -30 dBFS (S3).
- **Measurements:** per output, RMS level at 3 test frequencies (100 Hz, 1 kHz, 5 kHz), compared with `xocfg_response_json` / `dspprot_static_bound_db` from the host model within 0.5 dB.
- **Behaviour checks:**
  - ramp-up >= 20 ms and ramp-down >= 5 ms, measured from the received samples;
  - a NaN injected into the chain gives muted output and `fault_count` +1;
  - no underrun over 60 s.
- **Result lines:** `LOOPBACK-DSP ... RESULT PASS|FAIL`, captured by `tools/hil_loopback.py --mode dsp`.
- **Rules:** S2, S3, S7, R6, C2, V1 (ADR 0024 label).

---

## Human cards (agents prepare templates only; results are written by the maintainer)

| Id | Action | Where the result goes | Unblocks |
|---|---|---|---|
| H-ADR | Accept or veto ADRs 0015, 0016, 0017, 0019, 0021, 0023 | ADR status line | formal status |
| H-Q14 | Cite SLAS763C Table 83 AFMT code for I2S; Reg 0x29 for DAC2 | `docs/hw-verification-notes.md`, answer in `docs/questions.md` Q14 | V1-18 `init_dac2 = true` (follow-up micro-card V1-18b: add `pcm5122_ctl_init_i2s`, test-first) |
| H-Q19 | Button pressed level, LED on level | `board_config.h` + Q19 | adminwin hardware |
| H-Q20 | Confirm connect timeout 120 s, channel 1 | Kconfig defaults + Q20 | - |
| H-Q15 | Module pin numbers, lane 1 TRM signals | `docs/hw-pinmap.md` + Q15 | docs |
| H-STRAPS | PCM1808 MD1/MD0/FMT low checked | `docs/bringup-log.md` | aux input |
| H-BRINGUP | PINWALK, I2CSCAN, LANEOFFSET runs | `docs/bringup-log.md`, `docs/bench/` | first audio |
| H-BENCH | Run V1-28 binary | `docs/bench/chain-timing.md`, design.md section 8 | R5 budgets |
| H-PROT-DATA | Designer protection block for the real drivers | admin-window upload; never committed to the repo unless synthetic | real speakers |
| H-LISTEN | V1-27 tone (S3, speakers off), then product mode with real protection | `docs/bringup-log.md` | v1 release |
