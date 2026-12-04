#pragma once
/*
 * V2-12 WIFI-WEB (ADR 0033): pure request check for PUT /api/wifi, the station Wi-Fi setup form on the
 * user AP page. No ESP-IDF include, no logging, no allocation outside cJSON parsing. The caller stores
 * the credentials only after xoweb_wifi_parse returned XOWEB_WIFI_OK and the setup code matched.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define XOWEB_WIFI_BODY_MAX  512U /* request body cap (X3; ADR 0033 explains the 64-byte password) */
#define XOWEB_WIFI_SSID_MAX  32U
#define XOWEB_WIFI_PASS_MIN  8U   /* a non-empty password; empty means an open network */
#define XOWEB_WIFI_PASS_MAX  64U
#define XOWEB_WIFI_CODE_LEN  10U  /* the device setup code, the BLE proof of possession (ADR 0027) */
#define XOWEB_WIFI_FAIL_MAX  5U   /* wrong codes accepted before the route refuses until reboot */

typedef enum { XOWEB_WIFI_OK = 0, XOWEB_WIFI_E_SCHEMA } xoweb_wifi_err_t;

typedef struct {
    char ssid[XOWEB_WIFI_SSID_MAX + 1U];
    char pass[XOWEB_WIFI_PASS_MAX + 1U];
    char code[XOWEB_WIFI_CODE_LEN + 1U];
} xoweb_wifi_req_t;

/* body: NUL-terminated JSON object with exactly the string keys "ssid" (1..32 bytes), "pass" (empty or
 * 8..64 bytes) and "code" (10 characters); lengths after JSON unescaping, no embedded NUL. Any other
 * shape -> XOWEB_WIFI_E_SCHEMA and *out is wiped. */
xoweb_wifi_err_t xoweb_wifi_parse(const char *body, xoweb_wifi_req_t *out);
/* V2-13 (ADR 0034): the PUT /api/setup body of the open setup network. Same rules, but exactly the two
 * keys "ssid" and "pass" (no setup code); out->code stays empty. */
xoweb_wifi_err_t xoweb_wifi_parse_setup(const char *body, xoweb_wifi_req_t *out);
/* Constant-time compare of two XOWEB_WIFI_CODE_LEN-character codes. NULL or a wrong length -> false. */
bool xoweb_wifi_code_eq(const char *given, const char *expected);
/* True once fails reached XOWEB_WIFI_FAIL_MAX: the route then refuses every request until reboot. */
bool xoweb_wifi_locked(uint32_t fails);
/* Overwrites every field with zeros (the password must not stay on the stack). */
void xoweb_wifi_req_wipe(xoweb_wifi_req_t *r);
