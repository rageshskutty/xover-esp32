#ifndef ADMINWIN_IDF_H
#define ADMINWIN_IDF_H

/*
 * ESP-IDF glue for the admin window (ADR 0014 P3, ADR 0022). Runs one task on
 * core 0 that polls the admin button, drives the admin LED, starts and stops
 * the hidden-SSID admin access point and its HTTP server, and feeds the pure
 * state machine in admin_window.h. Behaviour on hardware is UNVERIFIED.
 */

#include <stdbool.h>

#include <stddef.h>

#include "esp_err.h"
#include "esp_http_server.h"

#define ADMINWIN_IDF_HTTP_PORT 8080U /* admin HTTP server port, on the AP address only */

/* Starts the glue task. Call once, after boot has finished (the call itself
 * marks boot finished for the button rule of ADR 0014 P3). */
esp_err_t adminwin_idf_start(void);

/* True while the window is open (outputs must stay muted, S4), and before
 * adminwin_idf_start has run its first poll (fail closed). Any task. */
bool adminwin_idf_mute_required(void);

/* True while the window is open. Any task. */
bool adminwin_idf_window_open(void);

/* Event entry points for other core-0 tasks (USB serial console T43, the
 * admin HTTP routes CTRL-API). They queue an event for the glue task and
 * return ESP_ERR_TIMEOUT if the queue is full, ESP_ERR_INVALID_STATE before
 * adminwin_idf_start. */
esp_err_t adminwin_idf_serial_arm(void);
esp_err_t adminwin_idf_report_auth_fail(void);
esp_err_t adminwin_idf_report_commit(void);

/* Admin HTTP routes (the handlers live in xoweb because they call xoapp, which
 * requires this component). Call before the window can open; the array must
 * stay valid and holds at most ADMINWIN_IDF_MAX_ROUTES entries. The admin
 * server runs them on a 32 KB task (validate and build need about 21 KB). */
#define ADMINWIN_IDF_MAX_ROUTES 4U
esp_err_t adminwin_idf_set_routes(const httpd_uri_t *routes, size_t n);

/* For route handlers: true only for a request from a client of the admin AP,
 * received on the AP interface. Callers answer anything else like an unknown path. */
bool adminwin_idf_request_from_ap(httpd_req_t *req);

/* For route handlers: window open and no failed authentication in the last
 * ADMINWIN_AUTH_RETRY_MS (ADR 0014 P3, one failed attempt per second). */
bool adminwin_idf_auth_allowed(void);

#endif /* ADMINWIN_IDF_H */
