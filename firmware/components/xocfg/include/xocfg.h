#ifndef XOCFG_H
#define XOCFG_H

/*
 * V1-12 CFG-VALIDATE (ADR 0023 D5/D6): the one function the app calls to
 * accept a configuration document. Core 0 only (cJSON, heap during the call).
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "dspchain.h"
#include "dspprot.h"
#include "prot_block.h"

typedef enum { XO_OK = 0, XO_E_PARAM, XO_E_SCHEMA, XO_E_RESOURCE, XO_E_RANGE, XO_E_UNSTABLE,
               XO_E_PROTECT, XO_E_PROTECT_LOCKED, XO_E_UNPROVISIONED, XO_E_NOMEM, XO_E_BUSY,
               XO_E_AUTH, XO_E_FAULT, XO_E_IO, XO_E_NONE } xo_err_t;

typedef enum { XOCFG_MODE_NETWORK = 0, /* P1: protection must equal committed */
               XOCFG_MODE_BOOT,        /* same rule as NETWORK */
               XOCFG_MODE_ADMIN        /* P1 waived; protection still required and fully checked */
} xocfg_mode_t;

typedef struct {
    dspchain_cfg_t chain;
    dspprot_cfg_t prot;
    prot_block_t block;
    char id[DSPCHAIN_NUM_SLOTS][PROT_ID_MAX + 1U]; /* output id by slot, "" if unused */
    uint32_t slot_mask;                             /* bit per configured slot */
    double max_db[DSPCHAIN_MAX_OUTPUTS];            /* static peak per output (report) */
} xocfg_candidate_t;

/* committed may be NULL (unprovisioned). On failure *out is zeroed. */
xo_err_t xocfg_validate(const char *json, size_t len, const prot_block_t *committed,
                        xocfg_mode_t mode, xocfg_candidate_t *out);

/* ADR 0017 (amended 2026-12-04): true if a validated candidate has an output whose static peak
 * gain is above DSPPROT_STATIC_WARN_DB (+18 dB). Accepted, but reported as W_PEAK_GAIN_HIGH.
 * False for NULL or a zeroed candidate. */
bool xocfg_peak_warn(const xocfg_candidate_t *c);

const char *xo_err_str(xo_err_t e); /* name without the XO_ prefix, "E_UNKNOWN" otherwise */

#endif /* XOCFG_H */
