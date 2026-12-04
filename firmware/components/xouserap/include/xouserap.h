#ifndef XOUSERAP_H
#define XOUSERAP_H

/*
 * User access point (ADR 0028 decision 4, V2-06). Core 0 only. WPA2-PSK, SSID xover-XXXX. Its clients
 * are served by the main xoweb server on port 80 with the user AP route table only (never admin
 * routes). The passphrase lives in NVS namespace xover_sec and is never logged (X2). Behaviour on
 * hardware is UNVERIFIED.
 */
#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"

#define XOUSERAP_SHOW_CAP    128U

/* True while the user AP is up (false while the admin window owns the soft-AP). Any task. */
bool xouserap_is_up(void);

/* Loads or generates the passphrase, registers the hand-over hooks with adminwin and starts the AP if
 * it is enabled. Call once at boot, before adminwin_idf_start. */
esp_err_t xouserap_start(void);

esp_err_t xouserap_set_pass(const char *pass);   /* 8..63 printable ASCII, else ESP_ERR_INVALID_ARG; restarts the AP */
esp_err_t xouserap_set_enabled(bool on);         /* persisted */
/* One console line: ssid, passphrase and on/off. The only place the passphrase leaves this component. */
void xouserap_show(char *out, size_t cap);

/* Setup network `xover-connect` (ADR 0034, V2-13). It replaces the user AP while it is up; its port 80
 * clients get the setup table only. */
bool xouserap_portal_up(void);                       /* any task */
esp_err_t xouserap_portal_request(void);             /* button or console: open it (or restart its 5 min) */
void xouserap_portal_saved(void);                    /* the page stored a network: close in 3 s, then join */
/* JSON list of the networks found when it opened (portal_scan_json); 0 if cap is too small. Any task. */
size_t xouserap_portal_scan_json(char *out, size_t cap);

#endif /* XOUSERAP_H */
