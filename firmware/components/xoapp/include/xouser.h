#ifndef XOUSER_H
#define XOUSER_H

/*
 * `/api/user` body parse, GET body and change rate limit (ADR 0028 decision 4, V2-06).
 * Pure C, no ESP-IDF: the routes and the apply live in xoweb and xoapp_idf.c.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "xoeq.h"
#include "xosrc.h"

#define XOUSER_BODY_MAX   640U   /* X3: a full `eq` object (V2-07d) fits; the 32 KB limit is for configs */
#define XOUSER_DEPTH_MAX  8U     /* X3 */
#define XOUSER_NODES_MAX  64U    /* X3 */
#define XOUSER_RATE_PER_S 4U     /* ADR 0028: at most 4 user changes per second */
#define XOUSER_VOL_MIN_DB (-60)  /* V2-07v listener volume range, whole dB; never above 0 dB */
#define XOUSER_VOL_MAX_DB 0
#define XOUSER_VOL_DEFAULT_DB (-20)  /* first boot, before any stored value */

typedef enum { XOUSER_OK = 0, XOUSER_E_PARAM, XOUSER_E_SCHEMA, XOUSER_E_RANGE } xouser_err_t;

typedef struct {
    bool has_src;
    char src[XOSRC_NAME_MAX + 1U];
    bool has_vol;
    int8_t vol_db;
    bool has_eq;
    xoeq_patch_t eq;   /* V2-07d, ADR 0038: applied over the current EQ */
} xouser_req_t;

/* PUT body. Any subset of the known keys, including none. Malformed JSON, a wrong value type, a
 * duplicate key, more than XOUSER_DEPTH_MAX levels or XOUSER_NODES_MAX members, or a length outside
 * 1..XOUSER_BODY_MAX: XOUSER_E_SCHEMA. An unknown key (known: `src`, `vol_db`, `eq`), a `src` longer
 * than XOSRC_NAME_MAX, or a `vol_db` that is not a whole number in [XOUSER_VOL_MIN_DB,
 * XOUSER_VOL_MAX_DB]: XOUSER_E_RANGE. A `vol_db` that is not a number: XOUSER_E_SCHEMA. `eq` follows
 * xoeq_parse (its E_SCHEMA and E_RANGE map to these). *out is written
 * only on XOUSER_OK. body need not be NUL terminated. */
xouser_err_t xouser_parse(const char *body, size_t len, xouser_req_t *out);
const char *xouser_err_name(xouser_err_t e);   /* "E_SCHEMA", "E_RANGE", "E_PARAM"; "" for OK */

/* GET body {"src":"aux","list":["aux"],"vol_db":-20,"eq":{...}} (no `eq` when eq is NULL). Returns the
 * length, or 0 if the buffer is too small, no source is current, a name has a character outside
 * [a-z0-9_-], vol_db is out of range or eq is not valid. */
size_t xouser_get_json(const xosrc_t *s, int32_t vol_db, const xoeq_t *eq, char *out, size_t cap);

/* Sliding window: at most XOUSER_RATE_PER_S allowed calls in any 1000 ms. Denied calls use no slot.
 * The caller serialises access. now_ms wraps at 2^32. */
typedef struct {
    uint32_t stamp[XOUSER_RATE_PER_S];
    uint8_t count;
    uint8_t head;
} xorate_t;
void xorate_init(xorate_t *r);
bool xorate_allow(xorate_t *r, uint32_t now_ms);

#endif /* XOUSER_H */
