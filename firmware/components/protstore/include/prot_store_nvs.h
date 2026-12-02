#ifndef PROT_STORE_NVS_H
#define PROT_STORE_NVS_H

/*
 * NVS backend for prot_store (ADR 0021): namespace "xover_prot", blob keys
 * "prot_a" (slot 0) and "prot_b" (slot 1). Target only; UNVERIFIED on hardware.
 */

#include "esp_err.h"
#include "prot_store.h"

/* Fills io with the NVS callbacks. nvs_flash_init must have succeeded. */
esp_err_t prot_store_nvs_io(prot_store_io_t *io);

#endif /* PROT_STORE_NVS_H */
