#include "xouser.h"

#include <stdio.h>
#include <string.h>

#include "cJSON.h"

#define RATE_WINDOW_MS 1000U
#define SRC_KEY        "src"
#define VOL_KEY        "vol_db"
#define EQ_KEY         "eq"
#define LIST_MAX_IDS   16U
#define VOL_TEXT_MAX   24U   /* "],\"vol_db\":-60" plus NUL */

static size_t max_depth(const char *s, size_t len)
{
    size_t depth = 0U;
    size_t deepest = 0U;
    bool in_str = false;
    bool esc = false;
    for (size_t i = 0U; i < len; i++) {
        const char c = s[i];
        if (in_str) {
            if (esc) {
                esc = false;
            } else if (c == '\\') {
                esc = true;
            } else if (c == '"') {
                in_str = false;
            }
        } else if (c == '"') {
            in_str = true;
        } else if (c == '{' || c == '[') {
            depth++;
            deepest = (depth > deepest) ? depth : deepest;
        } else if ((c == '}' || c == ']') && depth > 0U) {
            depth--;
        }
    }
    return deepest;
}

/* vol_db: a number, a whole dB step inside the range. Range is checked before the cast. */
static xouser_err_t parse_vol(const cJSON *it, xouser_req_t *req)
{
    if (req->has_vol || !cJSON_IsNumber(it)) {
        return XOUSER_E_SCHEMA;
    }
    const double v = it->valuedouble;
    if (!(v >= (double)XOUSER_VOL_MIN_DB && v <= (double)XOUSER_VOL_MAX_DB)) {
        return XOUSER_E_RANGE;
    }
    const int8_t db = (int8_t)v;
    if ((double)db != v) {
        return XOUSER_E_RANGE;               /* whole dB steps only */
    }
    req->vol_db = db;
    req->has_vol = true;
    return XOUSER_OK;
}

static xouser_err_t parse_eq(const cJSON *it, xouser_req_t *req)
{
    if (req->has_eq) {
        return XOUSER_E_SCHEMA;               /* duplicate key */
    }
    const xoeq_err_t e = xoeq_parse(it, &req->eq);
    if (e == XOEQ_E_RANGE) {
        return XOUSER_E_RANGE;
    }
    if (e != XOEQ_OK) {
        return XOUSER_E_SCHEMA;
    }
    req->has_eq = true;
    return XOUSER_OK;
}

xouser_err_t xouser_parse(const char *body, size_t len, xouser_req_t *out)
{
    if (body == NULL || out == NULL) {
        return XOUSER_E_PARAM;
    }
    if (len == 0U || len > XOUSER_BODY_MAX || max_depth(body, len) > XOUSER_DEPTH_MAX) {
        return XOUSER_E_SCHEMA;
    }
    cJSON *root = cJSON_ParseWithLength(body, len);
    if (root == NULL) {
        return XOUSER_E_SCHEMA;
    }
    xouser_err_t rc = cJSON_IsObject(root) ? XOUSER_OK : XOUSER_E_SCHEMA;
    xouser_req_t req;
    (void)memset(&req, 0, sizeof req);
    size_t nodes = 0U;
    for (const cJSON *it = (rc == XOUSER_OK) ? root->child : NULL; it != NULL && rc == XOUSER_OK; it = it->next) {
        nodes++;
        if (nodes > XOUSER_NODES_MAX) {
            rc = XOUSER_E_SCHEMA;
        } else if (it->string != NULL && strcmp(it->string, VOL_KEY) == 0) {
            rc = parse_vol(it, &req);
        } else if (it->string != NULL && strcmp(it->string, EQ_KEY) == 0) {
            rc = parse_eq(it, &req);
        } else if (it->string == NULL || strcmp(it->string, SRC_KEY) != 0) {
            rc = XOUSER_E_RANGE;               /* unknown key */
        } else if (req.has_src || !cJSON_IsString(it) || it->valuestring == NULL) {
            rc = XOUSER_E_SCHEMA;
        } else if (strlen(it->valuestring) > XOSRC_NAME_MAX) {
            rc = XOUSER_E_RANGE;
        } else {
            (void)strcpy(req.src, it->valuestring);   /* length checked above */
            req.has_src = true;
        }
    }
    cJSON_Delete(root);
    if (rc == XOUSER_OK) {
        *out = req;
    }
    return rc;
}

const char *xouser_err_name(xouser_err_t e)
{
    switch (e) {
    case XOUSER_E_PARAM:
        return "E_PARAM";
    case XOUSER_E_SCHEMA:
        return "E_SCHEMA";
    case XOUSER_E_RANGE:
        return "E_RANGE";
    default:
        return "";
    }
}

static bool name_safe(const char *n)
{
    if (n == NULL || n[0] == '\0') {
        return false;
    }
    for (size_t i = 0U; n[i] != '\0'; i++) {
        const char c = n[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) {
            return false;
        }
    }
    return true;
}

/* Appends text at *n; false if it does not fit (a NUL always fits). */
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

size_t xouser_get_json(const xosrc_t *s, int32_t vol_db, const xoeq_t *eq, char *out, size_t cap)
{
    uint8_t cur = 0U;
    uint8_t ids[LIST_MAX_IDS];
    if (s == NULL || out == NULL || cap == 0U || vol_db < XOUSER_VOL_MIN_DB || vol_db > XOUSER_VOL_MAX_DB ||
        !xosrc_current(s, &cur)) {
        return 0U;
    }
    const char *cur_name = xosrc_name(s, cur);
    const size_t cnt = xosrc_list(s, ids, LIST_MAX_IDS);
    size_t n = 0U;
    bool ok = name_safe(cur_name) && put(out, cap, &n, "{\"src\":\"") && put(out, cap, &n, cur_name) &&
              put(out, cap, &n, "\",\"list\":[");
    for (size_t i = 0U; ok && i < cnt; i++) {
        const char *nm = xosrc_name(s, ids[i]);
        ok = name_safe(nm) && put(out, cap, &n, (i == 0U) ? "\"" : ",\"") && put(out, cap, &n, nm) &&
             put(out, cap, &n, "\"");
    }
    char vol[VOL_TEXT_MAX];
    (void)snprintf(vol, sizeof vol, "],\"vol_db\":%d", (int)vol_db);
    ok = ok && put(out, cap, &n, vol);
    if (ok && eq != NULL) {
        const size_t used = xoeq_json(eq, out + n + 1U, (cap > n + 1U) ? cap - n - 1U : 0U);
        ok = (used > 0U);
        if (ok) {
            out[n] = ',';               /* the eq text was written one byte on, after this comma */
            n += used + 1U;
        }
    }
    ok = ok && put(out, cap, &n, "}");
    if (!ok) {
        out[0] = '\0';
        return 0U;
    }
    return n;
}

void xorate_init(xorate_t *r)
{
    (void)memset(r, 0, sizeof *r);
}

bool xorate_allow(xorate_t *r, uint32_t now_ms)
{
    if (r->count < XOUSER_RATE_PER_S) {
        r->stamp[(r->head + r->count) % XOUSER_RATE_PER_S] = now_ms;
        r->count++;
        return true;
    }
    if ((uint32_t)(now_ms - r->stamp[r->head]) < RATE_WINDOW_MS) {
        return false;
    }
    r->stamp[r->head] = now_ms;
    r->head = (uint8_t)((r->head + 1U) % XOUSER_RATE_PER_S);
    return true;
}
