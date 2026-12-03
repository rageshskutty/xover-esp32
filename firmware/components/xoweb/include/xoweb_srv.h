#pragma once
/* Main HTTP server (port 80, station interface only), ADR 0023 D8. Target only, core 0. */
#include "esp_err.h"

/* Starts the server once; calling it again after success returns ESP_OK. */
esp_err_t xoweb_start(void);
