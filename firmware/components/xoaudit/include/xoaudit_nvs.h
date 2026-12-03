/* AUDIT NVS: NVS backend for the bounded audit log (ADR 0023 D12). Target only. */
#ifndef XOAUDIT_NVS_H
#define XOAUDIT_NVS_H

#include <stdint.h>
#include "esp_err.h"
#include "xoaudit.h"

esp_err_t xoaudit_nvs_open(xoaudit_t *a);
/* Core 0 only. Appends one record; the uptime is taken from esp_timer. */
void xoaudit_nvs_log(uint8_t event, uint8_t reason, uint32_t detail);

#endif /* XOAUDIT_NVS_H */
