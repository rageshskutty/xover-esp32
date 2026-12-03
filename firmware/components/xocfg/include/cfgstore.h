#ifndef CFGSTORE_H
#define CFGSTORE_H

/* V1-03 CFG-STORE: A/B configuration record (ADR 0023 D5). Pure C, core 0 only. */

#include <stddef.h>
#include <stdint.h>

#define CFGSTORE_MAGIC            UINT32_C(0x31464358) /* "XCF1" */
#define CFGSTORE_SCHEMA           1U
#define CFGSTORE_HDR_BYTES        32U
#define CFGSTORE_MARKER_OFF       20U
#define CFGSTORE_MARKER_STAGED    UINT32_C(0xFFFFFFFF)
#define CFGSTORE_MARKER_COMMITTED UINT32_C(0x00000000)
#define CFGSTORE_PAYLOAD_MAX      32768U
#define CFGSTORE_SLOT_BYTES       (CFGSTORE_HDR_BYTES + CFGSTORE_PAYLOAD_MAX)
#define CFGSTORE_CHUNK            256U   /* stack buffer for streamed CRC and verify */

typedef enum { CFGSTORE_OK = 0, CFGSTORE_E_PARAM, CFGSTORE_E_NONE, CFGSTORE_E_IO,
               CFGSTORE_E_VERIFY } cfgstore_err_t;
/* All callbacks return 0 on success. write has NOR semantics: it can only clear bits. */
typedef struct {
    void *ctx;
    int (*read)(void *ctx, uint8_t slot, size_t off, void *buf, size_t len);
    int (*erase)(void *ctx, uint8_t slot);                    /* whole slot to 0xFF */
    int (*write)(void *ctx, uint8_t slot, size_t off, const void *buf, size_t len);
} cfgstore_io_t;
typedef struct { uint8_t slot; uint32_t seq; uint32_t len; uint32_t crc32; } cfgstore_info_t;

uint32_t cfgstore_crc32_update(uint32_t crc, const uint8_t *p, size_t n); /* start 0, IEEE reflected */
/* Loads the committed record with the newest seq into buf (cap >= its len). */
cfgstore_err_t cfgstore_load(const cfgstore_io_t *io, uint8_t *buf, size_t cap, cfgstore_info_t *info);
/* Writes doc as the new committed record into the slot not holding the active one. */
cfgstore_err_t cfgstore_save(const cfgstore_io_t *io, const uint8_t *doc, size_t len, cfgstore_info_t *info);
const char *cfgstore_err_str(cfgstore_err_t e); /* "OK","E_PARAM","E_NONE","E_IO","E_VERIFY" */

#endif
