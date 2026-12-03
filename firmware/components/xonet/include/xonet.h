/*
 * Wi-Fi ownership (ADR 0023 D8, D10). Core 0 only. Station credentials come
 * from NVS (xosec_nvs_wifi_load) and are never logged (X2).
 */
#ifndef XONET_H
#define XONET_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

/* esp_netif_init, default event loop, both netifs, esp_wifi_init. Loads credentials;
 * if present: STA mode, connect, auto-reconnect every 5 s on disconnect. Idempotent. */
esp_err_t xonet_start(void);
/* Admin AP on (APSTA if STA credentials exist, else AP): hidden, open, max 1 station. */
esp_err_t xonet_ap_start(const char *ssid, uint8_t channel);
esp_err_t xonet_ap_stop(void);                 /* back to STA (or Wi-Fi off without credentials) */
uint32_t xonet_sta_ip(void);                   /* network byte order as lwIP stores it; 0 if none */
uint32_t xonet_ap_ip(void);
uint32_t xonet_ap_mask(void);
bool xonet_sta_connected(void);

#endif
