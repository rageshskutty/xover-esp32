#ifndef XOPROV_LOGIC_H
#define XOPROV_LOGIC_H

/*
 * BLE-PROV (ADR 0027, V2-02): pure decisions for the provisioning boot mode.
 * No allocation, no logging, no ESP-IDF types. The glue is xoprov_idf.c.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define XOPROV_TIMEOUT_MS   180000U  /* ADR 0027 decision 2 */
#define XOPROV_FLAG_SET     1U       /* the only value that requests provisioning */
#define XOPROV_POP_LEN      10U      /* characters, alphabet of 32 symbols (50 bits) */
#define XOPROV_POP_CAP      (XOPROV_POP_LEN + 1U)
#define XOPROV_NAME_CAP     16U      /* "xover-prov-XXXX" + NUL */
#define XOPROV_SSID_MAX     32U
#define XOPROV_PASS_MAX     64U
#define XOPROV_PASS_MIN_SET 8U       /* a non-empty password is at least 8 characters */

typedef enum {
    XOPROV_BOOT_NORMAL = 0,
    XOPROV_BOOT_PROVISION
} xoprov_boot_t;

/* Boot flag decision. have: the flag key exists; value: its content.
 * Provisioning only for value XOPROV_FLAG_SET. *clear is true whenever the key exists
 * (single use: even a junk value is erased and ignored). A NULL clear gives NORMAL. */
xoprov_boot_t xoprov_boot_decide(bool have, uint8_t value, bool *clear);

/* True once timeout_ms has elapsed since start_ms. Wrap-safe for uint32 milliseconds. */
bool xoprov_timed_out(uint32_t start_ms, uint32_t now_ms, uint32_t timeout_ms);

/* Maps XOPROV_POP_LEN random bytes to the PoP string (alphabet without I, L, O, U). */
void xoprov_pop_from_random(const uint8_t rnd[XOPROV_POP_LEN], char out[XOPROV_POP_CAP]);

/* Exactly XOPROV_POP_LEN characters from the PoP alphabet. NULL is invalid. */
bool xoprov_pop_valid(const char *s);

/* Keeps a valid stored PoP (*generated=false) or builds one from rnd (*generated=true).
 * stored may be NULL. out is always a valid PoP afterwards. */
void xoprov_pop_resolve(const char *stored, const uint8_t rnd[XOPROV_POP_LEN],
                        char out[XOPROV_POP_CAP], bool *generated);

/* "xover-prov-XXXX" from the last two bytes of the BT MAC (upper-case hex). */
void xoprov_name(const uint8_t mac[6], char out[XOPROV_NAME_CAP]);

/* Credential check before xosec_nvs_wifi_set: ssid 1..32 bytes without NUL, password empty or
 * 8..64 bytes without NUL. Lengths are those received, not NUL-terminated. */
bool xoprov_creds_valid(const uint8_t *ssid, size_t ssid_len, const uint8_t *pass, size_t pass_len);

#endif /* XOPROV_LOGIC_H */
