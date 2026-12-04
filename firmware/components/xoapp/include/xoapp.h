#ifndef XOAPP_H
#define XOAPP_H

/*
 * Product application layer (ADR 0023 D4-D7, D11; HLD 3.2-3.4). Target only, core 0.
 * Every entry point except xoapp_run may be called from any core-0 task; one
 * transaction runs at a time (E_BUSY otherwise). Runtime behaviour is UNVERIFIED.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "xocfg.h"

#define XOAPP_DOC_MAX 32768U   /* largest configuration document, ADR 0023 D5 */

void xoapp_run(void);                       /* boot sequence HLD 3.2 in the app task; returns once it is started */
xo_err_t xoapp_apply(const char *json, size_t len);             /* D6 apply; blocks up to 1 s */
xo_err_t xoapp_commit(uint32_t *seq);                           /* D6 commit */
xo_err_t xoapp_admin_commit(const char *json, size_t len);      /* D7, only while the window is open */
bool xoapp_peak_warn(void);                                     /* ADR 0017: last accepted apply or admin commit has a peak above +18 dB */
size_t xoapp_status_json(char *out, size_t cap);                /* D11 keys exactly, returns length */
size_t xoapp_active_config(char *out, size_t cap);              /* 0 if none */
size_t xoapp_response_json(const char *id, char *out, size_t cap); /* V1-26, 0 if no active config or id unknown */
xo_err_t xoapp_check_token(const char *auth_header, size_t len); /* xosec_check_bearer + 1/s limit */
xo_err_t xoapp_check_admin_token(const char *auth_header, size_t len); /* same check, no limiter (admin window has its own) */
xo_err_t xoapp_src_apply(const char *name);                     /* V2-05: `src` of /api/user; E_RANGE if unknown or unavailable */
xo_err_t xoapp_user_apply(const char *json, size_t len);        /* V2-06: PUT /api/user body; E_BUSY over 4 per second; nothing changes on error */
size_t xoapp_user_json(char *out, size_t cap);                  /* V2-06: GET /api/user body, 0 on error */
void xoapp_reload_token(void);                                  /* strong definition of V1-20's weak symbol */

#endif /* XOAPP_H */
