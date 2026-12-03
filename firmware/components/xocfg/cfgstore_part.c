/*
 * esp_partition backend for cfgstore (ADR 0023 D5). Core 0 only.
 * Raw NOR writes, no flash encryption in v1. Record contents are never logged.
 */
#include "cfgstore_part.h"

#include <stdbool.h>

#include "esp_partition.h"

#define CFGSTORE_PART_SLOTS 2U

static const esp_partition_t *s_part[CFGSTORE_PART_SLOTS];

static const esp_partition_t *slot_part(uint8_t slot)
{
    return (slot < CFGSTORE_PART_SLOTS) ? s_part[slot] : NULL;
}

static bool range_ok(const esp_partition_t *p, size_t off, size_t len)
{
    return (p != NULL) && (off <= p->size) && (len <= (p->size - off));
}

static int part_read(void *ctx, uint8_t slot, size_t off, void *buf, size_t len)
{
    (void)ctx;
    const esp_partition_t *p = slot_part(slot);
    if (!range_ok(p, off, len) || (buf == NULL)) {
        return -1;
    }
    return (esp_partition_read(p, off, buf, len) == ESP_OK) ? 0 : -1;
}

static int part_erase(void *ctx, uint8_t slot)
{
    (void)ctx;
    const esp_partition_t *p = slot_part(slot);
    if (p == NULL) {
        return -1;
    }
    return (esp_partition_erase_range(p, 0, p->size) == ESP_OK) ? 0 : -1;
}

static int part_write(void *ctx, uint8_t slot, size_t off, const void *buf, size_t len)
{
    (void)ctx;
    const esp_partition_t *p = slot_part(slot);
    if (!range_ok(p, off, len) || (buf == NULL)) {
        return -1;
    }
    return (esp_partition_write(p, off, buf, len) == ESP_OK) ? 0 : -1;
}

esp_err_t cfgstore_part_io(cfgstore_io_t *io)
{
    if (io == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    const esp_partition_t *a = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)CFGSTORE_PART_SUBTYPE_A, NULL);
    const esp_partition_t *b = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)CFGSTORE_PART_SUBTYPE_B, NULL);
    if ((a == NULL) || (b == NULL) || (a->size < CFGSTORE_SLOT_BYTES) ||
        (b->size < CFGSTORE_SLOT_BYTES)) {
        return ESP_ERR_NOT_FOUND;
    }
    s_part[0] = a;
    s_part[1] = b;
    io->ctx = NULL;
    io->read = part_read;
    io->erase = part_erase;
    io->write = part_write;
    return ESP_OK;
}
