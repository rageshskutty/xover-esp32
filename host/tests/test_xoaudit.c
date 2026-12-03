/* V1-10 AUDIT: bounded event log, pure host tests (ADR 0023 D12). */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "xoaudit.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

typedef struct {
    uint8_t entries[XOAUDIT_ENTRIES][XOAUDIT_ENTRY_BYTES];
    bool written[XOAUDIT_ENTRIES];
    uint32_t head;
    bool head_written;
    bool fail_set;
} shim_t;

static int shim_get(void *ctx, uint8_t idx, uint8_t buf[XOAUDIT_ENTRY_BYTES])
{
    shim_t *s = (shim_t *)ctx;
    if (!s->written[idx]) {
        return 1;
    }
    memcpy(buf, s->entries[idx], XOAUDIT_ENTRY_BYTES);
    return 0;
}

static int shim_set(void *ctx, uint8_t idx, const uint8_t buf[XOAUDIT_ENTRY_BYTES])
{
    shim_t *s = (shim_t *)ctx;
    if (s->fail_set) {
        return -1;
    }
    memcpy(s->entries[idx], buf, XOAUDIT_ENTRY_BYTES);
    s->written[idx] = true;
    return 0;
}

static int shim_get_head(void *ctx, uint32_t *head)
{
    shim_t *s = (shim_t *)ctx;
    if (!s->head_written) {
        return 1;
    }
    *head = s->head;
    return 0;
}

static int shim_set_head(void *ctx, uint32_t head)
{
    shim_t *s = (shim_t *)ctx;
    s->head = head;
    s->head_written = true;
    return 0;
}

static xoaudit_io_t make_io(shim_t *s)
{
    xoaudit_io_t io;
    io.ctx = s;
    io.get = shim_get;
    io.set = shim_set;
    io.get_head = shim_get_head;
    io.set_head = shim_set_head;
    return io;
}

static int test_encode_vector(void)
{
    const xoaudit_entry_t e = { 0x01020304U, 5U, 4U, 2U, 0xCBF43926U };
    const uint8_t expect[XOAUDIT_ENTRY_BYTES] = {
        0x04, 0x03, 0x02, 0x01, 0x05, 0x00, 0x00, 0x00,
        0x04, 0x02, 0x00, 0x00, 0x26, 0x39, 0xF4, 0xCB
    };
    uint8_t out[XOAUDIT_ENTRY_BYTES];
    xoaudit_encode(&e, out);
    CHECK(memcmp(out, expect, XOAUDIT_ENTRY_BYTES) == 0);
    return 0;
}

static int test_round_trip(void)
{
    const xoaudit_entry_t e = { 0xFFFFFFFFU, 0xDEADBEEFU, 8U, 255U, 1U };
    uint8_t buf[XOAUDIT_ENTRY_BYTES];
    xoaudit_entry_t d;
    xoaudit_encode(&e, buf);
    CHECK(xoaudit_decode(buf, &d));
    CHECK(d.seq == e.seq);
    CHECK(d.uptime_s == e.uptime_s);
    CHECK(d.event == e.event);
    CHECK(d.reason == e.reason);
    CHECK(d.detail == e.detail);
    return 0;
}

static int test_decode_rejects(void)
{
    const xoaudit_entry_t e = { 1U, 2U, 3U, 0U, 0U };
    uint8_t buf[XOAUDIT_ENTRY_BYTES];
    xoaudit_entry_t d;
    xoaudit_encode(&e, buf);

    buf[10] = 1U;
    CHECK(!xoaudit_decode(buf, &d));
    buf[10] = 0U;
    buf[11] = 1U;
    CHECK(!xoaudit_decode(buf, &d));
    buf[11] = 0U;

    buf[8] = 0U;
    CHECK(!xoaudit_decode(buf, &d));
    buf[8] = 9U;
    CHECK(!xoaudit_decode(buf, &d));
    buf[8] = 8U;
    CHECK(xoaudit_decode(buf, &d));
    return 0;
}

static int test_ring_wrap_and_read(void)
{
    shim_t s;
    xoaudit_io_t io;
    xoaudit_t a;
    xoaudit_entry_t out[100];
    size_t n;
    uint32_t i;

    memset(&s, 0, sizeof s);
    io = make_io(&s);
    CHECK(xoaudit_open(&a, &io) == 0);
    CHECK(a.head == 0U);

    for (i = 0U; i < 70U; i++) {
        CHECK(xoaudit_append(&a, i, XOAUDIT_EV_BOOT, 0U, i) == 0);
    }
    CHECK(s.head == 70U);
    CHECK(a.head == 70U);

    n = xoaudit_read_recent(&a, out, 100U);
    CHECK(n == 64U);
    for (i = 0U; i < 64U; i++) {
        CHECK(out[i].seq == 69U - i);
        CHECK(out[i].detail == 69U - i);
    }
    CHECK(out[0].event == XOAUDIT_EV_BOOT);

    n = xoaudit_read_recent(&a, out, 3U);
    CHECK(n == 3U);
    CHECK(out[0].seq == 69U);
    CHECK(out[2].seq == 67U);
    return 0;
}

static int test_reopen_continues(void)
{
    shim_t s;
    xoaudit_io_t io;
    xoaudit_t a;
    uint32_t i;

    memset(&s, 0, sizeof s);
    io = make_io(&s);
    CHECK(xoaudit_open(&a, &io) == 0);
    for (i = 0U; i < 70U; i++) {
        CHECK(xoaudit_append(&a, i, XOAUDIT_EV_ARM, 0U, 0U) == 0);
    }

    CHECK(xoaudit_open(&a, &io) == 0);
    CHECK(a.head == 70U);
    CHECK(xoaudit_append(&a, 0U, XOAUDIT_EV_DISARM, 0U, 0U) == 0);
    CHECK(s.head == 71U);
    CHECK(s.written[70U % XOAUDIT_ENTRIES]);
    return 0;
}

static int test_set_failure(void)
{
    shim_t s;
    xoaudit_io_t io;
    xoaudit_t a;

    memset(&s, 0, sizeof s);
    io = make_io(&s);
    CHECK(xoaudit_open(&a, &io) == 0);
    CHECK(xoaudit_append(&a, 1U, XOAUDIT_EV_FAULT, 0U, 0U) == 0);
    CHECK(s.head == 1U);

    s.fail_set = true;
    CHECK(xoaudit_append(&a, 2U, XOAUDIT_EV_FAULT, 0U, 0U) == -1);
    CHECK(s.head == 1U);
    CHECK(a.head == 1U);
    return 0;
}

int main(void)
{
    if (test_encode_vector() != 0) return 1;
    if (test_round_trip() != 0) return 1;
    if (test_decode_rejects() != 0) return 1;
    if (test_ring_wrap_and_read() != 0) return 1;
    if (test_reopen_continues() != 0) return 1;
    if (test_set_failure() != 0) return 1;
    printf("PASS: test_xoaudit\n");
    return 0;
}
