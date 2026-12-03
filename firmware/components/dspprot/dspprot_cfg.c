/* Device JSON protection block to dspprot_cfg_t (ADR 0021). Core 0 only. */

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "dspchain_cfg.h"
#include "dspprot_cfg.h"

typedef struct {
    const char *id;
    uint8_t slot;
} id_slot_t;

static const char *const k_ftype[] = {
    "lp1", "hp1", "lp2", "hp2", "peq", "lshelf", "hshelf", "ap1", "ap2", "notch"
};

static double num(const cJSON *o, const char *key)
{
    return cJSON_GetObjectItemCaseSensitive(o, key)->valuedouble;
}

static int slot_of(const id_slot_t *map, size_t n, const char *id)
{
    for (size_t i = 0U; i < n; ++i) {
        if (strcmp(map[i].id, id) == 0) {
            return (int)map[i].slot;
        }
    }
    return -1;
}

static bool parse_weighting(const cJSON *w, dspprot_out_cfg_t *o)
{
    const cJSON *f;
    cJSON_ArrayForEach(f, cJSON_GetObjectItemCaseSensitive(w, "filters")) {
        if (o->n_weighting >= DSPPROT_MAX_WEIGHTING) {
            return false;
        }
        dspchain_filter_t *d = &o->weighting[o->n_weighting++];
        const char *t = cJSON_GetObjectItemCaseSensitive(f, "type")->valuestring;
        for (size_t k = 0U; k < sizeof(k_ftype) / sizeof(k_ftype[0]); ++k) {
            if (strcmp(t, k_ftype[k]) == 0) {
                d->type = (dspchain_ftype_t)k;
            }
        }
        d->f_hz = num(f, "f_hz");
        d->q = num(f, "q");
        d->gain_db = num(f, "gain_db");
    }
    return true;
}

/* root has passed dspchain_cfg_parse, so every shape and range is valid; the
 * array bounds are still checked here so this function does not depend on it. */
static dspprot_cfg_err_t convert(const cJSON *root, dspprot_cfg_t *out)
{
    id_slot_t map[DSPCHAIN_MAX_OUTPUTS];
    size_t n_map = 0U;
    const cJSON *it;

    cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(root, "outputs")) {
        if (n_map >= DSPCHAIN_MAX_OUTPUTS) {
            return DSPPROT_CFG_E_SCHEMA;
        }
        map[n_map].id = cJSON_GetObjectItemCaseSensitive(it, "id")->valuestring;
        map[n_map].slot = (uint8_t)num(it, "slot");
        ++n_map;
    }

    const cJSON *prot = cJSON_GetObjectItemCaseSensitive(root, "protection");
    if (prot == NULL) {
        return DSPPROT_CFG_E_UNPROVISIONED;
    }
    uint32_t covered = 0U; /* bits are indices into map[] */
    cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(prot, "outputs")) {
        const int slot = slot_of(map, n_map, cJSON_GetObjectItemCaseSensitive(it, "id")->valuestring);
        if (slot < 0 || out->n_outputs >= DSPCHAIN_MAX_OUTPUTS) {
            return DSPPROT_CFG_E_PROTECT; /* unknown output id */
        }
        for (size_t i = 0U; i < n_map; ++i) {
            if (map[i].slot == (uint8_t)slot) {
                if ((covered & (1U << i)) != 0U) {
                    return DSPPROT_CFG_E_PROTECT; /* duplicate protection id */
                }
                covered |= 1U << i;
            }
        }
        dspprot_out_cfg_t *o = &out->out[out->n_outputs++];
        o->slot = (uint8_t)slot;
        if (!parse_weighting(cJSON_GetObjectItemCaseSensitive(it, "weighting"), o)) {
            return DSPPROT_CFG_E_SCHEMA;
        }
        o->peak_threshold_dbfs = num(it, "peak_threshold_dbfs");
        o->hold_ms = num(it, "hold_ms");
        o->release_ms = num(it, "release_ms");
        o->ceiling_dbfs = num(it, "ceiling_dbfs");
        const cJSON *st;
        cJSON_ArrayForEach(st, cJSON_GetObjectItemCaseSensitive(it, "thermal")) {
            if (o->n_thermal >= DSPPROT_MAX_THERMAL) {
                return DSPPROT_CFG_E_SCHEMA;
            }
            dspprot_thermal_t *t = &o->thermal[o->n_thermal];
            t->rms_threshold_dbfs = num(st, "rms_threshold_dbfs");
            t->rms_tau_ms = num(st, "rms_tau_ms");
            if (o->n_thermal > 0U && !(t->rms_tau_ms > o->thermal[o->n_thermal - 1U].rms_tau_ms)) {
                return DSPPROT_CFG_E_PROTECT;
            }
            ++o->n_thermal;
        }
    }
    if (covered != (1U << n_map) - 1U) {
        return DSPPROT_CFG_E_PROTECT; /* records must cover the outputs exactly */
    }

    uint32_t linked = 0U; /* slot bits */
    cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(root, "links")) {
        if (out->n_links >= DSPPROT_MAX_LINKS) {
            return DSPPROT_CFG_E_SCHEMA;
        }
        dspprot_link_t *lk = &out->links[out->n_links++];
        const cJSON *id;
        cJSON_ArrayForEach(id, it) {
            const int slot = slot_of(map, n_map, id->valuestring);
            if (slot < 0 || (linked & (1U << (uint32_t)slot)) != 0U ||
                lk->n >= DSPCHAIN_NUM_SLOTS) {
                return DSPPROT_CFG_E_PROTECT; /* unknown, repeated or in two groups */
            }
            linked |= 1U << (uint32_t)slot;
            lk->slots[lk->n++] = (uint8_t)slot;
        }
    }
    return DSPPROT_CFG_OK;
}

dspprot_cfg_err_t dspprot_cfg_from_json(const char *json, size_t len,
                                        dspprot_cfg_t *out)
{
    if (out == NULL) {
        return DSPPROT_CFG_E_PARAM;
    }
    memset(out, 0, sizeof(*out));
    if (json == NULL) {
        return DSPPROT_CFG_E_PARAM;
    }

    dspchain_cfg_t *chain = malloc(sizeof(*chain));
    if (chain == NULL) {
        return DSPPROT_CFG_E_SCHEMA;
    }
    const dspchain_cfg_err_t crc = dspchain_cfg_parse(json, len, chain);
    free(chain);
    if (crc == DSPCHAIN_CFG_E_RESOURCE) {
        return DSPPROT_CFG_E_RESOURCE;
    }
    if (crc != DSPCHAIN_CFG_OK) {
        return (crc == DSPCHAIN_CFG_E_PARAM) ? DSPPROT_CFG_E_PARAM : DSPPROT_CFG_E_SCHEMA;
    }

    cJSON *root = cJSON_ParseWithLength(json, len);
    if (root == NULL) {
        return DSPPROT_CFG_E_SCHEMA;
    }
    const dspprot_cfg_err_t rc = convert(root, out);
    cJSON_Delete(root);
    if (rc != DSPPROT_CFG_OK) {
        memset(out, 0, sizeof(*out));
    }
    return rc;
}

const char *dspprot_cfg_err_str(dspprot_cfg_err_t e)
{
    switch (e) {
    case DSPPROT_CFG_OK:
        return "OK";
    case DSPPROT_CFG_E_PARAM:
        return "E_PARAM";
    case DSPPROT_CFG_E_SCHEMA:
        return "E_SCHEMA";
    case DSPPROT_CFG_E_RESOURCE:
        return "E_RESOURCE";
    case DSPPROT_CFG_E_UNPROVISIONED:
        return "E_UNPROVISIONED";
    case DSPPROT_CFG_E_PROTECT:
        return "E_PROTECT";
    default:
        return "E_UNKNOWN";
    }
}
