#ifndef ADMINWIN_IDF_H
#define ADMINWIN_IDF_H

/*
 * ESP-IDF glue for the admin window (ADR 0014 P3, ADR 0022). Runs one task on
 * core 0 that polls the admin button, drives the admin LED, starts and stops
 * the hidden-SSID admin access point and its HTTP server, and feeds the pure
 * state machine in admin_window.h. Behaviour on hardware is UNVERIFIED.
 */

#include <stdbool.h>

#include "esp_err.h"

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

#endif /* ADMINWIN_IDF_H */
