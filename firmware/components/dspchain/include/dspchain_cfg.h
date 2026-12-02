#ifndef DSPCHAIN_CFG_H
#define DSPCHAIN_CFG_H

/*
 * Configuration body (JSON) to dspchain_cfg_t (ADR 0020). Core 0 only: uses
 * the pinned cJSON (ADR 0004) and heap during the call, never in the DSP task.
 *
 * Accepts exactly what configs/schema.json accepts plus the chain-level
 * semantic rules of semantic_errors() in tools/check.py. The protection
 * block and links are schema-checked here but not converted; their semantic
 * rules (E_PROTECT, E_LIMIT) belong to PROT-STATIC.
 */

#include <stddef.h>

#include "dspchain.h"

#define DSPCHAIN_CFG_MAX_BODY   32768U  /* bytes, AGENTS X3 */
#define DSPCHAIN_CFG_MAX_DEPTH  8U      /* object/array nesting, AGENTS X3 */
#define DSPCHAIN_CFG_MAX_BIQUADS 96U    /* pre + outputs + weighting, check.py */

typedef enum {
    DSPCHAIN_CFG_OK = 0,
    DSPCHAIN_CFG_E_PARAM,    /* NULL argument */
    DSPCHAIN_CFG_E_SCHEMA,   /* malformed, out of bounds or schema violation */
    DSPCHAIN_CFG_E_RESOURCE  /* biquad budget, or more outputs/slots than hardware */
} dspchain_cfg_err_t;

/*
 * Parse len bytes at json (no NUL terminator needed). On success *out holds
 * the chain configuration; on any failure *out is zeroed. Rejects: len 0 or
 * above DSPCHAIN_CFG_MAX_BODY, nesting above DSPCHAIN_CFG_MAX_DEPTH, invalid
 * JSON grammar, trailing data, duplicate keys, non-finite numbers. A cJSON
 * allocation failure is reported as E_SCHEMA (cJSON does not distinguish it).
 */
dspchain_cfg_err_t dspchain_cfg_parse(const char *json, size_t len,
                                      dspchain_cfg_t *out);

/* "OK", "E_PARAM", "E_SCHEMA", "E_RESOURCE"; "E_UNKNOWN" otherwise. */
const char *dspchain_cfg_err_str(dspchain_cfg_err_t e);

#endif /* DSPCHAIN_CFG_H */
