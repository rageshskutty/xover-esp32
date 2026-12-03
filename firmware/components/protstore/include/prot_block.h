#ifndef PROT_BLOCK_H
#define PROT_BLOCK_H

/*
 * Parsed protection block (configs/schema.json $defs/protection, ADR 0014
 * section 2) and the P1 lock comparison (ADR 0014 section 6, ADR 0022).
 * Core 0 only (cJSON allocates). No ESP-IDF includes. Protection values are
 * never logged (ADR 0014 P3 audit rule).
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "dspchain.h"

#define PROT_MAX_OUTPUTS   8U   /* schema protection.outputs maxItems */
#define PROT_MAX_WEIGHTING 4U   /* schema weighting.filters maxItems */
#define PROT_MAX_THERMAL   2U   /* schema thermal maxItems */
#define PROT_ID_MAX        31U  /* schema id maxLength */
#define PROT_PEAK_GAIN_CAP_DEFAULT_DB 18.0 /* schema peak_gain_cap_db default */

typedef enum {
    PROT_OK = 0,
    PROT_E_PARAM,         /* NULL argument */
    PROT_E_ABSENT,        /* document has no protection block */
    PROT_E_SCHEMA,        /* protection block malformed (caller skipped validation) */
    PROT_E_PROTECT_LOCKED /* P1: candidate differs from the committed block, or none committed */
} prot_err_t;

typedef struct {
    double rms_threshold_dbfs;
    double rms_tau_ms;
} prot_thermal_t;

typedef struct {
    char id[PROT_ID_MAX + 1U];   /* NUL terminated */
    uint8_t n_weighting;
    dspchain_filter_t weighting[PROT_MAX_WEIGHTING];
    double peak_threshold_dbfs;
    double hold_ms;
    uint8_t n_thermal;
    prot_thermal_t thermal[PROT_MAX_THERMAL];
    double release_ms;
    double ceiling_dbfs;
    double peak_gain_cap_db;     /* default applied when omitted */
} prot_output_t;

typedef struct {
    uint8_t n_outputs;
    prot_output_t out[PROT_MAX_OUTPUTS];
} prot_block_t;

/*
 * Extracts the protection block of a configuration document. Precondition:
 * the document passed dspchain_cfg_parse (schema-valid); this function still
 * checks every field it reads and returns PROT_E_SCHEMA rather than guess.
 * PROT_E_ABSENT if the document has no "protection" key. On any failure *out
 * is zeroed.
 */
prot_err_t prot_block_from_json(const char *json, size_t len, prot_block_t *out);

/*
 * ADR 0014 P1. `committed` is NULL on an unprovisioned device. Returns
 * PROT_OK only if both blocks have the same output id set and, per id, the
 * weighting filters in order (type, f_hz, q, gain_db), peak_threshold_dbfs,
 * hold_ms, the thermal stages in order, release_ms, ceiling_dbfs and
 * peak_gain_cap_db are exactly equal. Output order inside the block does not
 * matter. Otherwise PROT_E_PROTECT_LOCKED (PROT_E_PARAM if candidate is NULL).
 */
prot_err_t prot_block_check_locked(const prot_block_t *committed, const prot_block_t *candidate);

/* Field-by-field equality used by prot_block_check_locked. */
bool prot_block_equal(const prot_block_t *a, const prot_block_t *b);

/* "OK", "E_PARAM", "E_ABSENT", "E_SCHEMA", "E_PROTECT_LOCKED". */
const char *prot_err_str(prot_err_t e);

#endif /* PROT_BLOCK_H */
