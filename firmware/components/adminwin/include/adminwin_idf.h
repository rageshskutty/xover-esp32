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
esp_err_t adminwin_idf_report_auth_fail(void); /* if not queued the window is sealed (fail closed) */
esp_err_t adminwin_idf_report_commit(void);    /* seals the window at once, then queues the close */

/* Admin HTTP routes (the handlers live in xoweb because they call xoapp, which
 * requires this component). Call before adminwin_idf_start
 * (ESP_ERR_INVALID_STATE afterwards) so the window works without station Wi-Fi
 * (ADR 0023 D10); the array must stay valid and holds at most
 * ADMINWIN_IDF_MAX_ROUTES entries. The admin
 * server runs them on a 32 KB task (validate and build need about 21 KB). */
#define ADMINWIN_IDF_MAX_ROUTES 4U
esp_err_t adminwin_idf_set_routes(const httpd_uri_t *routes, size_t n);

/* Soft-AP hand-over with the user AP (ADR 0028 decision 4, V2-06). The ESP32-S3 has one soft-AP:
 * before_ap runs just before the admin AP starts and returns false if the user AP could not be
 * stopped (the window then closes as an AP failure, fail closed); after_ap runs after the admin AP
 * has stopped, for every close reason. Both run in the glue task and must not block for long. Call
 * before adminwin_idf_start (ESP_ERR_INVALID_STATE afterwards). NULL hooks are allowed. */
esp_err_t adminwin_idf_set_handover(bool (*before_ap)(void), void (*after_ap)(void));

/* Setup network hooks (ADR 0034, V2-13): request runs in the glue task when the button gesture asks for
 * the setup network (prov_gesture_take_portal); up() selects the LED pattern (fast blink). Call before
 * adminwin_idf_start (ESP_ERR_INVALID_STATE afterwards). NULL hooks are allowed. */
esp_err_t adminwin_idf_set_portal(void (*request)(void), bool (*up)(void));

/* For route handlers: true only for a request from a client of the admin AP,
 * received on the AP interface. Callers answer anything else like an unknown path. */
bool adminwin_idf_request_from_ap(httpd_req_t *req);

/* True while the window is open and has not been sealed by a commit
 * (adminwin_idf_report_commit seals it synchronously, S4 single use) or by an
 * authentication failure that could not be reported (fail closed). Any task. */
bool adminwin_idf_window_usable(void);

/* For route handlers: window usable and the pure adminwin_auth_allowed rule
 * holds (no failed authentication in the last ADMINWIN_AUTH_RETRY_MS, ADR 0014 P3). */
bool adminwin_idf_auth_allowed(void);

#endif /* ADMINWIN_IDF_H */
