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
 * if present: STA mode, connect, auto-reconnect after a disconnect (5 s doubling to 120 s; V2-12). Idempotent. */
esp_err_t xonet_start(void);
/* Admin AP on (APSTA if STA credentials exist, else AP): hidden, open, max 1 station. */
esp_err_t xonet_ap_start(const char *ssid, uint8_t channel);
/* User AP (ADR 0028 decision 4, V2-06): visible, WPA2-PSK (passphrase 8..63 characters, never logged),
 * channel as given (the STA channel wins in APSTA), up to max_stations clients. Same single soft-AP as
 * the admin AP: stop one before starting the other. */
esp_err_t xonet_ap_start_wpa2(const char *ssid, const char *pass, uint8_t channel, uint8_t max_stations);
/* Setup network (ADR 0034, V2-13): visible, open, up to max_stations clients, always APSTA so the station
 * can scan. The station does not join or retry while it is up. Same single soft-AP as the others. */
esp_err_t xonet_ap_start_setup(const char *ssid, uint8_t channel, uint8_t max_stations);
esp_err_t xonet_ap_stop(void);                 /* back to STA (or Wi-Fi off without credentials) */
uint32_t xonet_sta_ip(void);                   /* network byte order as lwIP stores it; 0 if none */
uint32_t xonet_ap_ip(void);
uint32_t xonet_ap_mask(void);
bool xonet_sta_connected(void);
/* V2-12 (ADR 0033): station credentials are stored (NVS) and the station is enabled. */
bool xonet_sta_configured(void);
/* V2-12 (ADR 0033): re-reads the station credentials from NVS after xosec_nvs_wifi_set and joins that
 * network without a reboot (APSTA while a soft-AP is up, else STA). If the station was connected it is
 * disconnected and the reconnect timer joins the new network. ESP_ERR_INVALID_STATE before xonet_start. */
esp_err_t xonet_sta_reload(void);
/* V2-12: ESP-IDF reason of the last failed join (wifi_err_reason_t), 0 after a join or reload. While a
 * client is on the soft-AP the station does not retry, so phones on the user AP stay connected. */
uint32_t xonet_sta_last_reason(void);

#endif
