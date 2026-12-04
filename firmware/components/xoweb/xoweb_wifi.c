/* V2-12 WIFI-WEB (ADR 0033): pure check of the PUT /api/wifi body. */
#include "xoweb_wifi.h"

#include <string.h>

#include "cJSON.h"

#define KEY_COUNT       3
#define KEY_COUNT_SETUP 2

/* Copies a JSON string member of 1..max (or 0 if allow_empty) bytes into out; false on any other shape. */
static bool take_str(const cJSON *obj, const char *key, char *out, size_t max, size_t min_set, bool allow_empty)
{
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!cJSON_IsString(it) || it->valuestring == NULL) {
        return false;
    }
    const size_t n = strlen(it->valuestring);
    if (n == 0U) {
        if (!allow_empty) {
            return false;
        }
    } else if (n < min_set || n > max) {
        return false;
    }
    (void)memcpy(out, it->valuestring, n + 1U);
    return true;
}

/* cJSON stops a string at a \u0000 escape; the raw body then holds more than the decoded length. */
static bool has_nul_escape(const char *body)
{
    return strstr(body, "\\u0000") != NULL;
}

static xoweb_wifi_err_t parse(const char *body, xoweb_wifi_req_t *out, bool with_code)
{
    if (out == NULL) {
        return XOWEB_WIFI_E_SCHEMA;
    }
    xoweb_wifi_req_wipe(out);
    if (body == NULL || has_nul_escape(body)) {
        return XOWEB_WIFI_E_SCHEMA;
    }
    cJSON *root = cJSON_Parse(body);
    bool ok = cJSON_IsObject(root) && cJSON_GetArraySize(root) == (with_code ? KEY_COUNT : KEY_COUNT_SETUP);
    /* as many members as names, and every name present, means no unknown and no duplicate key */
    ok = ok && take_str(root, "ssid", out->ssid, XOWEB_WIFI_SSID_MAX, 1U, false);
    ok = ok && take_str(root, "pass", out->pass, XOWEB_WIFI_PASS_MAX, XOWEB_WIFI_PASS_MIN, true);
    ok = ok && (!with_code || take_str(root, "code", out->code, XOWEB_WIFI_CODE_LEN, XOWEB_WIFI_CODE_LEN, false));
    if (root != NULL) {
        /* cJSON holds a copy of the password: overwrite it before the memory goes back to the heap */
        const cJSON *p = cJSON_GetObjectItemCaseSensitive(root, "pass");
        if (cJSON_IsString(p) && p->valuestring != NULL) {
            (void)memset(p->valuestring, 0, strlen(p->valuestring));
        }
        cJSON_Delete(root);
    }
    if (!ok) {
        xoweb_wifi_req_wipe(out);
        return XOWEB_WIFI_E_SCHEMA;
    }
    return XOWEB_WIFI_OK;
}

xoweb_wifi_err_t xoweb_wifi_parse(const char *body, xoweb_wifi_req_t *out)
{
    return parse(body, out, true);
}

xoweb_wifi_err_t xoweb_wifi_parse_setup(const char *body, xoweb_wifi_req_t *out)
{
    return parse(body, out, false);
}

bool xoweb_wifi_code_eq(const char *given, const char *expected)
{
    if (given == NULL || expected == NULL || strlen(expected) != XOWEB_WIFI_CODE_LEN ||
        strlen(given) != XOWEB_WIFI_CODE_LEN) {
        return false;
    }
    uint8_t diff = 0U;
    for (size_t i = 0U; i < XOWEB_WIFI_CODE_LEN; i++) {
        diff = (uint8_t)(diff | ((uint8_t)given[i] ^ (uint8_t)expected[i]));
    }
    return diff == 0U;
}

bool xoweb_wifi_locked(uint32_t fails)
{
    return fails >= XOWEB_WIFI_FAIL_MAX;
}

void xoweb_wifi_req_wipe(xoweb_wifi_req_t *r)
{
    if (r != NULL) {
        volatile uint8_t *p = (volatile uint8_t *)r;
        for (size_t i = 0U; i < sizeof *r; i++) {
            p[i] = 0U;
        }
    }
}
