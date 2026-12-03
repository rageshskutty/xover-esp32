/* V1-03 CFG-STORE: A/B record, ADR 0023 D5. RAM flash shim with NOR semantics. */
#include "cfgstore.h"

#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

typedef struct {
    uint8_t slot[2][CFGSTORE_SLOT_BYTES];
    long fail_after;   /* -1 = never; else bytes still allowed to be written */
    long corrupt_off;  /* -1 = never; else slot offset whose written byte is inverted */
} shim_t;

static int sh_read(void *ctx, uint8_t slot, size_t off, void *buf, size_t len)
{
    const shim_t *s = ctx;
    if (slot > 1U || off + len > CFGSTORE_SLOT_BYTES) { return -1; }
    memcpy(buf, &s->slot[slot][off], len);
    return 0;
}

static int sh_erase(void *ctx, uint8_t slot)
{
    shim_t *s = ctx;
    if (slot > 1U) { return -1; }
    memset(s->slot[slot], 0xFF, CFGSTORE_SLOT_BYTES);
    return 0;
}

static int sh_write(void *ctx, uint8_t slot, size_t off, const void *buf, size_t len)
{
    shim_t *s = ctx;
    const uint8_t *src = buf;
    if (slot > 1U || off + len > CFGSTORE_SLOT_BYTES) { return -1; }
    for (size_t i = 0; i < len; i++) {
        uint8_t v = src[i];
        if (s->fail_after == 0) { return -1; }
        if (s->fail_after > 0) { s->fail_after--; }
        if (s->corrupt_off >= 0 && (size_t)s->corrupt_off == off + i) { v = (uint8_t)~v; }
        s->slot[slot][off + i] &= v;
    }
    return 0;
}

static void shim_init(shim_t *s, cfgstore_io_t *io)
{
    memset(s->slot, 0xFF, sizeof(s->slot));
    s->fail_after = -1;
    s->corrupt_off = -1;
    io->ctx = s;
    io->read = sh_read;
    io->erase = sh_erase;
    io->write = sh_write;
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

/* Test-side encoder: committed record straight into a slot. */
static void encode(shim_t *s, uint8_t slot, uint32_t seq, const uint8_t *doc, uint32_t len)
{
    uint8_t *r = s->slot[slot];
    memset(r, 0xFF, CFGSTORE_SLOT_BYTES);
    put32(r, CFGSTORE_MAGIC);
    r[4] = 1U; r[5] = 0U; r[6] = 0U; r[7] = 0U;
    put32(r + 8, seq);
    put32(r + 12, len);
    memcpy(r + CFGSTORE_HDR_BYTES, doc, len);
    uint32_t c = cfgstore_crc32_update(0U, r, 16U);
    c = cfgstore_crc32_update(c, r + CFGSTORE_HDR_BYTES, len);
    put32(r + 16, c);
    put32(r + CFGSTORE_MARKER_OFF, CFGSTORE_MARKER_COMMITTED);
}

int main(void)
{
    static shim_t sh, cp;
    static uint8_t buf[CFGSTORE_PAYLOAD_MAX];
    cfgstore_io_t io, io2;
    cfgstore_info_t info;
    shim_init(&sh, &io);

    CHECK(cfgstore_crc32_update(0U, (const uint8_t *)"123456789", 9U) == UINT32_C(0xCBF43926));
    {
        uint32_t c = cfgstore_crc32_update(0U, (const uint8_t *)"1234", 4U);
        c = cfgstore_crc32_update(c, (const uint8_t *)"56789", 5U);
        CHECK(c == UINT32_C(0xCBF43926));
    }

    /* 1 fresh */
    CHECK(cfgstore_load(&io, buf, sizeof(buf), &info) == CFGSTORE_E_NONE);

    /* 2, 3 save and load */
    CHECK(cfgstore_save(&io, (const uint8_t *)"doc1", 4U, &info) == CFGSTORE_OK);
    CHECK(info.slot == 0U && info.seq == 1U && info.len == 4U);
    memset(buf, 0, sizeof(buf));
    CHECK(cfgstore_load(&io, buf, sizeof(buf), &info) == CFGSTORE_OK);
    CHECK(info.len == 4U && memcmp(buf, "doc1", 4U) == 0);
    CHECK(cfgstore_save(&io, (const uint8_t *)"doc22", 5U, &info) == CFGSTORE_OK);
    CHECK(info.slot == 1U && info.seq == 2U);
    CHECK(cfgstore_load(&io, buf, sizeof(buf), &info) == CFGSTORE_OK);
    CHECK(info.len == 5U && memcmp(buf, "doc22", 5U) == 0);
    CHECK(cfgstore_save(&io, (const uint8_t *)"doc333", 6U, &info) == CFGSTORE_OK);
    CHECK(info.slot == 0U && info.seq == 3U);
    CHECK(cfgstore_load(&io, buf, sizeof(buf), &info) == CFGSTORE_OK);
    CHECK(info.slot == 0U && info.seq == 3U && memcmp(buf, "doc333", 6U) == 0);

    /* 4 power loss at every byte */
    {
        uint8_t a[100], b[100];
        int iters = 0;
        memset(a, 'A', sizeof(a));
        memset(b, 'B', sizeof(b));
        shim_init(&sh, &io);
        CHECK(cfgstore_save(&io, a, sizeof(a), &info) == CFGSTORE_OK);
        for (long n = 0; n < 32 + 100 + 4; n++) {
            shim_init(&cp, &io2);
            memcpy(cp.slot, sh.slot, sizeof(sh.slot));
            cp.fail_after = n;
            CHECK(cfgstore_save(&io2, b, sizeof(b), &info) == CFGSTORE_E_IO);
            cp.fail_after = -1;
            CHECK(cfgstore_load(&io2, buf, sizeof(buf), &info) == CFGSTORE_OK);
            CHECK(info.seq == 1U && info.len == 100U && memcmp(buf, a, 100U) == 0);
            iters++;
        }
        CHECK(iters == 136);
    }

    /* 5 bit flips */
    {
        uint8_t a[100];
        memset(a, 'A', sizeof(a));
        shim_init(&sh, &io);
        CHECK(cfgstore_save(&io, a, sizeof(a), &info) == CFGSTORE_OK);
        for (size_t byte = 0; byte < CFGSTORE_HDR_BYTES + 100U; byte++) {
            if (byte >= 20U && byte < CFGSTORE_HDR_BYTES) { continue; }
            for (unsigned bit = 0; bit < 8U; bit++) {
                sh.slot[0][byte] ^= (uint8_t)(1U << bit);
                CHECK(cfgstore_load(&io, buf, sizeof(buf), &info) == CFGSTORE_E_NONE);
                sh.slot[0][byte] ^= (uint8_t)(1U << bit);
            }
        }
        CHECK(cfgstore_load(&io, buf, sizeof(buf), &info) == CFGSTORE_OK);
        for (size_t k = 0; k < 4U; k++) {
            for (unsigned bit = 0; bit < 8U; bit++) {
                sh.slot[0][CFGSTORE_MARKER_OFF + k] |= (uint8_t)(1U << bit);
                CHECK(cfgstore_load(&io, buf, sizeof(buf), &info) == CFGSTORE_E_NONE);
                sh.slot[0][CFGSTORE_MARKER_OFF + k] &= (uint8_t)~(1U << bit);
            }
        }
        CHECK(cfgstore_load(&io, buf, sizeof(buf), &info) == CFGSTORE_OK);
    }

    /* 6 seq wrap */
    shim_init(&sh, &io);
    encode(&sh, 0U, UINT32_C(0xFFFFFFFF), (const uint8_t *)"old", 3U);
    encode(&sh, 1U, 0U, (const uint8_t *)"new", 3U);
    CHECK(cfgstore_load(&io, buf, sizeof(buf), &info) == CFGSTORE_OK);
    CHECK(info.slot == 1U && memcmp(buf, "new", 3U) == 0);

    /* 7 equal seq */
    encode(&sh, 0U, 5U, (const uint8_t *)"aaa", 3U);
    encode(&sh, 1U, 5U, (const uint8_t *)"bbb", 3U);
    CHECK(cfgstore_load(&io, buf, sizeof(buf), &info) == CFGSTORE_E_NONE);
    encode(&sh, 1U, 5U, (const uint8_t *)"aaa", 3U);
    CHECK(cfgstore_load(&io, buf, sizeof(buf), &info) == CFGSTORE_OK);
    CHECK(info.slot == 0U);

    /* 8 verify */
    {
        uint8_t a[100];
        memset(a, 'A', sizeof(a));
        shim_init(&sh, &io);
        CHECK(cfgstore_save(&io, a, sizeof(a), &info) == CFGSTORE_OK);
        sh.corrupt_off = (long)CFGSTORE_HDR_BYTES + 5;
        CHECK(cfgstore_save(&io, (const uint8_t *)"zzzzzzzzzz", 10U, &info) == CFGSTORE_E_VERIFY);
        sh.corrupt_off = -1;
        CHECK(cfgstore_load(&io, buf, sizeof(buf), &info) == CFGSTORE_OK);
        CHECK(info.seq == 1U && info.len == 100U);
    }

    /* 9 params */
    {
        static uint8_t big[CFGSTORE_PAYLOAD_MAX + 1U];
        uint8_t small[2];
        shim_init(&sh, &io);
        CHECK(cfgstore_save(&io, (const uint8_t *)"abcdef", 6U, &info) == CFGSTORE_OK);
        CHECK(cfgstore_load(&io, small, sizeof(small), &info) == CFGSTORE_E_PARAM);
        CHECK(cfgstore_load(NULL, buf, sizeof(buf), &info) == CFGSTORE_E_PARAM);
        CHECK(cfgstore_save(NULL, buf, 4U, &info) == CFGSTORE_E_PARAM);
        CHECK(cfgstore_save(&io, big, 0U, &info) == CFGSTORE_E_PARAM);
        CHECK(cfgstore_save(&io, big, CFGSTORE_PAYLOAD_MAX + 1U, &info) == CFGSTORE_E_PARAM);
        CHECK(cfgstore_save(&io, NULL, 4U, &info) == CFGSTORE_E_PARAM);
        CHECK(strcmp(cfgstore_err_str(CFGSTORE_E_VERIFY), "E_VERIFY") == 0);
        CHECK(strcmp(cfgstore_err_str(CFGSTORE_OK), "OK") == 0);
    }

    printf("PASS: test_config_slot\n");
    return 0;
}
