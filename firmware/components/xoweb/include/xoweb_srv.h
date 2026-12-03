#pragma once
/* Main HTTP server (port 80, station interface only), ADR 0023 D8. Target only, core 0. */
#include "esp_err.h"

/* Starts the server once; calling it again after success returns ESP_OK. */
esp_err_t xoweb_start(void);

/* Registers the admin window routes with adminwin (ADR 0023 D7). Call once at boot, before
 * adminwin_idf_start, so the window works without station Wi-Fi (D10). Also creates the shared
 * document buffer lock. */
esp_err_t xoweb_admin_register(void);

/* Registers the user AP server routes with xouserap (ADR 0028 decision 4, V2-06). Call once at boot, before
 * xouserap_start. Only the user AP route table is served there; admin and config routes never are. */
esp_err_t xoweb_user_register(void);
