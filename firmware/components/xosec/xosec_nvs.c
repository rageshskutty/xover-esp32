/*
 * NVS backend for the upload token and Wi-Fi credentials (ADR 0023 D9, D10).
 * Core 0 only. Every set and clear is committed before it returns. Token and
 * password values are never logged (X2).
 */
#include "xosec_nvs.h"

#include <string.h>

#include "esp_random.h"
#include "nvs.h"

#define XOSEC_NVS_TOKEN_KEY "token"
#define XOSEC_NVS_SSID_KEY  "ssid"
#define XOSEC_NVS_PASS_KEY  "pass"
#define XOSEC_NVS_NUL       1U   /* NUL terminator, counted by nvs_get_str */
#define XOSEC_WIFI_SSID_MIN 1U
#define XOSEC_WIFI_SSID_MAX 32U
#define XOSEC_WIFI_PASS_MIN 0U
#define XOSEC_WIFI_PASS_MAX 64U
#define XOSEC_WIFI_SSID_CAP (XOSEC_WIFI_SSID_MAX + XOSEC_NVS_NUL)
#define XOSEC_WIFI_PASS_CAP (XOSEC_WIFI_PASS_MAX + XOSEC_NVS_NUL)

/* Length of s without its NUL, or false if there is no NUL within max + 1 bytes. */
static bool bounded_len(const char *s, size_t max, size_t *len)
{
    size_t i = 0U;
    while ((i <= max) && (s[i] != '\0')) {
        i++;
    }
    if (i > max) {
        return false;
    }
    *len = i;
    return true;
}

static esp_err_t erase_if_present(nvs_handle_t h, const char *key)
{
    esp_err_t rc = nvs_erase_key(h, key);
    return (rc == ESP_ERR_NVS_NOT_FOUND) ? ESP_OK : rc;
}

esp_err_t xosec_nvs_token_load(uint8_t tok[XOSEC_TOKEN_BYTES], bool *have)
{
    if ((tok == NULL) || (have == NULL)) {
        return ESP_ERR_INVALID_ARG;
    }
    *have = false;
    memset(tok, 0, XOSEC_TOKEN_BYTES);

    nvs_handle_t h;
    esp_err_t rc = nvs_open(XOSEC_NVS_NS_SEC, NVS_READONLY, &h);
    if (rc == ESP_ERR_NVS_NOT_FOUND) {
        return ESP_OK;
    }
    if (rc != ESP_OK) {
        return rc;
    }
    size_t n = XOSEC_TOKEN_BYTES;
    rc = nvs_get_blob(h, XOSEC_NVS_TOKEN_KEY, tok, &n);
    nvs_close(h);
    if ((rc == ESP_OK) && (n == XOSEC_TOKEN_BYTES)) {
        *have = true;
        return ESP_OK;
    }
    memset(tok, 0, XOSEC_TOKEN_BYTES);
    if ((rc == ESP_OK) || (rc == ESP_ERR_NVS_NOT_FOUND) || (rc == ESP_ERR_NVS_INVALID_LENGTH)) {
        return ESP_OK;
    }
    return rc;
}

esp_err_t xosec_nvs_token_set(const uint8_t tok[XOSEC_TOKEN_BYTES])
{
    if (tok == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    nvs_handle_t h;
    esp_err_t rc = nvs_open(XOSEC_NVS_NS_SEC, NVS_READWRITE, &h);
    if (rc != ESP_OK) {
        return rc;
    }
    rc = nvs_set_blob(h, XOSEC_NVS_TOKEN_KEY, tok, XOSEC_TOKEN_BYTES);
    if (rc == ESP_OK) {
        rc = nvs_commit(h);
    }
    nvs_close(h);
    return rc;
}

esp_err_t xosec_nvs_token_gen(uint8_t tok[XOSEC_TOKEN_BYTES])
{
    if (tok == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_fill_random(tok, XOSEC_TOKEN_BYTES);
    return xosec_nvs_token_set(tok);
}

esp_err_t xosec_nvs_token_clear(void)
{
    nvs_handle_t h;
    esp_err_t rc = nvs_open(XOSEC_NVS_NS_SEC, NVS_READWRITE, &h);
    if (rc != ESP_OK) {
        return rc;
    }
    rc = erase_if_present(h, XOSEC_NVS_TOKEN_KEY);
    if (rc == ESP_OK) {
        rc = nvs_commit(h);
    }
    nvs_close(h);
    return rc;
}

esp_err_t xosec_nvs_wifi_load(char ssid[33], char pass[65], bool *have)
{
    if ((ssid == NULL) || (pass == NULL) || (have == NULL)) {
        return ESP_ERR_INVALID_ARG;
    }
    *have = false;
    ssid[0] = '\0';
    pass[0] = '\0';

    nvs_handle_t h;
    esp_err_t rc = nvs_open(XOSEC_NVS_NS_NET, NVS_READONLY, &h);
    if (rc == ESP_ERR_NVS_NOT_FOUND) {
        return ESP_OK;
    }
    if (rc != ESP_OK) {
        return rc;
    }
    size_t ssid_n = XOSEC_WIFI_SSID_CAP;
    size_t pass_n = XOSEC_WIFI_PASS_CAP;
    rc = nvs_get_str(h, XOSEC_NVS_SSID_KEY, ssid, &ssid_n);
    if (rc == ESP_OK) {
        rc = nvs_get_str(h, XOSEC_NVS_PASS_KEY, pass, &pass_n);
    }
    nvs_close(h);

    if ((rc == ESP_OK) &&
        (ssid_n >= (XOSEC_WIFI_SSID_MIN + XOSEC_NVS_NUL)) && (ssid_n <= XOSEC_WIFI_SSID_CAP) &&
        (pass_n >= (XOSEC_WIFI_PASS_MIN + XOSEC_NVS_NUL)) && (pass_n <= XOSEC_WIFI_PASS_CAP)) {
        *have = true;
        return ESP_OK;
    }
    ssid[0] = '\0';
    pass[0] = '\0';
    if ((rc == ESP_OK) || (rc == ESP_ERR_NVS_NOT_FOUND) || (rc == ESP_ERR_NVS_INVALID_LENGTH)) {
        return ESP_OK;
    }
    return rc;
}

esp_err_t xosec_nvs_wifi_set(const char *ssid, const char *pass)
{
    size_t ssid_len = 0U;
    size_t pass_len = 0U;
    if ((ssid == NULL) || (pass == NULL)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!bounded_len(ssid, XOSEC_WIFI_SSID_MAX, &ssid_len) || (ssid_len < XOSEC_WIFI_SSID_MIN)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!bounded_len(pass, XOSEC_WIFI_PASS_MAX, &pass_len)) {
        return ESP_ERR_INVALID_ARG;
    }

    nvs_handle_t h;
    esp_err_t rc = nvs_open(XOSEC_NVS_NS_NET, NVS_READWRITE, &h);
    if (rc != ESP_OK) {
        return rc;
    }
    rc = nvs_set_str(h, XOSEC_NVS_SSID_KEY, ssid);
    if (rc == ESP_OK) {
        rc = nvs_set_str(h, XOSEC_NVS_PASS_KEY, pass);
    }
    if (rc == ESP_OK) {
        rc = nvs_commit(h);
    }
    nvs_close(h);
    return rc;
}

esp_err_t xosec_nvs_wifi_clear(void)
{
    nvs_handle_t h;
    esp_err_t rc = nvs_open(XOSEC_NVS_NS_NET, NVS_READWRITE, &h);
    if (rc != ESP_OK) {
        return rc;
    }
    rc = erase_if_present(h, XOSEC_NVS_SSID_KEY);
    if (rc == ESP_OK) {
        rc = erase_if_present(h, XOSEC_NVS_PASS_KEY);
    }
    if (rc == ESP_OK) {
        rc = nvs_commit(h);
    }
    nvs_close(h);
    return rc;
}
