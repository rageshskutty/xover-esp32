#ifndef XOPROV_H
#define XOPROV_H

/*
 * BLE-PROV (ADR 0027, V2-02): provisioning boot mode glue. Target only, core 0.
 * In this mode outputs stay muted (the mute pin is left low by app_main, S2), no audio pipeline,
 * no DSP engine and no HTTP server run. Only the station SSID and password can be written.
 * Runtime behaviour is UNVERIFIED.
 */
#include <stdbool.h>
#include "esp_err.h"
#include "xoprov_logic.h"

/* Boot step 1 (NVS must be initialised): reads and clears the one-shot flag. True only when the
 * flag was set and was cleared successfully; the caller then calls xoprov_run(). */
bool xoprov_boot_take(void);

/* Sets the one-shot flag (NVS namespace xover_sec). Callers are the physical gesture and the
 * console command `prov start`; nothing reachable over the network may call it. The caller reboots. */
esp_err_t xoprov_request(void);

/* Loads the per-device proof of possession from NVS namespace xover_sec, generating and storing it
 * on first use. out holds XOPROV_POP_CAP bytes. Callers must never log it (X2). */
esp_err_t xoprov_pop_get(char out[XOPROV_POP_CAP]);

/* Runs provisioning mode: BLE advertising, security 2, 180 s timeout, then reboot into normal mode.
 * Never returns. */
void xoprov_run(void);

#endif /* XOPROV_H */
