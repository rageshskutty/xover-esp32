/* V1-03 CFG-STORE: A/B configuration record (ADR 0023 D5). Core 0 only, no heap. */
#include "cfgstore.h"

#include <string.h>

#define CRC_POLY      UINT32_C(0xEDB88320)
#define CRC_INV       UINT32_C(0xFFFFFFFF)
#define CRC_COVERED   16U   /* header bytes 0..15 are covered, then the payload */
#define OFF_SCHEMA    4U
#define OFF_RESERVED  6U
#define OFF_SEQ       8U
#define OFF_LEN       12U
#define OFF_CRC       16U
#define SLOT_COUNT    2U
#define ERASED        0xFFU
#define U32_BYTES     4U
#define BITS_PER_BYTE 8U

typedef struct {
    uint32_t seq;
    uint32_t len;
    uint32_t crc;
} rec_t;

uint32_t cfgstore_crc32_update(uint32_t crc, const uint8_t *p, size_t n)
{
    uint32_t c = crc ^ CRC_INV;
    for (size_t i = 0U; (p != NULL) && (i < n); i++) {
        c ^= p[i];
        for (uint32_t b = 0U; b < BITS_PER_BYTE; b++) {
            c = (c >> 1) ^ (CRC_POLY & (uint32_t)(-(int32_t)(c & 1U)));
        }
    }
    return c ^ CRC_INV;
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static int io_ok(const cfgstore_io_t *io)
{
    return (io != NULL) && (io->read != NULL) && (io->erase != NULL) && (io->write != NULL);
}

/* Streams the payload from flash. Returns 0 ok, -1 io error. */
static int payload_crc(const cfgstore_io_t *io, uint8_t slot, uint32_t crc, uint32_t len, uint32_t *out)
{
    uint8_t chunk[CFGSTORE_CHUNK];
    uint32_t done = 0U;
    while (done < len) {
        size_t n = len - done;
        if (n > CFGSTORE_CHUNK) {
            n = CFGSTORE_CHUNK;
        }
        if (io->read(io->ctx, slot, CFGSTORE_HDR_BYTES + done, chunk, n) != 0) {
            return -1;
        }
        crc = cfgstore_crc32_update(crc, chunk, n);
        done += (uint32_t)n;
    }
    *out = crc;
    return 0;
}

/* Returns 1 valid (rec filled), 0 not valid, -1 io error. */
static int slot_valid(const cfgstore_io_t *io, uint8_t slot, rec_t *rec)
{
    uint8_t h[CFGSTORE_HDR_BYTES];
    uint32_t crc;
    if (io->read(io->ctx, slot, 0U, h, sizeof(h)) != 0) {
        return -1;
    }
    const uint32_t len = get32(&h[OFF_LEN]);
    if ((get32(h) != CFGSTORE_MAGIC) ||
        ((uint32_t)h[OFF_SCHEMA] | ((uint32_t)h[OFF_SCHEMA + 1U] << 8)) != CFGSTORE_SCHEMA ||
        (h[OFF_RESERVED] != 0U) || (h[OFF_RESERVED + 1U] != 0U) ||
        (len < 1U) || (len > CFGSTORE_PAYLOAD_MAX) ||
        (get32(&h[CFGSTORE_MARKER_OFF]) != CFGSTORE_MARKER_COMMITTED)) {
        return 0;
    }
    crc = cfgstore_crc32_update(0U, h, CRC_COVERED);
    if (payload_crc(io, slot, crc, len, &crc) != 0) {
        return -1;
    }
    if (crc != get32(&h[OFF_CRC])) {
        return 0;
    }
    rec->seq = get32(&h[OFF_SEQ]);
    rec->len = len;
    rec->crc = crc;
    return 1;
}

/* Picks the active slot. Returns CFGSTORE_OK with *slot and *rec, or E_NONE / E_IO. */
static cfgstore_err_t pick_active(const cfgstore_io_t *io, uint8_t *slot, rec_t *rec)
{
    rec_t r[SLOT_COUNT];
    int v[SLOT_COUNT];
    for (uint8_t s = 0U; s < SLOT_COUNT; s++) {
        v[s] = slot_valid(io, s, &r[s]);
        if (v[s] < 0) {
            return CFGSTORE_E_IO;
        }
    }
    if ((v[0] == 0) && (v[1] == 0)) {
        return CFGSTORE_E_NONE;
    }
    uint8_t pick = (v[0] != 0) ? (uint8_t)0U : (uint8_t)1U;
    if ((v[0] != 0) && (v[1] != 0)) {
        const int32_t d = (int32_t)(r[0].seq - r[1].seq);
        if (d > 0) {
            pick = 0U;
        } else if (d < 0) {
            pick = 1U;
        } else if ((r[0].len == r[1].len) && (r[0].crc == r[1].crc)) {
            pick = 0U;
        } else {
            return CFGSTORE_E_NONE;
        }
    }
    *slot = pick;
    *rec = r[pick];
    return CFGSTORE_OK;
}

cfgstore_err_t cfgstore_load(const cfgstore_io_t *io, uint8_t *buf, size_t cap, cfgstore_info_t *info)
{
    uint8_t slot = 0U;
    rec_t rec = {0U, 0U, 0U};
    if (!io_ok(io) || (buf == NULL)) {
        return CFGSTORE_E_PARAM;
    }
    const cfgstore_err_t e = pick_active(io, &slot, &rec);
    if (e != CFGSTORE_OK) {
        return e;
    }
    if (cap < rec.len) {
        return CFGSTORE_E_PARAM;
    }
    if (io->read(io->ctx, slot, CFGSTORE_HDR_BYTES, buf, rec.len) != 0) {
        return CFGSTORE_E_IO;
    }
    if (info != NULL) {
        info->slot = slot;
        info->seq = rec.seq;
        info->len = rec.len;
        info->crc32 = rec.crc;
    }
    return CFGSTORE_OK;
}

/* Compares flash against ref in chunks. 0 equal, 1 differs, -1 io error. */
static int verify_range(const cfgstore_io_t *io, uint8_t slot, size_t off, const uint8_t *ref, size_t len)
{
    uint8_t chunk[CFGSTORE_CHUNK];
    size_t done = 0U;
    while (done < len) {
        size_t n = len - done;
        if (n > CFGSTORE_CHUNK) {
            n = CFGSTORE_CHUNK;
        }
        if (io->read(io->ctx, slot, off + done, chunk, n) != 0) {
            return -1;
        }
        if (memcmp(chunk, &ref[done], n) != 0) {
            return 1;
        }
        done += n;
    }
    return 0;
}

cfgstore_err_t cfgstore_save(const cfgstore_io_t *io, const uint8_t *doc, size_t len, cfgstore_info_t *info)
{
    uint8_t h[CFGSTORE_HDR_BYTES];
    uint8_t zero[U32_BYTES] = {0U, 0U, 0U, 0U};
    uint8_t marker[U32_BYTES];
    uint8_t slot = 0U;
    rec_t rec = {0U, 0U, 0U};
    uint32_t seq = 1U;
    uint8_t target = 0U;

    if (!io_ok(io) || (doc == NULL) || (len < 1U) || (len > CFGSTORE_PAYLOAD_MAX)) {
        return CFGSTORE_E_PARAM;
    }
    const cfgstore_err_t e = pick_active(io, &slot, &rec);
    if (e == CFGSTORE_E_IO) {
        return e;
    }
    if (e == CFGSTORE_OK) {
        target = (uint8_t)(1U - slot);
        seq = rec.seq + 1U;
    }

    memset(h, ERASED, sizeof(h));
    put32(h, CFGSTORE_MAGIC);
    h[OFF_SCHEMA] = (uint8_t)CFGSTORE_SCHEMA;
    h[OFF_SCHEMA + 1U] = 0U;
    h[OFF_RESERVED] = 0U;
    h[OFF_RESERVED + 1U] = 0U;
    put32(&h[OFF_SEQ], seq);
    put32(&h[OFF_LEN], (uint32_t)len);
    const uint32_t crc = cfgstore_crc32_update(cfgstore_crc32_update(0U, h, CRC_COVERED), doc, len);
    put32(&h[OFF_CRC], crc);
    put32(&h[CFGSTORE_MARKER_OFF], CFGSTORE_MARKER_STAGED);

    if ((io->erase(io->ctx, target) != 0) ||
        (io->write(io->ctx, target, 0U, h, sizeof(h)) != 0) ||
        (io->write(io->ctx, target, CFGSTORE_HDR_BYTES, doc, len) != 0)) {
        return CFGSTORE_E_IO;
    }
    int v = verify_range(io, target, 0U, h, sizeof(h));
    if (v == 0) {
        v = verify_range(io, target, CFGSTORE_HDR_BYTES, doc, len);
    }
    if (v < 0) {
        return CFGSTORE_E_IO;
    }
    if (v > 0) {
        return CFGSTORE_E_VERIFY;
    }
    if (io->write(io->ctx, target, CFGSTORE_MARKER_OFF, zero, sizeof(zero)) != 0) {
        return CFGSTORE_E_IO;
    }
    if (io->read(io->ctx, target, CFGSTORE_MARKER_OFF, marker, sizeof(marker)) != 0) {
        return CFGSTORE_E_IO;
    }
    if (get32(marker) != CFGSTORE_MARKER_COMMITTED) {
        return CFGSTORE_E_VERIFY;
    }
    if (info != NULL) {
        info->slot = target;
        info->seq = seq;
        info->len = (uint32_t)len;
        info->crc32 = crc;
    }
    return CFGSTORE_OK;
}

const char *cfgstore_err_str(cfgstore_err_t e)
{
    switch (e) {
    case CFGSTORE_OK:       return "OK";
    case CFGSTORE_E_PARAM:  return "E_PARAM";
    case CFGSTORE_E_NONE:   return "E_NONE";
    case CFGSTORE_E_IO:     return "E_IO";
    case CFGSTORE_E_VERIFY: return "E_VERIFY";
    default:                return "E_PARAM";
    }
}
