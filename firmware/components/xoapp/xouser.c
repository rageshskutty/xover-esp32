#include "xouser.h"

#include <stdio.h>
#include <string.h>

#include "cJSON.h"

#define RATE_WINDOW_MS 1000U
#define SRC_KEY        "src"
#define LIST_MAX_IDS   16U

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
        } else if (it->string == NULL || strcmp(it->string, SRC_KEY) != 0) {
            rc = XOUSER_E_RANGE;               /* unknown key: V2-07 adds vol_db and eq */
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

size_t xouser_get_json(const xosrc_t *s, char *out, size_t cap)
{
    uint8_t cur = 0U;
    uint8_t ids[LIST_MAX_IDS];
    if (s == NULL || out == NULL || cap == 0U || !xosrc_current(s, &cur)) {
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
    ok = ok && put(out, cap, &n, "]}");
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
