/*
 * Protection block extraction and the ADR 0014 P1 lock comparison. Core 0.
 * No logging: protection values must never reach a log (ADR 0014 P3).
 */
#include "prot_block.h"

#include <math.h>
#include <string.h>

#include "cJSON.h"

static const char *const k_ftypes[] = {
    "lp1", "hp1", "lp2", "hp2", "peq", "lshelf", "hshelf", "ap1", "ap2", "notch"
};
#define N_FTYPES (sizeof(k_ftypes) / sizeof(k_ftypes[0]))

static bool get_num(const cJSON *obj, const char *key, double *v)
{
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!cJSON_IsNumber(it) || !isfinite(it->valuedouble)) {
        return false;
    }
    *v = it->valuedouble;
    return true;
}

static bool get_filter(const cJSON *o, dspchain_filter_t *f)
{
    const cJSON *t = cJSON_GetObjectItemCaseSensitive(o, "type");
    if (!cJSON_IsObject(o) || !cJSON_IsString(t) || t->valuestring == NULL) {
        return false;
    }
    bool found = false;
    for (size_t i = 0U; i < N_FTYPES; i++) {
        if (strcmp(t->valuestring, k_ftypes[i]) == 0) {
            f->type = (dspchain_ftype_t)i;
            found = true;
        }
    }
    return found && get_num(o, "f_hz", &f->f_hz) && get_num(o, "q", &f->q) &&
           get_num(o, "gain_db", &f->gain_db);
}

static bool get_output(const cJSON *o, prot_output_t *p)
{
    if (!cJSON_IsObject(o)) {
        return false;
    }
    const cJSON *id = cJSON_GetObjectItemCaseSensitive(o, "id");
    if (!cJSON_IsString(id) || id->valuestring == NULL) {
        return false;
    }
    const size_t id_len = strlen(id->valuestring);
    if (id_len == 0U || id_len > PROT_ID_MAX) {
        return false;
    }
    memcpy(p->id, id->valuestring, id_len);
    p->id[id_len] = '\0';

    const cJSON *w = cJSON_GetObjectItemCaseSensitive(o, "weighting");
    const cJSON *wf = cJSON_GetObjectItemCaseSensitive(w, "filters");
    if (!cJSON_IsArray(wf)) {
        return false;
    }
    const int nw = cJSON_GetArraySize(wf);
    if (nw < 0 || nw > (int)PROT_MAX_WEIGHTING) {
        return false;
    }
    p->n_weighting = (uint8_t)nw;
    for (int i = 0; i < nw; i++) {
        if (!get_filter(cJSON_GetArrayItem(wf, i), &p->weighting[i])) {
            return false;
        }
    }

    const cJSON *th = cJSON_GetObjectItemCaseSensitive(o, "thermal");
    if (!cJSON_IsArray(th)) {
        return false;
    }
    const int nt = cJSON_GetArraySize(th);
    if (nt < 1 || nt > (int)PROT_MAX_THERMAL) {
        return false;
    }
    p->n_thermal = (uint8_t)nt;
    for (int i = 0; i < nt; i++) {
        const cJSON *st = cJSON_GetArrayItem(th, i);
        if (!get_num(st, "rms_threshold_dbfs", &p->thermal[i].rms_threshold_dbfs) ||
            !get_num(st, "rms_tau_ms", &p->thermal[i].rms_tau_ms)) {
            return false;
        }
    }

    if (cJSON_GetObjectItemCaseSensitive(o, "peak_gain_cap_db") == NULL) {
        p->peak_gain_cap_db = PROT_PEAK_GAIN_CAP_DEFAULT_DB;
    } else if (!get_num(o, "peak_gain_cap_db", &p->peak_gain_cap_db)) {
        return false;
    }
    return get_num(o, "peak_threshold_dbfs", &p->peak_threshold_dbfs) &&
           get_num(o, "hold_ms", &p->hold_ms) &&
           get_num(o, "release_ms", &p->release_ms) &&
           get_num(o, "ceiling_dbfs", &p->ceiling_dbfs);
}

prot_err_t prot_block_from_json(const char *json, size_t len, prot_block_t *out)
{
    if (out == NULL) {
        return PROT_E_PARAM;
    }
    memset(out, 0, sizeof(*out));
    if (json == NULL || len == 0U) {
        return PROT_E_PARAM;
    }
    cJSON *root = cJSON_ParseWithLength(json, len);
    if (root == NULL) {
        return PROT_E_SCHEMA;
    }
    prot_err_t rc = PROT_OK;
    const cJSON *prot = cJSON_GetObjectItemCaseSensitive(root, "protection");
    const cJSON *outs = cJSON_GetObjectItemCaseSensitive(prot, "outputs");
    if (!cJSON_IsObject(root)) {
        rc = PROT_E_SCHEMA;
    } else if (prot == NULL) {
        rc = PROT_E_ABSENT;
    } else if (!cJSON_IsArray(outs)) {
        rc = PROT_E_SCHEMA;
    } else {
        const int n = cJSON_GetArraySize(outs);
        if (n < 1 || n > (int)PROT_MAX_OUTPUTS) {
            rc = PROT_E_SCHEMA;
        } else {
            out->n_outputs = (uint8_t)n;
            for (int i = 0; i < n && rc == PROT_OK; i++) {
                if (!get_output(cJSON_GetArrayItem(outs, i), &out->out[i])) {
                    rc = PROT_E_SCHEMA;
                }
            }
            for (int i = 0; i < n && rc == PROT_OK; i++) {
                for (int j = i + 1; j < n; j++) {
                    if (strcmp(out->out[i].id, out->out[j].id) == 0) {
                        rc = PROT_E_SCHEMA;
                    }
                }
            }
        }
    }
    cJSON_Delete(root);
    if (rc != PROT_OK) {
        memset(out, 0, sizeof(*out));
    }
    return rc;
}

static bool filter_equal(const dspchain_filter_t *a, const dspchain_filter_t *b)
{
    return a->type == b->type && a->f_hz == b->f_hz && a->q == b->q && a->gain_db == b->gain_db;
}

static bool output_equal(const prot_output_t *a, const prot_output_t *b)
{
    if (strcmp(a->id, b->id) != 0 || a->n_weighting != b->n_weighting ||
        a->n_thermal != b->n_thermal || a->n_weighting > PROT_MAX_WEIGHTING ||
        a->n_thermal > PROT_MAX_THERMAL) {
        return false;
    }
    for (uint8_t i = 0U; i < a->n_weighting; i++) {
        if (!filter_equal(&a->weighting[i], &b->weighting[i])) {
            return false;
        }
    }
    for (uint8_t i = 0U; i < a->n_thermal; i++) {
        if (a->thermal[i].rms_threshold_dbfs != b->thermal[i].rms_threshold_dbfs ||
            a->thermal[i].rms_tau_ms != b->thermal[i].rms_tau_ms) {
            return false;
        }
    }
    return a->peak_threshold_dbfs == b->peak_threshold_dbfs && a->hold_ms == b->hold_ms &&
           a->release_ms == b->release_ms && a->ceiling_dbfs == b->ceiling_dbfs &&
           a->peak_gain_cap_db == b->peak_gain_cap_db;
}

bool prot_block_equal(const prot_block_t *a, const prot_block_t *b)
{
    if (a == NULL || b == NULL || a->n_outputs != b->n_outputs ||
        a->n_outputs == 0U || a->n_outputs > PROT_MAX_OUTPUTS) {
        return false;
    }
    /* Per output id; ids are unique, so a one-to-one match is a set match. */
    for (uint8_t i = 0U; i < a->n_outputs; i++) {
        bool matched = false;
        for (uint8_t j = 0U; j < b->n_outputs && !matched; j++) {
            if (strcmp(a->out[i].id, b->out[j].id) == 0) {
                matched = output_equal(&a->out[i], &b->out[j]);
                if (!matched) {
                    return false;
                }
            }
        }
        if (!matched) {
            return false;
        }
    }
    return true;
}

prot_err_t prot_block_check_locked(const prot_block_t *committed, const prot_block_t *candidate)
{
    if (candidate == NULL) {
        return PROT_E_PARAM;
    }
    if (committed == NULL || !prot_block_equal(committed, candidate)) {
        return PROT_E_PROTECT_LOCKED;
    }
    return PROT_OK;
}

const char *prot_err_str(prot_err_t e)
{
    switch (e) {
    case PROT_OK:               return "OK";
    case PROT_E_PARAM:          return "E_PARAM";
    case PROT_E_ABSENT:         return "E_ABSENT";
    case PROT_E_SCHEMA:         return "E_SCHEMA";
    case PROT_E_PROTECT_LOCKED: return "E_PROTECT_LOCKED";
    default:                    return "E_UNKNOWN";
    }
}
