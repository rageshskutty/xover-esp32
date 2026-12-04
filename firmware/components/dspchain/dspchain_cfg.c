/*
 * JSON configuration parser (ADR 0020). Core 0 only.
 * Bounds follow configs/schema.json; semantic rules follow semantic_errors()
 * in tools/check.py. Configuration content is never logged (AGENTS X2).
 */
#include "dspchain_cfg.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "cJSON.h"

/* configs/schema.json bounds */
#define CFG_VERSION          1.0
#define CFG_FS_HZ            48000.0
#define CFG_MAX_PRE          6U
#define CFG_MAX_OUTPUTS      8U
#define CFG_MAX_MIX          8U
#define CFG_MAX_FILTERS      16U
#define CFG_MAX_WEIGHTING    4U
#define CFG_MAX_LINKS        4U
#define CFG_MIN_LINK         2U
#define CFG_MAX_LINK         8U
#define CFG_MAX_PROT         8U
#define CFG_MAX_THERMAL      2U
#define CFG_ID_MAX_LEN       31U
#define CFG_SLOT_MAX         31.0
#define CFG_F_MIN_HZ         20.0
#define CFG_F_MAX_HZ         21600.0   /* exclusive */
#define CFG_Q_MIN            0.1
#define CFG_Q_MAX            20.0
#define CFG_FGAIN_MIN_DB     (-24.0)
#define CFG_FGAIN_MAX_DB     12.0
#define CFG_WEIGHT_ABS_MAX   4.0
#define CFG_OGAIN_MIN_DB     (-60.0)
#define CFG_OGAIN_MAX_DB     12.0
#define CFG_DELAY_MAX        960.0
#define CFG_PEAK_GAIN_MAX_DB 24.0 /* ADR 0017 (amended 2026-12-04) */
#define CFG_DBFS_MIN         (-120.0)
#define CFG_DBFS_MAX         0.0
#define CFG_RELEASE_MIN_MS   20.0
#define CFG_RELEASE_MAX_MS   5000.0
#define CFG_HOLD_MAX_MS      100.0
#define CFG_TAU_MIN_MS       100.0
#define CFG_TAU_MAX_MS       60000.0
#define CFG_MAX_KEYS         8U

typedef dspchain_cfg_err_t err_t;

static const char *const k_channels[DSPCHAIN_MAX_INPUTS] = {
    "L", "R", "C", "LFE", "SL", "SR"
};

static const char *const k_ftypes[] = {
    "lp1", "hp1", "lp2", "hp2", "peq", "lshelf", "hshelf", "ap1", "ap2", "notch", "lt"
};
#define CFG_N_FTYPES (sizeof k_ftypes / sizeof k_ftypes[0])

/* ---------- lexical pre-scan: depth, number grammar, control chars ---------- */

static bool is_digit(char c) { return c >= '0' && c <= '9'; }

/* Validates one JSON number starting at s[*i]; advances *i past it. */
static bool scan_number(const char *s, size_t len, size_t *i)
{
    size_t p = *i;
    if (p < len && s[p] == '-') p++;
    if (p >= len || !is_digit(s[p])) return false;
    if (s[p] == '0') {
        p++;
    } else {
        while (p < len && is_digit(s[p])) p++;
    }
    if (p < len && s[p] == '.') {
        p++;
        if (p >= len || !is_digit(s[p])) return false;
        while (p < len && is_digit(s[p])) p++;
    }
    if (p < len && (s[p] == 'e' || s[p] == 'E')) {
        p++;
        if (p < len && (s[p] == '+' || s[p] == '-')) p++;
        if (p >= len || !is_digit(s[p])) return false;
        while (p < len && is_digit(s[p])) p++;
    }
    *i = p;
    return true;
}

static bool prescan(const char *s, size_t len)
{
    size_t depth = 0;
    bool in_str = false;
    size_t i = 0;
    while (i < len) {
        const char c = s[i];
        if (c == '\0') return false;
        if (in_str) {
            if ((unsigned char)c < 0x20U) return false;
            if (c == '\\') {
                i += 2U;
                continue;
            }
            if (c == '"') in_str = false;
            i++;
            continue;
        }
        if (c == '"') {
            in_str = true;
        } else if (c == '{' || c == '[') {
            if (++depth > DSPCHAIN_CFG_MAX_DEPTH) return false;
        } else if (c == '}' || c == ']') {
            if (depth == 0U) return false;
            depth--;
        } else if (c == '-' || is_digit(c)) {
            if (!scan_number(s, len, &i)) return false;
            if (i < len && (s[i] == '.' || s[i] == 'e' || s[i] == 'E' ||
                            s[i] == '+' || s[i] == '-' || is_digit(s[i]))) {
                return false;
            }
            continue;
        } else if (c == '+') {
            return false;
        }
        i++;
    }
    return !in_str;
}

static bool only_ws(const char *p, const char *end)
{
    for (; p < end; p++) {
        if (*p != ' ' && *p != '\t' && *p != '\n' && *p != '\r') return false;
    }
    return true;
}

/* ---------- object key checking ---------- */

/* Each key of obj must be one of names[0..n) and appear at most once; every
 * bit of required must be present. found[i] receives the item or NULL. */
static bool obj_keys(const cJSON *obj, const char *const *names, size_t n,
                     uint32_t required, const cJSON **found)
{
    if (!cJSON_IsObject(obj)) return false;
    for (size_t k = 0; k < n; k++) found[k] = NULL;
    uint32_t seen = 0;
    for (const cJSON *it = obj->child; it != NULL; it = it->next) {
        size_t k = 0;
        while (k < n && strcmp(it->string, names[k]) != 0) k++;
        if (k == n) return false;
        const uint32_t bit = 1U << k;
        if ((seen & bit) != 0U) return false;
        seen |= bit;
        found[k] = it;
    }
    return (seen & required) == required;
}

/* ---------- typed getters ---------- */

static bool num_in(const cJSON *it, double lo, double hi, double *v)
{
    if (!cJSON_IsNumber(it) || !isfinite(it->valuedouble)) return false;
    if (it->valuedouble < lo || it->valuedouble > hi) return false;
    *v = it->valuedouble;
    return true;
}

static bool num_max(const cJSON *it, double hi)
{
    return cJSON_IsNumber(it) && isfinite(it->valuedouble) &&
           it->valuedouble <= hi;
}

static bool int_in(const cJSON *it, double lo, double hi, uint32_t *v)
{
    double d = 0.0;
    if (!num_in(it, lo, hi, &d)) return false;
    if (floor(d) != d) return false;
    *v = (uint32_t)d;
    return true;
}

static bool channel_of(const cJSON *it, uint8_t *ch)
{
    if (!cJSON_IsString(it)) return false;
    for (uint8_t k = 0; k < DSPCHAIN_MAX_INPUTS; k++) {
        if (strcmp(it->valuestring, k_channels[k]) == 0) {
            *ch = k;
            return true;
        }
    }
    return false;
}

static bool id_ok(const cJSON *it)
{
    if (!cJSON_IsString(it)) return false;
    const char *s = it->valuestring;
    const size_t n = strlen(s);
    if (n == 0U || n > CFG_ID_MAX_LEN) return false;
    for (size_t k = 0; k < n; k++) {
        const char c = s[k];
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                        is_digit(c) || c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
}

static size_t array_len(const cJSON *arr)
{
    size_t n = 0;
    for (const cJSON *it = arr->child; it != NULL; it = it->next) n++;
    return n;
}

static bool array_in(const cJSON *it, size_t lo, size_t hi, size_t *n)
{
    if (!cJSON_IsArray(it)) return false;
    *n = array_len(it);
    return *n >= lo && *n <= hi;
}

/* ---------- schema pieces ---------- */

/* fp_hz and qp (ADR 0036) are required for lt and rejected on every other type. */
enum { F_TYPE, F_F, F_Q, F_GAIN, F_FP, F_QP, F_N };
static const char *const k_filter_keys[F_N] = {
    "type", "f_hz", "q", "gain_db", "fp_hz", "qp"
};
#define F_BASE_KEYS ((1U << F_TYPE) | (1U << F_F) | (1U << F_Q) | (1U << F_GAIN))

/* allow_lt is false for protection weighting: the detector never takes an lt. */
static bool parse_filter(const cJSON *o, dspchain_filter_t *f, bool allow_lt)
{
    const cJSON *k[F_N];
    if (!obj_keys(o, k_filter_keys, F_N, F_BASE_KEYS, k)) return false;
    if (!cJSON_IsString(k[F_TYPE])) return false;
    size_t t = 0;
    while (t < CFG_N_FTYPES && strcmp(k[F_TYPE]->valuestring, k_ftypes[t]) != 0) t++;
    if (t == CFG_N_FTYPES) return false;
    f->type = (dspchain_ftype_t)t;
    if (!num_in(k[F_F], CFG_F_MIN_HZ, CFG_F_MAX_HZ, &f->f_hz)) return false;
    if (f->f_hz >= CFG_F_MAX_HZ) return false;
    if (!num_in(k[F_Q], CFG_Q_MIN, CFG_Q_MAX, &f->q)) return false;
    if (!num_in(k[F_GAIN], CFG_FGAIN_MIN_DB, CFG_FGAIN_MAX_DB, &f->gain_db)) return false;
    f->fp_hz = 0.0;
    f->qp = 0.0;
    if (f->type != DSPCHAIN_F_LT) {
        return k[F_FP] == NULL && k[F_QP] == NULL;
    }
    if (!allow_lt || k[F_FP] == NULL || k[F_QP] == NULL) return false;
    if (!num_in(k[F_FP], CFG_F_MIN_HZ, CFG_F_MAX_HZ, &f->fp_hz)) return false;
    if (f->fp_hz >= CFG_F_MAX_HZ) return false;
    return num_in(k[F_QP], CFG_Q_MIN, CFG_Q_MAX, &f->qp);
}

/* filters array (max entries `max`) into f[]; *n gets the count. */
static bool parse_filters(const cJSON *arr, size_t max, dspchain_filter_t *f,
                          uint8_t *n, bool allow_lt)
{
    size_t cnt = 0;
    if (!array_in(arr, 0U, max, &cnt)) return false;
    size_t i = 0;
    for (const cJSON *it = arr->child; it != NULL; it = it->next, i++) {
        if (!parse_filter(it, &f[i], allow_lt)) return false;
    }
    *n = (uint8_t)cnt;
    return true;
}

enum { P_CH, P_FILT, P_N };
static const char *const k_pre_keys[P_N] = { "channel", "filters" };

enum { M_CH, M_W, M_N };
static const char *const k_mix_keys[M_N] = { "channel", "weight" };

enum { O_ID, O_SLOT, O_IN, O_FILT, O_GAIN, O_POL, O_DELAY, O_N };
static const char *const k_out_keys[O_N] = {
    "id", "slot", "in", "filters", "gain_db", "polarity", "delay_samples"
};

/* Output with its schema slot range (0..31); hardware range checked later. */
typedef struct {
    const char *id;
    uint32_t slot;
} out_meta_t;

static bool parse_output(const cJSON *o, dspchain_out_cfg_t *out,
                         out_meta_t *meta)
{
    const cJSON *k[O_N];
    if (!obj_keys(o, k_out_keys, O_N, (1U << O_N) - 1U, k)) return false;
    if (!id_ok(k[O_ID])) return false;
    meta->id = k[O_ID]->valuestring;
    if (!int_in(k[O_SLOT], 0.0, CFG_SLOT_MAX, &meta->slot)) return false;

    size_t n_in = 0;
    if (!array_in(k[O_IN], 1U, CFG_MAX_MIX, &n_in)) return false;
    size_t i = 0;
    for (const cJSON *it = k[O_IN]->child; it != NULL; it = it->next, i++) {
        const cJSON *m[M_N];
        if (!obj_keys(it, k_mix_keys, M_N, (1U << M_N) - 1U, m)) return false;
        if (!channel_of(m[M_CH], &out->in[i].channel)) return false;
        if (!num_in(m[M_W], -CFG_WEIGHT_ABS_MAX, CFG_WEIGHT_ABS_MAX,
                    &out->in[i].weight)) {
            return false;
        }
        if (out->in[i].weight == 0.0) return false; /* schema: not const 0 */
    }
    out->n_in = (uint8_t)n_in;

    if (!parse_filters(k[O_FILT], CFG_MAX_FILTERS, out->filters,
                       &out->n_filters, true)) {
        return false;
    }
    if (!num_in(k[O_GAIN], CFG_OGAIN_MIN_DB, CFG_OGAIN_MAX_DB, &out->gain_db)) {
        return false;
    }
    double pol = 0.0;
    if (!num_in(k[O_POL], -1.0, 1.0, &pol)) return false;
    if (pol != 1.0 && pol != -1.0) return false;
    out->polarity = (pol > 0.0) ? (int8_t)1 : (int8_t)-1;
    uint32_t delay = 0;
    if (!int_in(k[O_DELAY], 0.0, CFG_DELAY_MAX, &delay)) return false;
    out->delay_samples = (uint16_t)delay;
    return true;
}

/* Protection block: schema only. Adds the weighting filter count to *biquads. */
enum { PO_ID, PO_W, PO_PEAK, PO_HOLD, PO_TH, PO_REL, PO_CEIL, PO_CAP, PO_N };
static const char *const k_prot_out_keys[PO_N] = {
    "id", "weighting", "peak_threshold_dbfs", "hold_ms", "thermal",
    "release_ms", "ceiling_dbfs", "peak_gain_cap_db"
};
#define PO_REQUIRED ((1U << PO_N) - 1U - (1U << PO_CAP))

enum { TH_THR, TH_TAU, TH_N };
static const char *const k_thermal_keys[TH_N] = { "rms_threshold_dbfs", "rms_tau_ms" };

static const char *const k_weighting_keys[1] = { "filters" };
static const char *const k_protection_keys[1] = { "outputs" };

static bool check_protection(const cJSON *p, size_t *biquads)
{
    const cJSON *top[1];
    if (!obj_keys(p, k_protection_keys, 1U, 1U, top)) return false;
    size_t n = 0;
    if (!array_in(top[0], 1U, CFG_MAX_PROT, &n)) return false;
    for (const cJSON *rec = top[0]->child; rec != NULL; rec = rec->next) {
        const cJSON *k[PO_N];
        double v = 0.0;
        if (!obj_keys(rec, k_prot_out_keys, PO_N, PO_REQUIRED, k)) return false;
        if (!id_ok(k[PO_ID])) return false;

        const cJSON *w[1];
        if (!obj_keys(k[PO_W], k_weighting_keys, 1U, 1U, w)) return false;
        dspchain_filter_t wf[CFG_MAX_WEIGHTING];
        uint8_t nw = 0;
        if (!parse_filters(w[0], CFG_MAX_WEIGHTING, wf, &nw, false)) return false;
        *biquads += nw;

        if (!num_in(k[PO_PEAK], CFG_DBFS_MIN, CFG_DBFS_MAX, &v)) return false;
        if (!num_in(k[PO_HOLD], 0.0, CFG_HOLD_MAX_MS, &v)) return false;
        if (!num_in(k[PO_REL], CFG_RELEASE_MIN_MS, CFG_RELEASE_MAX_MS, &v)) return false;
        if (!num_in(k[PO_CEIL], CFG_DBFS_MIN, CFG_DBFS_MAX, &v)) return false;
        if (k[PO_CAP] != NULL && !num_max(k[PO_CAP], CFG_PEAK_GAIN_MAX_DB)) return false;

        size_t nt = 0;
        if (!array_in(k[PO_TH], 1U, CFG_MAX_THERMAL, &nt)) return false;
        for (const cJSON *st = k[PO_TH]->child; st != NULL; st = st->next) {
            const cJSON *t[TH_N];
            if (!obj_keys(st, k_thermal_keys, TH_N, (1U << TH_N) - 1U, t)) return false;
            if (!num_in(t[TH_THR], CFG_DBFS_MIN, CFG_DBFS_MAX, &v)) return false;
            if (!num_in(t[TH_TAU], CFG_TAU_MIN_MS, CFG_TAU_MAX_MS, &v)) return false;
        }
    }
    return true;
}

static bool check_links(const cJSON *l)
{
    size_t n = 0;
    if (!array_in(l, 0U, CFG_MAX_LINKS, &n)) return false;
    for (const cJSON *g = l->child; g != NULL; g = g->next) {
        if (!array_in(g, CFG_MIN_LINK, CFG_MAX_LINK, &n)) return false;
        for (const cJSON *id = g->child; id != NULL; id = id->next) {
            if (!id_ok(id)) return false;
        }
    }
    return true;
}

/* ---------- top level ---------- */

enum { T_V, T_FS, T_IN, T_PRE, T_OUT, T_PROT, T_PEAK, T_LINKS, T_N };
static const char *const k_top_keys[T_N] = {
    "v", "fs", "inputs", "pre", "outputs", "protection",
    "peak_gain_limit_db", "links"
};
#define T_REQUIRED ((1U << T_V) | (1U << T_FS) | (1U << T_IN) | (1U << T_OUT))

static err_t convert(const cJSON *root, dspchain_cfg_t *cfg)
{
    const cJSON *k[T_N];
    double v = 0.0;
    if (!obj_keys(root, k_top_keys, T_N, T_REQUIRED, k)) return DSPCHAIN_CFG_E_SCHEMA;
    if (!num_in(k[T_V], CFG_VERSION, CFG_VERSION, &v)) return DSPCHAIN_CFG_E_SCHEMA;
    if (!num_in(k[T_FS], CFG_FS_HZ, CFG_FS_HZ, &v)) return DSPCHAIN_CFG_E_SCHEMA;

    /* inputs: 1..6 unique channel names */
    size_t n = 0;
    if (!array_in(k[T_IN], 1U, DSPCHAIN_MAX_INPUTS, &n)) return DSPCHAIN_CFG_E_SCHEMA;
    uint32_t declared = 0;
    for (const cJSON *it = k[T_IN]->child; it != NULL; it = it->next) {
        uint8_t ch = 0;
        if (!channel_of(it, &ch)) return DSPCHAIN_CFG_E_SCHEMA;
        if ((declared & (1U << ch)) != 0U) return DSPCHAIN_CFG_E_SCHEMA;
        declared |= 1U << ch;
        cfg->inputs[cfg->n_inputs++] = ch;
    }

    /* pre: schema first; semantic rules after the whole schema passes */
    if (k[T_PRE] != NULL) {
        if (!array_in(k[T_PRE], 0U, CFG_MAX_PRE, &n)) return DSPCHAIN_CFG_E_SCHEMA;
        for (const cJSON *it = k[T_PRE]->child; it != NULL; it = it->next) {
            dspchain_pre_t *p = &cfg->pre[cfg->n_pre++];
            const cJSON *pk[P_N];
            if (!obj_keys(it, k_pre_keys, P_N, (1U << P_N) - 1U, pk)) return DSPCHAIN_CFG_E_SCHEMA;
            if (!channel_of(pk[P_CH], &p->channel)) return DSPCHAIN_CFG_E_SCHEMA;
            if (!parse_filters(pk[P_FILT], CFG_MAX_FILTERS, p->f, &p->n, true)) return DSPCHAIN_CFG_E_SCHEMA;
        }
    }

    /* outputs: schema allows 8; only the first DSPCHAIN_MAX_OUTPUTS are stored */
    size_t n_out = 0;
    if (!array_in(k[T_OUT], 1U, CFG_MAX_OUTPUTS, &n_out)) return DSPCHAIN_CFG_E_SCHEMA;
    out_meta_t meta[CFG_MAX_OUTPUTS];
    dspchain_out_cfg_t spare;
    size_t i = 0;
    for (const cJSON *it = k[T_OUT]->child; it != NULL; it = it->next, i++) {
        dspchain_out_cfg_t *o = (i < DSPCHAIN_MAX_OUTPUTS) ? &cfg->out[i] : &spare;
        memset(o, 0, sizeof *o);
        if (!parse_output(it, o, &meta[i])) return DSPCHAIN_CFG_E_SCHEMA;
    }

    size_t biquads = 0;
    if (k[T_PROT] != NULL && !check_protection(k[T_PROT], &biquads)) return DSPCHAIN_CFG_E_SCHEMA;
    if (k[T_PEAK] != NULL && !num_max(k[T_PEAK], CFG_PEAK_GAIN_MAX_DB)) return DSPCHAIN_CFG_E_SCHEMA;
    if (k[T_LINKS] != NULL && !check_links(k[T_LINKS])) return DSPCHAIN_CFG_E_SCHEMA;

    /* semantic rules (check.py semantic_errors, chain part) */
    uint32_t pre_seen = 0;
    for (uint8_t p = 0; p < cfg->n_pre; p++) {
        const uint32_t bit = 1U << cfg->pre[p].channel;
        if ((pre_seen & bit) != 0U || (declared & bit) == 0U) return DSPCHAIN_CFG_E_SCHEMA;
        pre_seen |= bit;
        biquads += cfg->pre[p].n;
    }
    for (size_t a = 0; a < n_out; a++) {
        for (size_t b = a + 1U; b < n_out; b++) {
            if (strcmp(meta[a].id, meta[b].id) == 0) return DSPCHAIN_CFG_E_SCHEMA;
            if (meta[a].slot == meta[b].slot) return DSPCHAIN_CFG_E_SCHEMA;
        }
    }
    for (const cJSON *it = k[T_OUT]->child; it != NULL; it = it->next) {
        const cJSON *mix = cJSON_GetObjectItemCaseSensitive(it, "in");
        uint32_t seen = 0;
        for (const cJSON *m = mix->child; m != NULL; m = m->next) {
            uint8_t ch = 0;
            (void)channel_of(cJSON_GetObjectItemCaseSensitive(m, "channel"), &ch);
            const uint32_t bit = 1U << ch;
            if ((declared & bit) == 0U || (seen & bit) != 0U) return DSPCHAIN_CFG_E_SCHEMA;
            seen |= bit;
        }
        biquads += array_len(cJSON_GetObjectItemCaseSensitive(it, "filters"));
    }
    if (biquads > DSPCHAIN_CFG_MAX_BIQUADS) return DSPCHAIN_CFG_E_RESOURCE;

    /* hardware: six DAC slots (ADR 0018), one output per slot */
    if (n_out > DSPCHAIN_MAX_OUTPUTS) return DSPCHAIN_CFG_E_RESOURCE;
    for (size_t a = 0; a < n_out; a++) {
        if (meta[a].slot >= DSPCHAIN_NUM_SLOTS) return DSPCHAIN_CFG_E_RESOURCE;
        cfg->out[a].slot = (uint8_t)meta[a].slot;
    }
    cfg->n_outputs = (uint8_t)n_out;
    return DSPCHAIN_CFG_OK;
}

dspchain_cfg_err_t dspchain_cfg_parse(const char *json, size_t len,
                                      dspchain_cfg_t *out)
{
    if (json == NULL || out == NULL) return DSPCHAIN_CFG_E_PARAM;
    memset(out, 0, sizeof *out);
    if (len == 0U || len > DSPCHAIN_CFG_MAX_BODY) return DSPCHAIN_CFG_E_SCHEMA;
    if (!prescan(json, len)) return DSPCHAIN_CFG_E_SCHEMA;

    const char *end = NULL;
    cJSON *root = cJSON_ParseWithLengthOpts(json, len, &end, 0);
    if (root == NULL) return DSPCHAIN_CFG_E_SCHEMA; /* syntax or allocation */
    err_t rc = DSPCHAIN_CFG_OK;
    if (end == NULL || end < json || !only_ws(end, json + len)) {
        rc = DSPCHAIN_CFG_E_SCHEMA;
    } else {
        rc = convert(root, out);
    }
    cJSON_Delete(root);
    if (rc != DSPCHAIN_CFG_OK) memset(out, 0, sizeof *out);
    return rc;
}

const char *dspchain_cfg_err_str(dspchain_cfg_err_t e)
{
    switch (e) {
    case DSPCHAIN_CFG_OK:         return "OK";
    case DSPCHAIN_CFG_E_PARAM:    return "E_PARAM";
    case DSPCHAIN_CFG_E_SCHEMA:   return "E_SCHEMA";
    case DSPCHAIN_CFG_E_RESOURCE: return "E_RESOURCE";
    default:                      return "E_UNKNOWN";
    }
}
