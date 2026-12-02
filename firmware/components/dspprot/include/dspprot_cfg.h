#ifndef DSPPROT_CFG_H
#define DSPPROT_CFG_H

/*
 * Device JSON protection block and links to dspprot_cfg_t (ADR 0021,
 * section "JSON conversion"). Core 0 only: uses the pinned cJSON and the heap
 * during the call, never in the DSP task.
 *
 * The body is first run through dspchain_cfg_parse (ADR 0020), so it is
 * accepted only if the schema and the chain rules accept it. Then every
 * protection record is joined to its output by id and gets that output's slot,
 * and link ids become slots. Semantic rules of tools/check.py checked here
 * (all E_PROTECT): unique protection ids, protection ids equal to the output
 * ids exactly, link ids known and in at most one group once, thermal tau
 * strictly increasing. The static peak-gain cap (ADR 0017) is PROT-STATIC and
 * is not checked here. Numeric ranges are checked again by dspprot_build.
 */

#include <stddef.h>

#include "dspprot.h"

typedef enum {
    DSPPROT_CFG_OK = 0,
    DSPPROT_CFG_E_PARAM,          /* NULL argument */
    DSPPROT_CFG_E_SCHEMA,         /* dspchain_cfg_parse: E_SCHEMA, or out of memory */
    DSPPROT_CFG_E_RESOURCE,       /* dspchain_cfg_parse: E_RESOURCE */
    DSPPROT_CFG_E_UNPROVISIONED,  /* no protection block: outputs stay muted (S2) */
    DSPPROT_CFG_E_PROTECT         /* protection or links semantic rule violated */
} dspprot_cfg_err_t;

/* On any failure *out is zeroed. */
dspprot_cfg_err_t dspprot_cfg_from_json(const char *json, size_t len,
                                        dspprot_cfg_t *out);

/* "OK", "E_PARAM", "E_SCHEMA", "E_RESOURCE", "E_UNPROVISIONED", "E_PROTECT";
 * "E_UNKNOWN" otherwise. */
const char *dspprot_cfg_err_str(dspprot_cfg_err_t e);

#endif /* DSPPROT_CFG_H */
