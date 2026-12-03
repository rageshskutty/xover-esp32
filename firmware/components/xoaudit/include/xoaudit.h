/* AUDIT: bounded persistent event log, pure ring logic (ADR 0023 D12).
 * Values and tokens are never stored in an entry. */
#ifndef XOAUDIT_H
#define XOAUDIT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define XOAUDIT_ENTRIES     64U
#define XOAUDIT_ENTRY_BYTES 16U

typedef enum { XOAUDIT_EV_ARM = 1, XOAUDIT_EV_DISARM = 2, XOAUDIT_EV_AUTH_FAIL = 3,
               XOAUDIT_EV_PROT_COMMIT = 4, XOAUDIT_EV_CFG_COMMIT = 5, XOAUDIT_EV_CFG_APPLY = 6,
               XOAUDIT_EV_FAULT = 7, XOAUDIT_EV_BOOT = 8 } xoaudit_event_t;
typedef struct { uint32_t seq; uint32_t uptime_s; uint8_t event; uint8_t reason; uint32_t detail; } xoaudit_entry_t;
/* LE: seq[0..3] uptime[4..7] event[8] reason[9] 0[10..11] detail[12..15] */
void xoaudit_encode(const xoaudit_entry_t *e, uint8_t out[XOAUDIT_ENTRY_BYTES]);
bool xoaudit_decode(const uint8_t in[XOAUDIT_ENTRY_BYTES], xoaudit_entry_t *e); /* false: reserved != 0 or event not 1..8 */
typedef struct {
    void *ctx;
    int (*get)(void *ctx, uint8_t idx, uint8_t buf[XOAUDIT_ENTRY_BYTES]); /* 0 ok, 1 missing, <0 error */
    int (*set)(void *ctx, uint8_t idx, const uint8_t buf[XOAUDIT_ENTRY_BYTES]);
    int (*get_head)(void *ctx, uint32_t *head);                          /* 0 ok, 1 missing */
    int (*set_head)(void *ctx, uint32_t head);
} xoaudit_io_t;
typedef struct { const xoaudit_io_t *io; uint32_t head; } xoaudit_t; /* head = next seq */
int xoaudit_open(xoaudit_t *a, const xoaudit_io_t *io);     /* missing head -> 0; error -> -1 */
/* Writes entry seq = head at index head % 64, then set_head(head + 1). 0 ok, -1 error. */
int xoaudit_append(xoaudit_t *a, uint32_t uptime_s, uint8_t event, uint8_t reason, uint32_t detail);
/* Newest first, at most min(max, 64, head) entries; undecodable entries are skipped. */
size_t xoaudit_read_recent(const xoaudit_t *a, xoaudit_entry_t *out, size_t max);

#endif /* XOAUDIT_H */
