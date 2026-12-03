#ifndef XOUSERAP_H
#define XOUSERAP_H

/*
 * User access point (ADR 0028 decision 4, V2-06). Core 0 only. WPA2-PSK, SSID xover-XXXX, a small
 * HTTP server with the routes given by xoweb (never admin routes). The passphrase lives in NVS
 * namespace xover_sec and is never logged (X2). Behaviour on hardware is UNVERIFIED.
 */
#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"
#include "esp_http_server.h"

#define XOUSERAP_HTTP_PORT   8081U   /* port 80 belongs to the station server */
#define XOUSERAP_MAX_ROUTES  2U
#define XOUSERAP_SHOW_CAP    128U

/* Routes of the user AP server (xoweb handlers). Call before xouserap_start; the array must stay valid. */
esp_err_t xouserap_set_routes(const httpd_uri_t *routes, size_t n);

/* Loads or generates the passphrase, registers the hand-over hooks with adminwin and starts the AP if
 * it is enabled. Call once at boot, before adminwin_idf_start. */
esp_err_t xouserap_start(void);

esp_err_t xouserap_set_pass(const char *pass);   /* 8..63 printable ASCII, else ESP_ERR_INVALID_ARG; restarts the AP */
esp_err_t xouserap_set_enabled(bool on);         /* persisted */
/* One console line: ssid, passphrase and on/off. The only place the passphrase leaves this component. */
void xouserap_show(char *out, size_t cap);

#endif /* XOUSERAP_H */
