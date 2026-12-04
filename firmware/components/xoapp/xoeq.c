#include "xoeq.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define KEY_ON        "on"
#define KEY_STYLE     "style"
#define KEY_SUB       "sub"
#define KEY_PEQ       "peq"
#define KEY_F         "f"
#define KEY_Q         "q"
#define KEY_G         "g"
#define EQ_KEYS_MAX   16U        /* 12 known keys; more is a malformed object */
#define BAND_KEYS     4U         /* on, f, q, g */
#define BAND_ALL      0xFU       /* the bits of all four */
#define INT_TOL       1e-6       /* a JSON number counts as whole when this close */
#define CHECK_XOR     0xA5U      /* an all-zero record is not valid */
#define DEFAULT_F_HZ  1000.0
#define DEFAULT_Q     1.0
#define BAND_TEXT_MAX 64U
#define NUM_TEXT_MAX  16U

/* Bits of the seen-key mask: the eight characters first, then these. */
#define BIT_ON    (1U << USEREQ_N_CHARS)
#define BIT_STYLE (1U << (USEREQ_N_CHARS + 1U))
#define BIT_SUB   (1U << (USEREQ_N_CHARS + 2U))
#define BIT_PEQ   (1U << (USEREQ_N_CHARS + 3U))

static const char *const STYLE_NAMES[XOEQ_N_STYLES] = {"flat", "warm", "voice", "bright", "bass", "night",
                                                       "custom"};
static const char *const CHAR_NAMES[USEREQ_N_CHARS] = {"rumble",   "punch",    "body",      "boxiness",
                                                       "mids",     "presence", "sibilance", "air"};

/* Presets (docs/requirements.md "Styles"); starting points for listening tests, order of usereq_char_t:
 * rumble, punch, body, boxiness, mids, presence, sibilance, air. */
static const int8_t STYLE_STEPS[XOEQ_CUSTOM][USEREQ_N_CHARS] = {
    {0, 0, 0, 0, 0, 0, 0, 0},       /* flat */
    {0, 1, 1, 0, 0, 0, 0, -1},      /* warm: more Body and Punch, less Air */
    {0, 0, -1, -1, 0, 2, -1, 0},    /* clear voice: Presence up, Body and Boxiness down, Sibilance guard */
    {0, 0, 0, 0, 0, 1, 0, 2},       /* bright: more Air, a little more Presence */
    {2, 1, 0, 0, 0, 0, 0, 0},       /* bass+: more Rumble and Punch */
    {-1, 0, -1, -1, 0, 2, -1, 0},   /* night: Rumble down plus clear voice */
};
static const int8_t STYLE_SUB[XOEQ_CUSTOM] = {0, 0, 0, 0, 0, -2};   /* night: Sub level -6 dB */

/* true and *out when x is within INT_TOL of a whole number in [lo, hi]. */
static bool whole_in(double x, int32_t lo, int32_t hi, int32_t *out)
{
    if (!(x >= (double)lo - INT_TOL && x <= (double)hi + INT_TOL)) {
        return false;
    }
    const double r = round(x);
    if (fabs(x - r) > INT_TOL) {
        return false;
    }
    *out = (int32_t)r;
    return true;
}

static bool band_valid(const usereq_peq_t *b)
{
    int32_t v = 0;
    return whole_in(b->f_hz, (int32_t)USEREQ_PEQ_F_MIN_HZ, (int32_t)USEREQ_PEQ_F_MAX_HZ, &v) &&
           whole_in(b->q * (double)XOEQ_Q_SCALE, (int32_t)(USEREQ_PEQ_Q_MIN * XOEQ_Q_SCALE),
                    (int32_t)(USEREQ_PEQ_Q_MAX * XOEQ_Q_SCALE), &v) &&
           whole_in(b->gain_db * (double)XOEQ_G_SCALE, (int32_t)(USEREQ_PEQ_GAIN_MIN_DB * XOEQ_G_SCALE),
                    (int32_t)(USEREQ_PEQ_GAIN_MAX_DB * XOEQ_G_SCALE), &v);
}

static bool steps_equal(const int8_t a[USEREQ_N_CHARS], const int8_t b[USEREQ_N_CHARS])
{
    return memcmp(a, b, USEREQ_N_CHARS) == 0;
}

void xoeq_default(xoeq_t *e)
{
    usereq_settings_flat(&e->s);
    e->style = XOEQ_FLAT;
}

const char *xoeq_style_name(xoeq_style_t st)
{
    return ((uint32_t)st < (uint32_t)XOEQ_N_STYLES) ? STYLE_NAMES[st] : "";
}

const char *xoeq_char_name(usereq_char_t c)
{
    return ((uint32_t)c < USEREQ_N_CHARS) ? CHAR_NAMES[c] : "";
}

bool xoeq_style_steps(xoeq_style_t st, int8_t step[USEREQ_N_CHARS], int8_t *sub)
{
    if ((uint32_t)st >= (uint32_t)XOEQ_CUSTOM || step == NULL || sub == NULL) {
        return false;
    }
    (void)memcpy(step, STYLE_STEPS[st], USEREQ_N_CHARS);
    *sub = STYLE_SUB[st];
    return true;
}

bool xoeq_valid(const xoeq_t *e)
{
    if (e == NULL || (uint32_t)e->style >= (uint32_t)XOEQ_N_STYLES || e->s.sub_step < USEREQ_SUB_OFF ||
        e->s.sub_step > USEREQ_SUB_MAX) {
        return false;
    }
    for (uint32_t i = 0U; i < USEREQ_N_CHARS; i++) {
        if (e->s.step[i] < USEREQ_STEP_MIN || e->s.step[i] > USEREQ_STEP_MAX) {
            return false;
        }
    }
    for (uint32_t i = 0U; i < USEREQ_N_PEQ; i++) {
        if (!band_valid(&e->s.peq[i])) {
            return false;
        }
    }
    if (e->style != XOEQ_CUSTOM) {   /* a preset label must match its steps */
        return steps_equal(e->s.step, STYLE_STEPS[e->style]) && e->s.sub_step == STYLE_SUB[e->style];
    }
    return true;
}

/* ---- parse ---- */

static xoeq_err_t parse_whole(const cJSON *it, int32_t lo, int32_t hi, int8_t *out)
{
    if (!cJSON_IsNumber(it)) {
        return XOEQ_E_SCHEMA;
    }
    int32_t v = 0;
    if (!whole_in(it->valuedouble, lo, hi, &v)) {
        return XOEQ_E_RANGE;
    }
    *out = (int8_t)v;   /* lo..hi are inside int8_t for every caller */
    return XOEQ_OK;
}

static xoeq_err_t parse_band(const cJSON *obj, usereq_peq_t *b)
{
    if (!cJSON_IsObject(obj)) {
        return XOEQ_E_SCHEMA;
    }
    uint32_t seen = 0U;
    xoeq_err_t rc = XOEQ_OK;
    /* Bounded: an unknown or duplicate key ends the loop, so it runs at most BAND_KEYS + 1 times. */
    for (const cJSON *it = obj->child; it != NULL && rc == XOEQ_OK; it = it->next) {
        uint32_t bit = 0U;
        if (it->string == NULL) {
            rc = XOEQ_E_SCHEMA;
        } else if (strcmp(it->string, KEY_ON) == 0) {
            bit = 1U;
            rc = cJSON_IsBool(it) ? XOEQ_OK : XOEQ_E_SCHEMA;
            b->on = cJSON_IsTrue(it);
        } else if (strcmp(it->string, KEY_F) == 0 || strcmp(it->string, KEY_Q) == 0 ||
                   strcmp(it->string, KEY_G) == 0) {
            const char k = it->string[0];
            bit = (k == 'f') ? 2U : ((k == 'q') ? 4U : 8U);
            rc = cJSON_IsNumber(it) ? XOEQ_OK : XOEQ_E_SCHEMA;
            if (rc == XOEQ_OK) {
                double *dst = (k == 'f') ? &b->f_hz : ((k == 'q') ? &b->q : &b->gain_db);
                *dst = it->valuedouble;
            }
        } else {
            rc = XOEQ_E_RANGE;
        }
        if (rc == XOEQ_OK && (seen & bit) != 0U) {
            rc = XOEQ_E_SCHEMA;   /* duplicate key */
        }
        seen |= bit;
    }
    if (rc == XOEQ_OK && seen != BAND_ALL) {
        rc = XOEQ_E_SCHEMA;       /* a band is always given whole */
    }
    if (rc == XOEQ_OK && !band_valid(b)) {
        rc = XOEQ_E_RANGE;
    }
    return rc;
}

static xoeq_err_t parse_peq(const cJSON *arr, xoeq_patch_t *p)
{
    if (!cJSON_IsArray(arr)) {
        return XOEQ_E_SCHEMA;
    }
    uint32_t i = 0U;
    xoeq_err_t rc = XOEQ_OK;
    for (const cJSON *it = arr->child; it != NULL && rc == XOEQ_OK; it = it->next) {
        rc = (i < USEREQ_N_PEQ) ? parse_band(it, &p->peq[i]) : XOEQ_E_SCHEMA;
        i++;
    }
    if (rc == XOEQ_OK && i != USEREQ_N_PEQ) {
        rc = XOEQ_E_SCHEMA;
    }
    p->has_peq = (rc == XOEQ_OK);
    return rc;
}

static xoeq_err_t parse_style(const cJSON *it, xoeq_patch_t *p)
{
    if (!cJSON_IsString(it) || it->valuestring == NULL) {
        return XOEQ_E_SCHEMA;
    }
    for (uint32_t s = 0U; s < (uint32_t)XOEQ_N_STYLES; s++) {
        if (strcmp(it->valuestring, STYLE_NAMES[s]) == 0) {
            p->style = (xoeq_style_t)s;
            p->has_style = true;
            return XOEQ_OK;
        }
    }
    return XOEQ_E_RANGE;
}

static int32_t char_index(const char *k)
{
    for (uint32_t c = 0U; c < USEREQ_N_CHARS; c++) {
        if (strcmp(k, CHAR_NAMES[c]) == 0) {
            return (int32_t)c;
        }
    }
    return -1;
}

static xoeq_err_t parse_key(const cJSON *it, xoeq_patch_t *p, uint32_t *bit)
{
    const char *k = it->string;
    const int32_t c = char_index(k);
    if (c >= 0) {
        *bit = 1U << (uint32_t)c;
        p->has_step[c] = true;
        return parse_whole(it, USEREQ_STEP_MIN, USEREQ_STEP_MAX, &p->step[c]);
    }
    if (strcmp(k, KEY_ON) == 0) {
        *bit = BIT_ON;
        p->has_on = true;
        p->on = cJSON_IsTrue(it);
        return cJSON_IsBool(it) ? XOEQ_OK : XOEQ_E_SCHEMA;
    }
    if (strcmp(k, KEY_STYLE) == 0) {
        *bit = BIT_STYLE;
        return parse_style(it, p);
    }
    if (strcmp(k, KEY_SUB) == 0) {
        *bit = BIT_SUB;
        p->has_sub = true;
        return parse_whole(it, USEREQ_SUB_OFF, USEREQ_SUB_MAX, &p->sub);
    }
    if (strcmp(k, KEY_PEQ) == 0) {
        *bit = BIT_PEQ;
        return parse_peq(it, p);
    }
    return XOEQ_E_RANGE;
}

xoeq_err_t xoeq_parse(const cJSON *obj, xoeq_patch_t *out)
{
    if (obj == NULL || out == NULL) {
        return XOEQ_E_PARAM;
    }
    if (!cJSON_IsObject(obj)) {
        return XOEQ_E_SCHEMA;
    }
    xoeq_patch_t p;
    (void)memset(&p, 0, sizeof p);
    uint32_t seen = 0U;
    uint32_t n = 0U;
    xoeq_err_t rc = XOEQ_OK;
    for (const cJSON *it = obj->child; it != NULL && rc == XOEQ_OK; it = it->next) {
        n++;
        uint32_t bit = 0U;
        rc = (n > EQ_KEYS_MAX || it->string == NULL) ? XOEQ_E_SCHEMA : parse_key(it, &p, &bit);
        if (rc == XOEQ_OK && (seen & bit) != 0U) {
            rc = XOEQ_E_SCHEMA;   /* duplicate key */
        }
        seen |= bit;
    }
    if (rc == XOEQ_OK) {
        *out = p;
    }
    return rc;
}

void xoeq_apply(const xoeq_t *cur, const xoeq_patch_t *p, xoeq_t *out)
{
    xoeq_t e = *cur;
    if (p->has_style) {
        e.style = p->style;
        int8_t sub = 0;
        if (xoeq_style_steps(p->style, e.s.step, &sub)) {
            e.s.sub_step = sub;
        }
    }
    for (uint32_t c = 0U; c < USEREQ_N_CHARS; c++) {
        if (p->has_step[c]) {
            e.s.step[c] = p->step[c];
        }
    }
    if (p->has_sub) {
        e.s.sub_step = p->sub;
    }
    if (p->has_on) {
        e.s.eq_on = p->on;
    }
    if (p->has_peq) {
        (void)memcpy(e.s.peq, p->peq, sizeof e.s.peq);
    }
    if (e.style != XOEQ_CUSTOM &&
        (!steps_equal(e.s.step, STYLE_STEPS[e.style]) || e.s.sub_step != STYLE_SUB[e.style])) {
        e.style = XOEQ_CUSTOM;
    }
    *out = e;
}

/* ---- GET text ---- */

static bool put(char *out, size_t cap, size_t *n, const char *text)
{
    const size_t l = strlen(text);
    if (*n + l + 1U > cap) {
        return false;
    }
    (void)memcpy(out + *n, text, l + 1U);
    *n += l;
    return true;
}

/* Band as {"on":..,"f":1000,"q":1.00,"g":-1.5}, numbers from whole scaled values (no float printf). */
static void band_text(const usereq_peq_t *b, char *t, size_t cap)
{
    int32_t f = 0;
    int32_t q = 0;
    int32_t g = 0;
    (void)whole_in(b->f_hz, (int32_t)USEREQ_PEQ_F_MIN_HZ, (int32_t)USEREQ_PEQ_F_MAX_HZ, &f);
    (void)whole_in(b->q * (double)XOEQ_Q_SCALE, 0, INT32_MAX, &q);
    (void)whole_in(b->gain_db * (double)XOEQ_G_SCALE, INT32_MIN / 2, INT32_MAX / 2, &g);
    const int32_t ga = (g < 0) ? -g : g;
    (void)snprintf(t, cap, "{\"on\":%s,\"f\":%d,\"q\":%d.%02d,\"g\":%s%d%s}", b->on ? "true" : "false", (int)f,
                   (int)(q / XOEQ_Q_SCALE), (int)(q % XOEQ_Q_SCALE), (g < 0) ? "-" : "", (int)(ga / XOEQ_G_SCALE),
                   ((ga % XOEQ_G_SCALE) != 0) ? ".5" : "");
}

size_t xoeq_json(const xoeq_t *e, char *out, size_t cap)
{
    if (out == NULL || cap == 0U) {
        return 0U;
    }
    out[0] = '\0';
    if (!xoeq_valid(e)) {
        return 0U;
    }
    size_t n = 0U;
    char num[NUM_TEXT_MAX];
    bool ok = put(out, cap, &n, "\"eq\":{\"on\":") && put(out, cap, &n, e->s.eq_on ? "true" : "false") &&
              put(out, cap, &n, ",\"style\":\"") && put(out, cap, &n, STYLE_NAMES[e->style]) &&
              put(out, cap, &n, "\"");
    for (uint32_t c = 0U; ok && c < USEREQ_N_CHARS; c++) {
        (void)snprintf(num, sizeof num, "%d", (int)e->s.step[c]);
        ok = put(out, cap, &n, ",\"") && put(out, cap, &n, CHAR_NAMES[c]) && put(out, cap, &n, "\":") &&
             put(out, cap, &n, num);
    }
    (void)snprintf(num, sizeof num, "%d", (int)e->s.sub_step);
    ok = ok && put(out, cap, &n, ",\"sub\":") && put(out, cap, &n, num) && put(out, cap, &n, ",\"peq\":[");
    for (uint32_t i = 0U; ok && i < USEREQ_N_PEQ; i++) {
        char band[BAND_TEXT_MAX];
        band_text(&e->s.peq[i], band, sizeof band);
        ok = put(out, cap, &n, (i == 0U) ? "" : ",") && put(out, cap, &n, band);
    }
    ok = ok && put(out, cap, &n, "]}");
    if (!ok) {
        out[0] = '\0';
        return 0U;
    }
    return n;
}

uint32_t xoeq_sub_mask(const dspchain_cfg_t *c)
{
    uint32_t mask = 0U;
    if (c == NULL) {
        return 0U;
    }
    const uint32_t n_out = (c->n_outputs <= DSPCHAIN_MAX_OUTPUTS) ? c->n_outputs : DSPCHAIN_MAX_OUTPUTS;
    for (uint32_t o = 0U; o < n_out; o++) {
        const dspchain_out_cfg_t *out = &c->out[o];
        const uint32_t n_f = (out->n_filters <= DSPCHAIN_MAX_FILTERS) ? out->n_filters : DSPCHAIN_MAX_FILTERS;
        for (uint32_t i = 0U; i < n_f; i++) {
            const dspchain_filter_t *f = &out->filters[i];
            if ((f->type == DSPCHAIN_F_LP1 || f->type == DSPCHAIN_F_LP2) && f->f_hz <= XOEQ_SUB_LP_MAX_HZ &&
                out->slot < DSPCHAIN_NUM_SLOTS) {
                mask |= 1U << out->slot;
            }
        }
    }
    return mask;
}

/* ---- NVS record ---- */

#define OFF_VER   0U
#define OFF_ON    1U
#define OFF_STYLE 2U
#define OFF_STEP  3U
#define OFF_SUB   (OFF_STEP + USEREQ_N_CHARS)
#define OFF_BANDS (OFF_SUB + 1U)
#define BAND_LEN  6U
#define OFF_SUM   (OFF_BANDS + USEREQ_N_PEQ * BAND_LEN)
#define BYTE_MASK 0xFFU
#define BYTE_BITS 8U

#if (OFF_SUM + 1U) != XOEQ_BLOB_LEN
#error "XOEQ_BLOB_LEN does not match the record layout"
#endif

static uint8_t checksum(const uint8_t *b)
{
    uint32_t s = 0U;
    for (uint32_t i = 0U; i < OFF_SUM; i++) {
        s += b[i];
    }
    return (uint8_t)((s & BYTE_MASK) ^ CHECK_XOR);
}

static void put16(uint8_t *b, int32_t v)
{
    b[0] = (uint8_t)((uint32_t)v & BYTE_MASK);
    b[1] = (uint8_t)(((uint32_t)v >> BYTE_BITS) & BYTE_MASK);
}

static int32_t get16(const uint8_t *b)
{
    return (int32_t)((uint32_t)b[0] | ((uint32_t)b[1] << BYTE_BITS));
}

void xoeq_pack(const xoeq_t *e, uint8_t out[XOEQ_BLOB_LEN])
{
    (void)memset(out, 0, XOEQ_BLOB_LEN);
    out[OFF_VER] = XOEQ_BLOB_VER;
    out[OFF_ON] = e->s.eq_on ? 1U : 0U;
    out[OFF_STYLE] = (uint8_t)e->style;
    for (uint32_t c = 0U; c < USEREQ_N_CHARS; c++) {
        out[OFF_STEP + c] = (uint8_t)e->s.step[c];
    }
    out[OFF_SUB] = (uint8_t)e->s.sub_step;
    for (uint32_t i = 0U; i < USEREQ_N_PEQ; i++) {
        uint8_t *b = &out[OFF_BANDS + i * BAND_LEN];
        int32_t f = 0;
        int32_t q = 0;
        int32_t g = 0;
        (void)whole_in(e->s.peq[i].f_hz, 0, UINT16_MAX, &f);
        (void)whole_in(e->s.peq[i].q * (double)XOEQ_Q_SCALE, 0, UINT16_MAX, &q);
        (void)whole_in(e->s.peq[i].gain_db * (double)XOEQ_G_SCALE, INT8_MIN, INT8_MAX, &g);
        b[0] = e->s.peq[i].on ? 1U : 0U;
        put16(&b[1], f);
        put16(&b[3], q);
        b[5] = (uint8_t)(int8_t)g;
    }
    out[OFF_SUM] = checksum(out);
}

bool xoeq_unpack(const uint8_t in[XOEQ_BLOB_LEN], xoeq_t *out)
{
    if (in == NULL || out == NULL || in[OFF_VER] != XOEQ_BLOB_VER || in[OFF_SUM] != checksum(in) ||
        in[OFF_ON] > 1U) {
        return false;
    }
    xoeq_t e;
    xoeq_default(&e);
    e.s.eq_on = (in[OFF_ON] != 0U);
    e.style = (xoeq_style_t)in[OFF_STYLE];
    for (uint32_t c = 0U; c < USEREQ_N_CHARS; c++) {
        e.s.step[c] = (int8_t)in[OFF_STEP + c];
    }
    e.s.sub_step = (int8_t)in[OFF_SUB];
    for (uint32_t i = 0U; i < USEREQ_N_PEQ; i++) {
        const uint8_t *b = &in[OFF_BANDS + i * BAND_LEN];
        if (b[0] > 1U) {
            return false;
        }
        e.s.peq[i].on = (b[0] != 0U);
        e.s.peq[i].f_hz = (double)get16(&b[1]);
        e.s.peq[i].q = (double)get16(&b[3]) / (double)XOEQ_Q_SCALE;
        e.s.peq[i].gain_db = (double)(int8_t)b[5] / (double)XOEQ_G_SCALE;
    }
    if (!xoeq_valid(&e)) {
        return false;
    }
    *out = e;
    return true;
}
