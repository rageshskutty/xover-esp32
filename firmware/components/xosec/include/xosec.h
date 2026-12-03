/*
 * xosec (ADR 0023 D9): upload token hex format and bearer check. Pure C, no
 * ESP-IDF include; the NVS backend is xosec_nvs.c (V1-15).
 */
#ifndef XOSEC_H
#define XOSEC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define XOSEC_TOKEN_BYTES 32U
#define XOSEC_TOKEN_HEX   64U
#define XOSEC_BEARER_PREFIX "Bearer "

typedef enum { XOSEC_OK = 0, XOSEC_E_PARAM, XOSEC_E_FORMAT, XOSEC_E_NOTOKEN, XOSEC_E_AUTH } xosec_err_t;

/* Exactly 64 chars [0-9a-fA-F] -> 32 bytes. Anything else E_FORMAT, out zeroed. */
xosec_err_t xosec_hex_to_token(const char *hex, size_t len, uint8_t out[XOSEC_TOKEN_BYTES]);

/* Lower-case hex, NUL terminated (65 bytes). */
void xosec_token_to_hex(const uint8_t tok[XOSEC_TOKEN_BYTES], char out[XOSEC_TOKEN_HEX + 1U]);

/* have_token false -> E_NOTOKEN. header must be exactly "Bearer " + 64 hex (len 71), else E_AUTH.
 * Compare with adminwin_secret_equal. Match -> OK, else E_AUTH. NULL header -> E_AUTH. */
xosec_err_t xosec_check_bearer(const uint8_t stored[XOSEC_TOKEN_BYTES], bool have_token,
                               const char *header, size_t len);

const char *xosec_err_str(xosec_err_t e); /* "OK","E_PARAM","E_FORMAT","E_NOTOKEN","E_AUTH" */

#endif /* XOSEC_H */
