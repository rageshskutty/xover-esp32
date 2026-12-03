/* AUDIT NVS: NVS backend for the bounded audit log (ADR 0023 D12). Target only.
 * Namespace xover_aud, keys e00..e63 (blob, 16 bytes) and head (u32). Core 0 only. */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"
#include "xoaudit.h"
#include "xoaudit_nvs.h"

#define XOAUDIT_NVS_NAMESPACE "xover_aud"
#define XOAUDIT_NVS_HEAD_KEY  "head"
#define XOAUDIT_NVS_KEY_BYTES 4U
#define XOAUDIT_US_PER_S      1000000LL

static const char *TAG = "xoaudit_nvs";

static nvs_handle_t s_handle;
static xoaudit_t *s_audit = NULL;
static SemaphoreHandle_t s_mutex = NULL;

static void entry_key(uint8_t idx, char key[XOAUDIT_NVS_KEY_BYTES])
{
    (void)snprintf(key, XOAUDIT_NVS_KEY_BYTES, "e%02u", (unsigned)idx);
}

static int nvs_io_get(void *ctx, uint8_t idx, uint8_t buf[XOAUDIT_ENTRY_BYTES])
{
    nvs_handle_t h = *(const nvs_handle_t *)ctx;
    char key[XOAUDIT_NVS_KEY_BYTES];
    size_t len = XOAUDIT_ENTRY_BYTES;

    if (idx >= XOAUDIT_ENTRIES) {
        return -1;
    }
    entry_key(idx, key);
    esp_err_t rc = nvs_get_blob(h, key, buf, &len);
    if (rc == ESP_ERR_NVS_NOT_FOUND) {
        return 1;
    }
    if (rc != ESP_OK || len != XOAUDIT_ENTRY_BYTES) {
        return -1;
    }
    return 0;
}

static int nvs_io_set(void *ctx, uint8_t idx, const uint8_t buf[XOAUDIT_ENTRY_BYTES])
{
    nvs_handle_t h = *(const nvs_handle_t *)ctx;
    char key[XOAUDIT_NVS_KEY_BYTES];

    if (idx >= XOAUDIT_ENTRIES) {
        return -1;
    }
    entry_key(idx, key);
    if (nvs_set_blob(h, key, buf, XOAUDIT_ENTRY_BYTES) != ESP_OK) {
        return -1;
    }
    return (nvs_commit(h) == ESP_OK) ? 0 : -1;
}

static int nvs_io_get_head(void *ctx, uint32_t *head)
{
    nvs_handle_t h = *(const nvs_handle_t *)ctx;
    esp_err_t rc = nvs_get_u32(h, XOAUDIT_NVS_HEAD_KEY, head);

    if (rc == ESP_ERR_NVS_NOT_FOUND) {
        return 1;
    }
    return (rc == ESP_OK) ? 0 : -1;
}

static int nvs_io_set_head(void *ctx, uint32_t head)
{
    nvs_handle_t h = *(const nvs_handle_t *)ctx;

    if (nvs_set_u32(h, XOAUDIT_NVS_HEAD_KEY, head) != ESP_OK) {
        return -1;
    }
    return (nvs_commit(h) == ESP_OK) ? 0 : -1;
}

static xoaudit_io_t s_io = {
    .ctx = &s_handle,
    .get = nvs_io_get,
    .set = nvs_io_set,
    .get_head = nvs_io_get_head,
    .set_head = nvs_io_set_head,
};

esp_err_t xoaudit_nvs_open(xoaudit_t *a)
{
    if (a == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t rc = nvs_open(XOAUDIT_NVS_NAMESPACE, NVS_READWRITE, &s_handle);
    if (rc != ESP_OK) {
        return rc;
    }
    if (s_mutex == NULL) {
        s_mutex = xSemaphoreCreateMutex();
        if (s_mutex == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }
    if (xoaudit_open(a, &s_io) != 0) {
        return ESP_FAIL;
    }
    s_audit = a;
    return ESP_OK;
}

void xoaudit_nvs_log(uint8_t event, uint8_t reason, uint32_t detail)
{
    if (s_audit == NULL || s_mutex == NULL) {
        return;
    }
    if (xSemaphoreTake(s_mutex, portMAX_DELAY) != pdTRUE) {
        return;
    }
    uint32_t seq = s_audit->head;
    uint32_t uptime_s = (uint32_t)(esp_timer_get_time() / XOAUDIT_US_PER_S);
    int rc = xoaudit_append(s_audit, uptime_s, event, reason, detail);
    (void)xSemaphoreGive(s_mutex);
    if (rc != 0) {
        ESP_LOGE(TAG, "audit append failed seq=%u ev=%u", (unsigned)seq, (unsigned)event);
        return;
    }
    ESP_LOGI(TAG, "audit seq=%u ev=%u reason=%u detail=%08x", (unsigned)seq, (unsigned)event,
             (unsigned)reason, (unsigned)detail);
}
