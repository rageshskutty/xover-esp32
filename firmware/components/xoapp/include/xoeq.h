#ifndef XOEQ_H
#define XOEQ_H

/*
 * xoeq: the listener EQ as the user page sees it (V2-07d, ADR 0038). Pure C, no ESP-IDF.
 * Styles (docs/requirements.md "Styles"), the `eq` object of `/api/user` (parse a patch, apply it,
 * write the GET text) and the packed NVS record. The filters themselves are usereq (ADR 0037).
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "cJSON.h"
#include "usereq.h"

#define XOEQ_BLOB_LEN   31U   /* packed NVS record, see xoeq_pack */
#define XOEQ_BLOB_VER   1U
#define XOEQ_JSON_MAX   480U  /* longest `"eq":{...}` text xoeq_json writes, without NUL */
#define XOEQ_Q_SCALE    100   /* Q travels in hundredths (0.50 .. 4.00) */
#define XOEQ_G_SCALE    2     /* band gain travels in half dB */
#define XOEQ_SUB_LP_MAX_HZ 200.0  /* an output low-passed at or below this is a sub (ADR 0038) */

typedef enum {
    XOEQ_FLAT = 0,
    XOEQ_WARM,
    XOEQ_VOICE,   /* "Clear voice" */
    XOEQ_BRIGHT,
    XOEQ_BASS,    /* "Bass+" */
    XOEQ_NIGHT,
    XOEQ_CUSTOM,
    XOEQ_N_STYLES
} xoeq_style_t;

typedef struct {
    usereq_settings_t s;   /* what usereq_design gets */
    xoeq_style_t style;    /* a preset while the steps equal it, else XOEQ_CUSTOM */
} xoeq_t;

/* A PUT `eq` object: any subset of its keys. A band (`peq` item) is always given whole. */
typedef struct {
    bool has_on;
    bool on;
    bool has_style;
    xoeq_style_t style;
    bool has_step[USEREQ_N_CHARS];
    int8_t step[USEREQ_N_CHARS];
    bool has_sub;
    int8_t sub;
    bool has_peq;
    usereq_peq_t peq[USEREQ_N_PEQ];
} xoeq_patch_t;

typedef enum { XOEQ_OK = 0, XOEQ_E_PARAM, XOEQ_E_SCHEMA, XOEQ_E_RANGE } xoeq_err_t;

void xoeq_default(xoeq_t *e);                                    /* Flat, EQ on, bands off */
const char *xoeq_style_name(xoeq_style_t st);                    /* "flat" ...; "" if out of range */
const char *xoeq_char_name(usereq_char_t c);                     /* "rumble" ... "air" */
/* The steps and Sub level of a preset (not XOEQ_CUSTOM); false if st is not a preset. */
bool xoeq_style_steps(xoeq_style_t st, int8_t step[USEREQ_N_CHARS], int8_t *sub);

/* Parses the value of the `eq` key. Keys: on (bool), style (a style name), the eight character names
 * (whole steps -2..2), sub (whole -3..2), peq (an array of exactly 3 objects, each exactly
 * {on, f, q, g}: f whole Hz 20..20000, q 0.5..4 in 0.01 steps, g -6..3 in 0.5 dB steps).
 * Wrong type, duplicate key, wrong array length or a band missing a key: XOEQ_E_SCHEMA. Unknown key
 * or a value out of range: XOEQ_E_RANGE. *out is written only on XOEQ_OK. */
xoeq_err_t xoeq_parse(const cJSON *obj, xoeq_patch_t *out);

/* *out = *cur with the patch applied, in this order: a preset style sets its steps and Sub level
 * (style "custom" keeps them), then explicit steps and Sub level, then on and the bands. The result
 * is XOEQ_CUSTOM when its steps or Sub level differ from its style's preset. */
void xoeq_apply(const xoeq_t *cur, const xoeq_patch_t *p, xoeq_t *out);

/* Writes `"eq":{...}` (no braces around it) and returns its length; 0 if it does not fit in cap
 * (with its NUL) or e is not valid. */
size_t xoeq_json(const xoeq_t *e, char *out, size_t cap);

/* The slots that get the Sub level: every output with a low-pass (LP1 or LP2) at or below
 * XOEQ_SUB_LP_MAX_HZ. 0 for NULL. */
uint32_t xoeq_sub_mask(const dspchain_cfg_t *c);

/* Packed record: ver, on, style, 8 steps, sub, then per band on, f (u16 LE), q*100 (u16 LE), g*2,
 * then a checksum byte. Unpack rejects a wrong version, a bad checksum or any value out of range. */
bool xoeq_valid(const xoeq_t *e);
void xoeq_pack(const xoeq_t *e, uint8_t out[XOEQ_BLOB_LEN]);
bool xoeq_unpack(const uint8_t in[XOEQ_BLOB_LEN], xoeq_t *out);

#endif /* XOEQ_H */
