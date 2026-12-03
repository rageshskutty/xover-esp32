/* AUDIT: bounded event log ring logic (ADR 0023 D12). Pure C, no ESP-IDF includes. */
#include "xoaudit.h"

#define XOAUDIT_EV_MIN 1U
#define XOAUDIT_EV_MAX 8U
#define XOAUDIT_OFF_SEQ 0U
#define XOAUDIT_OFF_UPTIME 4U
#define XOAUDIT_OFF_EVENT 8U
#define XOAUDIT_OFF_REASON 9U
#define XOAUDIT_OFF_RESERVED 10U
#define XOAUDIT_OFF_DETAIL 12U
#define XOAUDIT_BYTE_SHIFT 8U

static void put_u32le(uint8_t *dst, uint32_t v)
{
    uint32_t i;
    for (i = 0U; i < 4U; i++) {
        dst[i] = (uint8_t)((v >> (i * XOAUDIT_BYTE_SHIFT)) & 0xFFU);
    }
}

static uint32_t get_u32le(const uint8_t *src)
{
    uint32_t v = 0U;
    uint32_t i;
    for (i = 0U; i < 4U; i++) {
        v |= ((uint32_t)src[i]) << (i * XOAUDIT_BYTE_SHIFT);
    }
    return v;
}

void xoaudit_encode(const xoaudit_entry_t *e, uint8_t out[XOAUDIT_ENTRY_BYTES])
{
    put_u32le(&out[XOAUDIT_OFF_SEQ], e->seq);
    put_u32le(&out[XOAUDIT_OFF_UPTIME], e->uptime_s);
    out[XOAUDIT_OFF_EVENT] = e->event;
    out[XOAUDIT_OFF_REASON] = e->reason;
    out[XOAUDIT_OFF_RESERVED] = 0U;
    out[XOAUDIT_OFF_RESERVED + 1U] = 0U;
    put_u32le(&out[XOAUDIT_OFF_DETAIL], e->detail);
}

bool xoaudit_decode(const uint8_t in[XOAUDIT_ENTRY_BYTES], xoaudit_entry_t *e)
{
    uint32_t event = in[XOAUDIT_OFF_EVENT];
    if (in[XOAUDIT_OFF_RESERVED] != 0U || in[XOAUDIT_OFF_RESERVED + 1U] != 0U) {
        return false;
    }
    if (event < XOAUDIT_EV_MIN || event > XOAUDIT_EV_MAX) {
        return false;
    }
    e->seq = get_u32le(&in[XOAUDIT_OFF_SEQ]);
    e->uptime_s = get_u32le(&in[XOAUDIT_OFF_UPTIME]);
    e->event = in[XOAUDIT_OFF_EVENT];
    e->reason = in[XOAUDIT_OFF_REASON];
    e->detail = get_u32le(&in[XOAUDIT_OFF_DETAIL]);
    return true;
}

int xoaudit_open(xoaudit_t *a, const xoaudit_io_t *io)
{
    uint32_t head = 0U;
    int rc;
    if (a == NULL || io == NULL) {
        return -1;
    }
    rc = io->get_head(io->ctx, &head);
    if (rc < 0) {
        return -1;
    }
    a->io = io;
    a->head = (rc == 0) ? head : 0U;
    return 0;
}

int xoaudit_append(xoaudit_t *a, uint32_t uptime_s, uint8_t event, uint8_t reason, uint32_t detail)
{
    xoaudit_entry_t e;
    uint8_t buf[XOAUDIT_ENTRY_BYTES];
    uint8_t idx;
    if (a == NULL || a->io == NULL) {
        return -1;
    }
    e.seq = a->head;
    e.uptime_s = uptime_s;
    e.event = event;
    e.reason = reason;
    e.detail = detail;
    xoaudit_encode(&e, buf);
    idx = (uint8_t)(a->head % XOAUDIT_ENTRIES);
    if (a->io->set(a->io->ctx, idx, buf) != 0) {
        return -1;
    }
    if (a->io->set_head(a->io->ctx, a->head + 1U) != 0) {
        return -1;
    }
    a->head = a->head + 1U;
    return 0;
}

size_t xoaudit_read_recent(const xoaudit_t *a, xoaudit_entry_t *out, size_t max)
{
    size_t stored;
    size_t limit;
    size_t count = 0U;
    size_t i;
    if (a == NULL || a->io == NULL || out == NULL) {
        return 0U;
    }
    stored = (a->head < XOAUDIT_ENTRIES) ? (size_t)a->head : (size_t)XOAUDIT_ENTRIES;
    limit = (max < stored) ? max : stored;
    for (i = 0U; i < stored && count < limit; i++) {
        uint32_t seq = a->head - 1U - (uint32_t)i;
        uint8_t idx = (uint8_t)(seq % XOAUDIT_ENTRIES);
        uint8_t buf[XOAUDIT_ENTRY_BYTES];
        xoaudit_entry_t e;
        if (a->io->get(a->io->ctx, idx, buf) != 0) {
            continue;
        }
        if (!xoaudit_decode(buf, &e)) {
            continue;
        }
        out[count] = e;
        count++;
    }
    return count;
}
