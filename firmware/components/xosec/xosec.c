#include "xosec.h"

#include "admin_window.h"

#include <string.h>

#define XOSEC_PREFIX_LEN (sizeof(XOSEC_BEARER_PREFIX) - 1U)
#define XOSEC_BEARER_LEN (XOSEC_PREFIX_LEN + XOSEC_TOKEN_HEX)
#define XOSEC_NIBBLE_BITS 4U
#define XOSEC_NIBBLE_MASK 0x0FU

static bool hex_nibble(char c, uint8_t *nib)
{
    bool ok = true;
    if ((c >= '0') && (c <= '9')) {
        *nib = (uint8_t)(c - '0');
    } else if ((c >= 'a') && (c <= 'f')) {
        *nib = (uint8_t)(c - 'a' + 10);
    } else if ((c >= 'A') && (c <= 'F')) {
        *nib = (uint8_t)(c - 'A' + 10);
    } else {
        ok = false;
    }
    return ok;
}

xosec_err_t xosec_hex_to_token(const char *hex, size_t len, uint8_t out[XOSEC_TOKEN_BYTES])
{
    xosec_err_t err = XOSEC_OK;
    if ((out == NULL) || (hex == NULL)) {
        err = XOSEC_E_PARAM;
    } else {
        (void)memset(out, 0, XOSEC_TOKEN_BYTES);
        if (len != XOSEC_TOKEN_HEX) {
            err = XOSEC_E_FORMAT;
        } else {
            for (size_t i = 0U; (i < XOSEC_TOKEN_BYTES) && (err == XOSEC_OK); i++) {
                uint8_t hi = 0U;
                uint8_t lo = 0U;
                if (!hex_nibble(hex[2U * i], &hi) || !hex_nibble(hex[(2U * i) + 1U], &lo)) {
                    err = XOSEC_E_FORMAT;
                } else {
                    out[i] = (uint8_t)((hi << XOSEC_NIBBLE_BITS) | lo);
                }
            }
        }
        if (err != XOSEC_OK) {
            (void)memset(out, 0, XOSEC_TOKEN_BYTES);
        }
    }
    return err;
}

void xosec_token_to_hex(const uint8_t tok[XOSEC_TOKEN_BYTES], char out[XOSEC_TOKEN_HEX + 1U])
{
    static const char digits[] = "0123456789abcdef";
    if ((tok != NULL) && (out != NULL)) {
        for (size_t i = 0U; i < XOSEC_TOKEN_BYTES; i++) {
            out[2U * i] = digits[(size_t)(tok[i] >> XOSEC_NIBBLE_BITS)];
            out[(2U * i) + 1U] = digits[(size_t)(tok[i] & XOSEC_NIBBLE_MASK)];
        }
        out[XOSEC_TOKEN_HEX] = '\0';
    }
}

xosec_err_t xosec_check_bearer(const uint8_t stored[XOSEC_TOKEN_BYTES], bool have_token,
                               const char *header, size_t len)
{
    xosec_err_t err = XOSEC_E_AUTH;
    uint8_t provided[XOSEC_TOKEN_BYTES];

    if (!have_token) {
        err = XOSEC_E_NOTOKEN;
    } else if ((stored == NULL) || (header == NULL) || (len != XOSEC_BEARER_LEN)) {
        err = XOSEC_E_AUTH;
    } else if (memcmp(header, XOSEC_BEARER_PREFIX, XOSEC_PREFIX_LEN) != 0) {
        err = XOSEC_E_AUTH;
    } else if (xosec_hex_to_token(&header[XOSEC_PREFIX_LEN], XOSEC_TOKEN_HEX, provided) != XOSEC_OK) {
        err = XOSEC_E_AUTH;
    } else if (adminwin_secret_equal(stored, XOSEC_TOKEN_BYTES, provided, XOSEC_TOKEN_BYTES,
                                     XOSEC_TOKEN_BYTES) == 1) {
        err = XOSEC_OK;
    } else {
        err = XOSEC_E_AUTH;
    }
    return err;
}

const char *xosec_err_str(xosec_err_t e)
{
    const char *s = "UNKNOWN";
    switch (e) {
    case XOSEC_OK:
        s = "OK";
        break;
    case XOSEC_E_PARAM:
        s = "E_PARAM";
        break;
    case XOSEC_E_FORMAT:
        s = "E_FORMAT";
        break;
    case XOSEC_E_NOTOKEN:
        s = "E_NOTOKEN";
        break;
    case XOSEC_E_AUTH:
        s = "E_AUTH";
        break;
    default:
        break;
    }
    return s;
}
