/* V1-12 CFG-VALIDATE: fixed-order validation facade (HLD 3.5). Core 0 only. */
#include "xocfg.h"

#include <string.h>

#include "cJSON.h"
#include "dspchain_cfg.h"
#include "dspprot_cfg.h"
#include "dspprot_static.h"

#define XOCFG_NAMES_COUNT 15U

static xo_err_t map_prot_cfg(dspprot_cfg_err_t e)
{
    switch (e) {
    case DSPPROT_CFG_OK:             return XO_OK;
    case DSPPROT_CFG_E_SCHEMA:       return XO_E_SCHEMA;
    case DSPPROT_CFG_E_RESOURCE:     return XO_E_RESOURCE;
    case DSPPROT_CFG_E_UNPROVISIONED: return XO_E_UNPROVISIONED;
    case DSPPROT_CFG_E_PROTECT:      return XO_E_PROTECT;
    case DSPPROT_CFG_E_PARAM:
    default:                         return XO_E_PARAM;
    }
}

static xo_err_t map_chain_cfg(dspchain_cfg_err_t e)
{
    switch (e) {
    case DSPCHAIN_CFG_OK:         return XO_OK;
    case DSPCHAIN_CFG_E_SCHEMA:   return XO_E_SCHEMA;
    case DSPCHAIN_CFG_E_RESOURCE: return XO_E_RESOURCE;
    case DSPCHAIN_CFG_E_PARAM:
    default:                      return XO_E_PARAM;
    }
}

/* Step 5: output ids by slot and the optional top-level peak_gain_limit_db. */
static xo_err_t read_ids(const char *json, size_t len, xocfg_candidate_t *out, double *limit_db,
                         bool *limit_given)
{
    const char *end = NULL;
    cJSON *root = cJSON_ParseWithLengthOpts(json, len, &end, 0);
    if (root == NULL) {
        return XO_E_SCHEMA;
    }
    xo_err_t rc = XO_OK;
    const cJSON *outs = cJSON_GetObjectItemCaseSensitive(root, "outputs");
    const int n = cJSON_GetArraySize(outs);
    for (int i = 0; i < n && rc == XO_OK; ++i) {
        const cJSON *o = cJSON_GetArrayItem(outs, i);
        const cJSON *id = cJSON_GetObjectItemCaseSensitive(o, "id");
        const cJSON *slot = cJSON_GetObjectItemCaseSensitive(o, "slot");
        if (!cJSON_IsString(id) || !cJSON_IsNumber(slot) || id->valuestring == NULL ||
            slot->valuedouble < 0.0 || slot->valuedouble >= (double)DSPCHAIN_NUM_SLOTS ||
            strlen(id->valuestring) > PROT_ID_MAX) {
            rc = XO_E_SCHEMA;
        } else {
            const uint32_t s = (uint32_t)slot->valuedouble;
            (void)strcpy(out->id[s], id->valuestring);
            out->slot_mask |= UINT32_C(1) << s;
        }
    }
    const cJSON *lim = cJSON_GetObjectItemCaseSensitive(root, "peak_gain_limit_db");
    if (cJSON_IsNumber(lim)) {
        *limit_db = lim->valuedouble;
        *limit_given = true;
    }
    cJSON_Delete(root);
    return rc;
}

static xo_err_t check_static(xocfg_candidate_t *out, double limit_db, bool limit_given)
{
    dspprot_static_limits_t lim;
    lim.limit_db = limit_db;
    lim.limit_given = limit_given;
    for (uint32_t s = 0U; s < DSPCHAIN_NUM_SLOTS; ++s) {
        lim.cap_db[s] = DSPPROT_STATIC_CAP_MAX_DB;
        if ((out->slot_mask & (UINT32_C(1) << s)) == 0U) {
            continue;
        }
        for (uint8_t k = 0U; k < out->block.n_outputs; ++k) {
            if (strcmp(out->block.out[k].id, out->id[s]) == 0) {
                lim.cap_db[s] = out->block.out[k].peak_gain_cap_db;
            }
        }
    }
    const dspprot_static_err_t sc = dspprot_static_check(&out->chain, &lim, out->max_db);
    if (sc == DSPPROT_STATIC_E_PROTECT) {
        return XO_E_PROTECT;
    }
    return (sc == DSPPROT_STATIC_OK) ? XO_OK : XO_E_RANGE;
}

static xo_err_t validate_steps(const char *json, size_t len, const prot_block_t *committed,
                               xocfg_mode_t mode, xocfg_candidate_t *out)
{
    xo_err_t rc = map_prot_cfg(dspprot_cfg_from_json(json, len, &out->prot));
    if (rc != XO_OK) {
        return rc;
    }
    rc = map_chain_cfg(dspchain_cfg_parse(json, len, &out->chain));
    if (rc != XO_OK) {
        return rc;
    }
    const prot_err_t pe = prot_block_from_json(json, len, &out->block);
    if (pe != PROT_OK) {
        return (pe == PROT_E_ABSENT) ? XO_E_UNPROVISIONED : XO_E_SCHEMA;
    }
    double limit_db = DSPPROT_STATIC_CAP_MAX_DB;
    bool limit_given = false;
    rc = read_ids(json, len, out, &limit_db, &limit_given);
    if (rc != XO_OK) {
        return rc;
    }
    rc = check_static(out, limit_db, limit_given);
    if (rc != XO_OK) {
        return rc;
    }
    if (dspprot_static_check_gd(&out->prot) != DSPPROT_STATIC_OK) {
        return XO_E_PROTECT;
    }
    if (mode != XOCFG_MODE_ADMIN &&
        prot_block_check_locked(committed, &out->block) != PROT_OK) {
        return XO_E_PROTECT_LOCKED;
    }
    return XO_OK;
}

xo_err_t xocfg_validate(const char *json, size_t len, const prot_block_t *committed,
                        xocfg_mode_t mode, xocfg_candidate_t *out)
{
    if (out == NULL) {
        return XO_E_PARAM;
    }
    (void)memset(out, 0, sizeof(*out));
    if (json == NULL) {
        return XO_E_PARAM;
    }
    const xo_err_t rc = validate_steps(json, len, committed, mode, out);
    if (rc != XO_OK) {
        (void)memset(out, 0, sizeof(*out));
    }
    return rc;
}

const char *xo_err_str(xo_err_t e)
{
    static const char *const names[XOCFG_NAMES_COUNT] = {
        "OK", "E_PARAM", "E_SCHEMA", "E_RESOURCE", "E_RANGE", "E_UNSTABLE", "E_PROTECT",
        "E_PROTECT_LOCKED", "E_UNPROVISIONED", "E_NOMEM", "E_BUSY", "E_AUTH", "E_FAULT", "E_IO",
        "E_NONE" };
    if ((unsigned)e >= XOCFG_NAMES_COUNT) {
        return "E_UNKNOWN";
    }
    return names[(unsigned)e];
}

bool xocfg_peak_warn(const xocfg_candidate_t *c)
{
    if (c == NULL) {
        return false;
    }
    for (size_t i = 0U; i < c->chain.n_outputs && i < DSPCHAIN_MAX_OUTPUTS; ++i) {
        if (c->max_db[i] > DSPPROT_STATIC_WARN_DB) {
            return true;
        }
    }
    return false;
}
