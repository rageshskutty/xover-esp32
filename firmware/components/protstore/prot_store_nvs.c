/*
 * NVS backend for prot_store (ADR 0022). Core 0. Every write is committed
 * before it returns, so prot_store's read-back sees flash, not a cache.
 * Record contents are never logged.
 */
#include "prot_store_nvs.h"

#include "nvs.h"

#define NVS_NAMESPACE "xover_prot"

static const char *const k_slot_keys[PROT_STORE_SLOTS] = { "prot_a", "prot_b" };

static prot_io_rc_t nvs_read(void *ctx, uint8_t slot, uint8_t *buf, size_t cap, size_t *len)
{
    (void)ctx;
    if (slot >= PROT_STORE_SLOTS || buf == NULL || len == NULL) {
        return PROT_IO_ERR;
    }
    nvs_handle_t h;
    esp_err_t rc = nvs_open(NVS_NAMESPACE, NVS_READONLY, &h);
    if (rc == ESP_ERR_NVS_NOT_FOUND) {
        return PROT_IO_NOT_FOUND;
    }
    if (rc != ESP_OK) {
        return PROT_IO_ERR;
    }
    size_t n = cap;
    rc = nvs_get_blob(h, k_slot_keys[slot], buf, &n);
    nvs_close(h);
    if (rc == ESP_ERR_NVS_NOT_FOUND) {
        return PROT_IO_NOT_FOUND;
    }
    if (rc != ESP_OK) {
        return PROT_IO_ERR;
    }
    *len = n;
    return PROT_IO_OK;
}

static prot_io_rc_t nvs_write(void *ctx, uint8_t slot, const uint8_t *buf, size_t len)
{
    (void)ctx;
    if (slot >= PROT_STORE_SLOTS || buf == NULL) {
        return PROT_IO_ERR;
    }
    nvs_handle_t h;
    esp_err_t rc = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
    if (rc != ESP_OK) {
        return PROT_IO_ERR;
    }
    rc = nvs_set_blob(h, k_slot_keys[slot], buf, len);
    if (rc == ESP_OK) {
        rc = nvs_commit(h);
    }
    nvs_close(h);
    return (rc == ESP_OK) ? PROT_IO_OK : PROT_IO_ERR;
}

esp_err_t prot_store_nvs_io(prot_store_io_t *io)
{
    if (io == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    io->ctx = NULL;
    io->read = nvs_read;
    io->write = nvs_write;
    return ESP_OK;
}
