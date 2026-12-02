#ifndef PROT_STORE_H
#define PROT_STORE_H

/*
 * Committed protected-block record (ADR 0021): a versioned binary record in
 * two storage slots (NVS keys on target, a RAM shim in host tests).
 *
 * Record = 20-byte header + payload, all little endian:
 *   u32 magic PROT_STORE_MAGIC, u16 schema PROT_STORE_SCHEMA, u16 reserved 0,
 *   u32 seq (generation; the newer valid slot wins, wrap-safe),
 *   u32 payload length, u32 CRC-32 (IEEE 802.3, reflected 0xEDB88320) over
 *   header bytes 0..15 followed by the payload.
 * Payload: u8 n_outputs; per output: u8 id_len, id bytes, u8 n_weighting,
 *   per filter {u8 type, f64 f_hz, f64 q, f64 gain_db}, f64 peak_threshold_dbfs,
 *   f64 hold_ms, u8 n_thermal, per stage {f64 rms_threshold_dbfs, f64 rms_tau_ms},
 *   f64 release_ms, f64 ceiling_dbfs, f64 peak_gain_cap_db.
 *
 * Save writes the slot that does not hold the active record, reads it back
 * and compares, and only then does the new record (higher seq) become the
 * active one. Power loss at any point leaves the old record or the new one,
 * never a half record. A missing, corrupt or ambiguous record loads as
 * PROT_STORE_E_NONE: the caller stays muted (S2, ADR 0014 P4).
 * No ESP-IDF includes; core 0 only.
 */

#include <stddef.h>
#include <stdint.h>

#include "prot_block.h"

#define PROT_STORE_MAGIC   UINT32_C(0x31425058) /* "XPB1" */
#define PROT_STORE_SCHEMA  1U
#define PROT_STORE_HDR_BYTES 20U
#define PROT_STORE_SLOTS   2U
/* 1 + 8 * (1 + 31 + 1 + 4 * 25 + 8 + 8 + 1 + 2 * 16 + 8 + 8 + 8) */
#define PROT_STORE_PAYLOAD_MAX (1U + PROT_MAX_OUTPUTS * (1U + PROT_ID_MAX + 1U + \
    PROT_MAX_WEIGHTING * 25U + 16U + 1U + PROT_MAX_THERMAL * 16U + 24U))
#define PROT_STORE_RECORD_MAX (PROT_STORE_HDR_BYTES + PROT_STORE_PAYLOAD_MAX)

typedef enum {
    PROT_STORE_OK = 0,
    PROT_STORE_E_PARAM,    /* NULL argument or io without callbacks */
    PROT_STORE_E_NONE,     /* no valid record: stay muted */
    PROT_STORE_E_INVALID,  /* block to save is not a valid protection block */
    PROT_STORE_E_IO,       /* storage write failed; the old record is unchanged */
    PROT_STORE_E_VERIFY    /* read-back differs; the old record stays active */
} prot_store_err_t;

typedef enum {
    PROT_IO_OK = 0,
    PROT_IO_NOT_FOUND,
    PROT_IO_ERR
} prot_io_rc_t;

/* Storage shim. write must be durable when it returns PROT_IO_OK. */
typedef struct {
    void *ctx;
    prot_io_rc_t (*read)(void *ctx, uint8_t slot, uint8_t *buf, size_t cap, size_t *len);
    prot_io_rc_t (*write)(void *ctx, uint8_t slot, const uint8_t *buf, size_t len);
} prot_store_io_t;

/* Caller-owned work buffers (no allocation, small stacks). */
typedef struct {
    uint8_t a[PROT_STORE_RECORD_MAX];
    uint8_t b[PROT_STORE_RECORD_MAX];
} prot_store_scratch_t;

typedef struct {
    uint8_t slot;   /* active slot 0 or 1 */
    uint32_t seq;
    uint32_t crc32; /* record CRC, for the audit log (ADR 0014 P3) */
} prot_store_info_t;

/* CRC-32 (IEEE). crc32("123456789") = 0xCBF43926; NULL or 0 bytes give 0. */
uint32_t prot_store_crc32(const uint8_t *data, size_t len);

/* Encodes a record; returns its length, or 0 if the block is invalid or cap is short. */
size_t prot_store_encode(const prot_block_t *blk, uint32_t seq, uint8_t *buf, size_t cap);

/* Decodes and fully checks a record; out may be NULL (check only). */
prot_store_err_t prot_store_decode(const uint8_t *buf, size_t len, prot_block_t *out,
                                   uint32_t *seq);

/* Loads the active record. On any error *out is zeroed. info may be NULL. */
prot_store_err_t prot_store_load(const prot_store_io_t *io, prot_store_scratch_t *s,
                                 prot_block_t *out, prot_store_info_t *info);

/* Saves blk as the new active record (two-slot protocol above). info may be NULL. */
prot_store_err_t prot_store_save(const prot_store_io_t *io, prot_store_scratch_t *s,
                                 const prot_block_t *blk, prot_store_info_t *info);

const char *prot_store_err_str(prot_store_err_t e);

#endif /* PROT_STORE_H */
