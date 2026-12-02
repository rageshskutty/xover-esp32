/*
 * Two-slot protected-block record store (ADR 0021). Core 0. Format in
 * prot_store.h. No logging: record contents are protection values.
 */
#include "prot_store.h"

#include <math.h>
#include <stdbool.h>
#include <string.h>

#define CRC32_POLY_REFLECTED UINT32_C(0xEDB88320)
#define CRC32_INIT           UINT32_C(0xFFFFFFFF)
#define HDR_CRC_COVERED      16U /* header bytes before the CRC field */
#define N_FILTER_TYPES       10U /* dspchain_ftype_t LP1..NOTCH */
#define INVALIDATE_BYTES     4U

/* ---- CRC and little-endian helpers ---- */

static uint32_t crc32_update(uint32_t crc, const uint8_t *data, size_t len)
{
    for (size_t i = 0U; i < len; i++) {
        crc ^= data[i];
        for (uint32_t bit = 0U; bit < 8U; bit++) {
            const uint32_t mask = (uint32_t)(-(int32_t)(crc & 1U));
            crc = (crc >> 1) ^ (CRC32_POLY_REFLECTED & mask);
        }
    }
    return crc;
}

uint32_t prot_store_crc32(const uint8_t *data, size_t len)
{
    if (data == NULL || len == 0U) {
        return 0U;
    }
    return ~crc32_update(CRC32_INIT, data, len);
}

static uint32_t record_crc(const uint8_t *rec, size_t payload_len)
{
    uint32_t crc = crc32_update(CRC32_INIT, rec, HDR_CRC_COVERED);
    crc = crc32_update(crc, rec + PROT_STORE_HDR_BYTES, payload_len);
    return ~crc;
}

typedef struct {
    uint8_t *buf;       /* writer */
    const uint8_t *in;  /* reader */
    size_t cap;
    size_t pos;
    bool ok;
} cursor_t;

static void put_u8(cursor_t *c, uint8_t v)
{
    if (!c->ok || c->pos + 1U > c->cap) {
        c->ok = false;
        return;
    }
    c->buf[c->pos++] = v;
}

static void put_u16(cursor_t *c, uint16_t v)
{
    put_u8(c, (uint8_t)(v & 0xFFU));
    put_u8(c, (uint8_t)(v >> 8));
}

static void put_u32(cursor_t *c, uint32_t v)
{
    for (uint32_t i = 0U; i < 4U; i++) {
        put_u8(c, (uint8_t)((v >> (8U * i)) & 0xFFU));
    }
}

static void put_f64(cursor_t *c, double v)
{
    uint64_t bits;
    memcpy(&bits, &v, sizeof(bits));
    for (uint32_t i = 0U; i < 8U; i++) {
        put_u8(c, (uint8_t)((bits >> (8U * i)) & 0xFFU));
    }
    if (!isfinite(v)) {
        c->ok = false;
    }
}

static uint8_t get_u8(cursor_t *c)
{
    if (!c->ok || c->pos + 1U > c->cap) {
        c->ok = false;
        return 0U;
    }
    return c->in[c->pos++];
}

static uint16_t get_u16(cursor_t *c)
{
    const uint16_t lo = get_u8(c);
    const uint16_t hi = get_u8(c);
    return (uint16_t)(lo | (uint16_t)(hi << 8));
}

static uint32_t get_u32(cursor_t *c)
{
    uint32_t v = 0U;
    for (uint32_t i = 0U; i < 4U; i++) {
        v |= (uint32_t)get_u8(c) << (8U * i);
    }
    return v;
}

static double get_f64(cursor_t *c)
{
    uint64_t bits = 0U;
    for (uint32_t i = 0U; i < 8U; i++) {
        bits |= (uint64_t)get_u8(c) << (8U * i);
    }
    double v;
    memcpy(&v, &bits, sizeof(v));
    if (!isfinite(v)) {
        c->ok = false;
        return 0.0;
    }
    return v;
}

static bool id_char_ok(char ch)
{
    return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
           (ch >= '0' && ch <= '9') || ch == '_' || ch == '-';
}

static size_t bounded_len(const char *s, size_t cap)
{
    size_t n = 0U;
    while (n < cap && s[n] != '\0') {
        n++;
    }
    return n;
}

static bool id_ok(const char *id, size_t len)
{
    if (len == 0U || len > PROT_ID_MAX) {
        return false;
    }
    for (size_t i = 0U; i < len; i++) {
        if (!id_char_ok(id[i])) {
            return false;
        }
    }
    return true;
}

static bool ids_unique(const prot_block_t *b)
{
    for (uint8_t i = 0U; i < b->n_outputs; i++) {
        for (uint8_t j = (uint8_t)(i + 1U); j < b->n_outputs; j++) {
            if (strcmp(b->out[i].id, b->out[j].id) == 0) {
                return false;
            }
        }
    }
    return true;
}

/* ---- encode / decode ---- */

size_t prot_store_encode(const prot_block_t *blk, uint32_t seq, uint8_t *buf, size_t cap)
{
    if (blk == NULL || buf == NULL || blk->n_outputs == 0U ||
        blk->n_outputs > PROT_MAX_OUTPUTS || !ids_unique(blk)) {
        return 0U;
    }
    cursor_t c = { .buf = buf, .cap = cap, .pos = PROT_STORE_HDR_BYTES, .ok = cap >= PROT_STORE_HDR_BYTES };
    put_u8(&c, blk->n_outputs);
    for (uint8_t i = 0U; i < blk->n_outputs && c.ok; i++) {
        const prot_output_t *o = &blk->out[i];
        const size_t id_len = bounded_len(o->id, sizeof(o->id));
        if (!id_ok(o->id, id_len) || o->n_weighting > PROT_MAX_WEIGHTING ||
            o->n_thermal == 0U || o->n_thermal > PROT_MAX_THERMAL) {
            return 0U;
        }
        put_u8(&c, (uint8_t)id_len);
        for (size_t k = 0U; k < id_len; k++) {
            put_u8(&c, (uint8_t)o->id[k]);
        }
        put_u8(&c, o->n_weighting);
        for (uint8_t k = 0U; k < o->n_weighting; k++) {
            const dspchain_filter_t *f = &o->weighting[k];
            if ((uint32_t)f->type >= N_FILTER_TYPES) {
                return 0U;
            }
            put_u8(&c, (uint8_t)f->type);
            put_f64(&c, f->f_hz);
            put_f64(&c, f->q);
            put_f64(&c, f->gain_db);
        }
        put_f64(&c, o->peak_threshold_dbfs);
        put_f64(&c, o->hold_ms);
        put_u8(&c, o->n_thermal);
        for (uint8_t k = 0U; k < o->n_thermal; k++) {
            put_f64(&c, o->thermal[k].rms_threshold_dbfs);
            put_f64(&c, o->thermal[k].rms_tau_ms);
        }
        put_f64(&c, o->release_ms);
        put_f64(&c, o->ceiling_dbfs);
        put_f64(&c, o->peak_gain_cap_db);
    }
    if (!c.ok) {
        return 0U;
    }
    const size_t payload_len = c.pos - PROT_STORE_HDR_BYTES;
    c.pos = 0U;
    put_u32(&c, PROT_STORE_MAGIC);
    put_u16(&c, (uint16_t)PROT_STORE_SCHEMA);
    put_u16(&c, 0U);
    put_u32(&c, seq);
    put_u32(&c, (uint32_t)payload_len);
    put_u32(&c, record_crc(buf, payload_len));
    return PROT_STORE_HDR_BYTES + payload_len;
}

static bool decode_output(cursor_t *c, prot_output_t *o)
{
    const uint8_t id_len = get_u8(c);
    if (id_len == 0U || id_len > PROT_ID_MAX) {
        return false;
    }
    for (uint8_t k = 0U; k < id_len; k++) {
        o->id[k] = (char)get_u8(c);
    }
    o->id[id_len] = '\0';
    if (!id_ok(o->id, id_len)) {
        return false;
    }
    o->n_weighting = get_u8(c);
    if (o->n_weighting > PROT_MAX_WEIGHTING) {
        return false;
    }
    for (uint8_t k = 0U; k < o->n_weighting; k++) {
        const uint8_t t = get_u8(c);
        if (t >= N_FILTER_TYPES) {
            return false;
        }
        o->weighting[k].type = (dspchain_ftype_t)t;
        o->weighting[k].f_hz = get_f64(c);
        o->weighting[k].q = get_f64(c);
        o->weighting[k].gain_db = get_f64(c);
    }
    o->peak_threshold_dbfs = get_f64(c);
    o->hold_ms = get_f64(c);
    o->n_thermal = get_u8(c);
    if (o->n_thermal == 0U || o->n_thermal > PROT_MAX_THERMAL) {
        return false;
    }
    for (uint8_t k = 0U; k < o->n_thermal; k++) {
        o->thermal[k].rms_threshold_dbfs = get_f64(c);
        o->thermal[k].rms_tau_ms = get_f64(c);
    }
    o->release_ms = get_f64(c);
    o->ceiling_dbfs = get_f64(c);
    o->peak_gain_cap_db = get_f64(c);
    return c->ok;
}

static prot_store_err_t decode_into(const uint8_t *buf, size_t len, prot_block_t *b, uint32_t *seq)
{
    if (len < PROT_STORE_HDR_BYTES || len > PROT_STORE_RECORD_MAX) {
        return PROT_STORE_E_NONE;
    }
    cursor_t c = { .in = buf, .cap = len, .pos = 0U, .ok = true };
    const uint32_t magic = get_u32(&c);
    const uint16_t schema = get_u16(&c);
    const uint16_t reserved = get_u16(&c);
    const uint32_t s = get_u32(&c);
    const uint32_t payload_len = get_u32(&c);
    const uint32_t crc = get_u32(&c);
    if (magic != PROT_STORE_MAGIC || schema != PROT_STORE_SCHEMA || reserved != 0U ||
        (size_t)payload_len != len - PROT_STORE_HDR_BYTES ||
        crc != record_crc(buf, payload_len)) {
        return PROT_STORE_E_NONE;
    }
    memset(b, 0, sizeof(*b));
    b->n_outputs = get_u8(&c);
    if (b->n_outputs == 0U || b->n_outputs > PROT_MAX_OUTPUTS) {
        return PROT_STORE_E_NONE;
    }
    for (uint8_t i = 0U; i < b->n_outputs; i++) {
        if (!decode_output(&c, &b->out[i])) {
            return PROT_STORE_E_NONE;
        }
    }
    if (!c.ok || c.pos != len || !ids_unique(b)) {
        return PROT_STORE_E_NONE;
    }
    if (seq != NULL) {
        *seq = s;
    }
    return PROT_STORE_OK;
}

prot_store_err_t prot_store_decode(const uint8_t *buf, size_t len, prot_block_t *out, uint32_t *seq)
{
    if (buf == NULL) {
        return PROT_STORE_E_PARAM;
    }
    prot_block_t tmp;
    prot_block_t *b = (out != NULL) ? out : &tmp;
    const prot_store_err_t rc = decode_into(buf, len, b, seq);
    if (rc != PROT_STORE_OK) {
        memset(b, 0, sizeof(*b));
    }
    return rc;
}

/* ---- two-slot protocol ---- */

typedef struct {
    bool valid;
    uint32_t seq;
    size_t len;
} slot_scan_t;

static bool io_ok(const prot_store_io_t *io)
{
    return io != NULL && io->read != NULL && io->write != NULL;
}

static slot_scan_t scan_slot(const prot_store_io_t *io, uint8_t slot, uint8_t *buf)
{
    slot_scan_t r = { .valid = false, .seq = 0U, .len = 0U };
    size_t len = 0U;
    if (io->read(io->ctx, slot, buf, PROT_STORE_RECORD_MAX, &len) == PROT_IO_OK &&
        len <= PROT_STORE_RECORD_MAX &&
        prot_store_decode(buf, len, NULL, &r.seq) == PROT_STORE_OK) {
        r.valid = true;
        r.len = len;
    }
    return r;
}

/* Picks the active slot: newest valid seq. -1 if none, or if both are valid
 * with the same seq but different bytes (ambiguous: fail closed). */
static int pick_active(const slot_scan_t sc[PROT_STORE_SLOTS], const prot_store_scratch_t *s)
{
    if (sc[0].valid && sc[1].valid) {
        if (sc[0].seq == sc[1].seq) {
            return (sc[0].len == sc[1].len && memcmp(s->a, s->b, sc[0].len) == 0) ? 0 : -1;
        }
        return ((int32_t)(sc[1].seq - sc[0].seq) > 0) ? 1 : 0;
    }
    if (sc[0].valid) {
        return 0;
    }
    return sc[1].valid ? 1 : -1;
}

prot_store_err_t prot_store_load(const prot_store_io_t *io, prot_store_scratch_t *s,
                                 prot_block_t *out, prot_store_info_t *info)
{
    if (out != NULL) {
        memset(out, 0, sizeof(*out));
    }
    if (!io_ok(io) || s == NULL || out == NULL) {
        return PROT_STORE_E_PARAM;
    }
    slot_scan_t sc[PROT_STORE_SLOTS];
    sc[0] = scan_slot(io, 0U, s->a);
    sc[1] = scan_slot(io, 1U, s->b);
    const int active = pick_active(sc, s);
    if (active < 0) {
        return PROT_STORE_E_NONE;
    }
    const uint8_t *rec = (active == 0) ? s->a : s->b;
    uint32_t seq = 0U;
    if (prot_store_decode(rec, sc[active].len, out, &seq) != PROT_STORE_OK) {
        return PROT_STORE_E_NONE;
    }
    if (info != NULL) {
        info->slot = (uint8_t)active;
        info->seq = seq;
        info->crc32 = (uint32_t)rec[16] | ((uint32_t)rec[17] << 8) |
                      ((uint32_t)rec[18] << 16) | ((uint32_t)rec[19] << 24);
    }
    return PROT_STORE_OK;
}

prot_store_err_t prot_store_save(const prot_store_io_t *io, prot_store_scratch_t *s,
                                 const prot_block_t *blk, prot_store_info_t *info)
{
    if (!io_ok(io) || s == NULL || blk == NULL) {
        return PROT_STORE_E_PARAM;
    }
    slot_scan_t sc[PROT_STORE_SLOTS];
    sc[0] = scan_slot(io, 0U, s->a);
    sc[1] = scan_slot(io, 1U, s->b);
    const int active = pick_active(sc, s);
    /* Write the slot that does not hold the active record. With no active
     * record, or an ambiguous pair, start over in slot 0 with a seq above both. */
    uint8_t target = 0U;
    uint32_t seq = 1U;
    if (active >= 0) {
        target = (active == 0) ? 1U : 0U;
        seq = sc[active].seq + 1U;
    } else if (sc[0].valid || sc[1].valid) {
        const uint32_t hi = ((int32_t)(sc[1].seq - sc[0].seq) > 0) ? sc[1].seq : sc[0].seq;
        seq = hi + 1U;
    }
    const size_t len = prot_store_encode(blk, seq, s->a, sizeof(s->a));
    if (len == 0U) {
        return PROT_STORE_E_INVALID;
    }
    if (io->write(io->ctx, target, s->a, len) != PROT_IO_OK) {
        return PROT_STORE_E_IO;
    }
    size_t got = 0U;
    const prot_io_rc_t rrc = io->read(io->ctx, target, s->b, sizeof(s->b), &got);
    if (rrc != PROT_IO_OK || got != len || memcmp(s->a, s->b, len) != 0) {
        /* Best effort: make the bad slot invalid so the old record stays active. */
        const uint8_t zero[INVALIDATE_BYTES] = { 0U, 0U, 0U, 0U };
        (void)io->write(io->ctx, target, zero, sizeof(zero));
        return PROT_STORE_E_VERIFY;
    }
    if (info != NULL) {
        info->slot = target;
        info->seq = seq;
        info->crc32 = (uint32_t)s->a[16] | ((uint32_t)s->a[17] << 8) |
                      ((uint32_t)s->a[18] << 16) | ((uint32_t)s->a[19] << 24);
    }
    return PROT_STORE_OK;
}

const char *prot_store_err_str(prot_store_err_t e)
{
    switch (e) {
    case PROT_STORE_OK:        return "OK";
    case PROT_STORE_E_PARAM:   return "E_PARAM";
    case PROT_STORE_E_NONE:    return "E_NONE";
    case PROT_STORE_E_INVALID: return "E_INVALID";
    case PROT_STORE_E_IO:      return "E_IO";
    case PROT_STORE_E_VERIFY:  return "E_VERIFY";
    default:                   return "E_UNKNOWN";
    }
}
