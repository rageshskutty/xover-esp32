#pragma once
/* Main HTTP server (port 80), ADR 0023 D8. Station clients get the station routes; user AP clients get
 * only the user AP routes (ADR 0028 decision 4, amended); admin AP clients get nothing. Target only, core 0. */
#include "esp_err.h"

/* Starts the server once; calling it again after success returns ESP_OK. */
esp_err_t xoweb_start(void);

/* Registers the admin window routes with adminwin (ADR 0023 D7). Call once at boot, before
 * adminwin_idf_start, so the window works without station Wi-Fi (D10). Also creates the shared
 * document buffer lock. */
esp_err_t xoweb_admin_register(void);
