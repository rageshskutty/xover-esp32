#pragma once
/* Private to xoweb: the one 32 KB document buffer shared by the main and the admin server.
 * It lives in PSRAM (ADR 0029). The two servers still take turns on one buffer instead of owning
 * one each, so the request handling stays the same. Both servers answer E_BUSY when it is taken. */
#include "esp_err.h"

#include "xoapp.h"

/* Creates the lock (idempotent; call before either server starts). */
esp_err_t xoweb_buf_init(void);
/* Non-blocking. Returns the XOAPP_DOC_MAX + 1 byte buffer, or NULL if taken or not initialised. */
char *xoweb_buf_take(void);
void xoweb_buf_give(void);
