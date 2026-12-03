#ifndef CFGSTORE_PART_H
#define CFGSTORE_PART_H

/* V1-14 CFG-STORE-IDF: partition backend for cfgstore (ADR 0023 D5). Core 0 only. */

#include "esp_err.h"
#include "cfgstore.h"

#define CFGSTORE_PART_SUBTYPE_A 0x40
#define CFGSTORE_PART_SUBTYPE_B 0x41

/* Finds the two data partitions by subtype (ESP_PARTITION_TYPE_DATA) and fills io.
 * ESP_ERR_NOT_FOUND if either is missing or smaller than CFGSTORE_SLOT_BYTES. */
esp_err_t cfgstore_part_io(cfgstore_io_t *io);

#endif
