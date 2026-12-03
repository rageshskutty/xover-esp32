/*
 * NVS backend for the upload token and Wi-Fi credentials (ADR 0023 D9, D10).
 * Core 0 only. Every set and clear is committed before it returns. Token and
 * password values are never logged (X2).
 */
#ifndef XOSEC_NVS_H
#define XOSEC_NVS_H

#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"
#include "xosec.h"

#define XOSEC_NVS_NS_SEC  "xover_sec"   /* key "token", blob 32 bytes */
#define XOSEC_NVS_NS_NET  "xover_net"   /* keys "ssid" (str), "pass" (str) */
esp_err_t xosec_nvs_token_load(uint8_t tok[XOSEC_TOKEN_BYTES], bool *have); /* missing -> ESP_OK, *have=false */
esp_err_t xosec_nvs_token_set(const uint8_t tok[XOSEC_TOKEN_BYTES]);
esp_err_t xosec_nvs_token_gen(uint8_t tok[XOSEC_TOKEN_BYTES]);   /* esp_fill_random, then set */
esp_err_t xosec_nvs_token_clear(void);
esp_err_t xosec_nvs_wifi_load(char ssid[33], char pass[65], bool *have);
esp_err_t xosec_nvs_wifi_set(const char *ssid, const char *pass); /* ssid 1..32, pass 0..64 else ESP_ERR_INVALID_ARG */
esp_err_t xosec_nvs_wifi_clear(void);

#endif /* XOSEC_NVS_H */
