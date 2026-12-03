#ifndef XOCONS_H
#define XOCONS_H

/*
 * USB Serial/JTAG console (ADR 0023 D10). Replies go to the console, never to
 * ESP_LOG. Passwords and tokens are never echoed or logged (X2). Target only,
 * behaviour on hardware is UNVERIFIED.
 */

#include <stddef.h>

#include "esp_err.h"

typedef void (*xocons_status_fn)(char *out, size_t cap); /* app fills a one-line status */

/* Installs the USB Serial/JTAG driver (rx/tx buffers 512) and starts task "xo_cons" on core 0, prio 3, stack 4096. */
esp_err_t xocons_start(xocons_status_fn status);

#endif /* XOCONS_H */
