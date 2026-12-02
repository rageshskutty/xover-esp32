/* PROT-STORE: two-slot protected-block record store with a RAM NVS shim. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "prot_store.h"

static int g_fail;

#define CHECK(cond) do { if (!(cond)) { g_fail++; \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

/* ---- RAM shim with fault injection ---- */

typedef struct {
    uint8_t data[PROT_STORE_SLOTS][PROT_STORE_RECORD_MAX];
    size_t len[PROT_STORE_SLOTS];
    bool present[PROT_STORE_SLOTS];
    int fail_write;      /* 1: next write returns ERR and changes nothing */
    long tear_at;        /* >= 0: next write stores only this many new bytes, then "power loss" */
    int flip_readback;   /* n > 0: the n-th read from now returns one flipped bit */
    int fail_read_slot;  /* slot index whose reads return ERR, or -1 */
    unsigned writes;
} shim_t;

static prot_io_rc_t shim_read(void *ctx, uint8_t slot, uint8_t *buf, size_t cap, size_t *len)
{
    shim_t *s = ctx;
    bool flip = false;
    if (s->flip_readback > 0) {
        s->flip_readback--;
        flip = (s->flip_readback == 0);
    }
    if (slot >= PROT_STORE_SLOTS || (int)slot == s->fail_read_slot) {
        return PROT_IO_ERR;
    }
    if (!s->present[slot]) {
        return PROT_IO_NOT_FOUND;
    }
    if (s->len[slot] > cap) {
        return PROT_IO_ERR;
    }
    memcpy(buf, s->data[slot], s->len[slot]);
    *len = s->len[slot];
    if (flip && s->len[slot] > 30U) {
        buf[30] ^= 0x04U;
    }
    return PROT_IO_OK;
}

static prot_io_rc_t shim_write(void *ctx, uint8_t slot, const uint8_t *buf, size_t len)
{
    shim_t *s = ctx;
    s->writes++;
    if (slot >= PROT_STORE_SLOTS || len > PROT_STORE_RECORD_MAX) {
        return PROT_IO_ERR;
    }
    if (s->fail_write != 0) {
        s->fail_write = 0;
        return PROT_IO_ERR;
    }
    if (s->tear_at >= 0) {
        /* Worst case raw flash: new prefix, old bytes after it, new length. */
        const size_t k = (size_t)s->tear_at < len ? (size_t)s->tear_at : len;
        memcpy(s->data[slot], buf, k);
        s->len[slot] = len;
        s->present[slot] = true;
        s->tear_at = -1;
        return PROT_IO_ERR;
    }
    memcpy(s->data[slot], buf, len);
    s->len[slot] = len;
    s->present[slot] = true;
    return PROT_IO_OK;
}

static void shim_init(shim_t *s, prot_store_io_t *io)
{
    memset(s, 0, sizeof(*s));
    s->tear_at = -1;
    s->fail_read_slot = -1;
    io->ctx = s;
    io->read = shim_read;
    io->write = shim_write;
}

/* ---- sample blocks ---- */

static void sample_block(prot_block_t *b, double ceiling)
{
    memset(b, 0, sizeof(*b));
    b->n_outputs = 3U;
    const char *ids[3] = { "left_woofer", "right_tweeter", "sub" };
    for (uint8_t i = 0U; i < 3U; i++) {
        prot_output_t *o = &b->out[i];
        memcpy(o->id, ids[i], strlen(ids[i]) + 1U);
        o->n_weighting = i;
        for (uint8_t k = 0U; k < i; k++) {
            o->weighting[k].type = (k == 0U) ? DSPCHAIN_F_HP2 : DSPCHAIN_F_PEQ;
            o->weighting[k].f_hz = 1000.0 + 0.1 * (double)k;
            o->weighting[k].q = 0.7071067811865476;
            o->weighting[k].gain_db = (k == 0U) ? 0.0 : -3.5;
        }
        o->peak_threshold_dbfs = -6.25;
        o->hold_ms = 20.0;
        o->n_thermal = (uint8_t)(1U + (i % 2U));
        o->thermal[0].rms_threshold_dbfs = -12.0;
        o->thermal[0].rms_tau_ms = 250.0;
        o->thermal[1].rms_threshold_dbfs = (o->n_thermal == 2U) ? -15.0 : 0.0;
        o->thermal[1].rms_tau_ms = (o->n_thermal == 2U) ? 5000.0 : 0.0;
        o->release_ms = 150.0;
        o->ceiling_dbfs = ceiling;
        o->peak_gain_cap_db = 18.0;
    }
}

static void full_block(prot_block_t *b)
{
    memset(b, 0, sizeof(*b));
    b->n_outputs = PROT_MAX_OUTPUTS;
    for (uint8_t i = 0U; i < PROT_MAX_OUTPUTS; i++) {
        prot_output_t *o = &b->out[i];
        memset(o->id, 'a', PROT_ID_MAX);
        o->id[PROT_ID_MAX - 1U] = (char)('0' + i);
        o->id[PROT_ID_MAX] = '\0';
        o->n_weighting = PROT_MAX_WEIGHTING;
        for (uint8_t k = 0U; k < PROT_MAX_WEIGHTING; k++) {
            o->weighting[k].type = DSPCHAIN_F_NOTCH;
            o->weighting[k].f_hz = 21599.0;
            o->weighting[k].q = 20.0;
        }
        o->n_thermal = PROT_MAX_THERMAL;
        o->thermal[0].rms_tau_ms = 100.0;
        o->thermal[1].rms_tau_ms = 60000.0;
        o->release_ms = 5000.0;
        o->peak_gain_cap_db = 18.0;
    }
}

/* ---- tests ---- */

static void test_crc32(void)
{
    const uint8_t s[] = "123456789";
    CHECK(prot_store_crc32(s, 9U) == UINT32_C(0xCBF43926));
    CHECK(prot_store_crc32(NULL, 9U) == 0U);
    CHECK(prot_store_crc32(s, 0U) == 0U);
}

static void test_encode_decode(void)
{
    prot_block_t a, b;
    uint8_t buf[PROT_STORE_RECORD_MAX];
    sample_block(&a, -1.0);
    const size_t len = prot_store_encode(&a, 7U, buf, sizeof(buf));
    CHECK(len > PROT_STORE_HDR_BYTES);
    /* Header fields, little endian. */
    CHECK(buf[0] == 0x58U && buf[1] == 0x50U && buf[2] == 0x42U && buf[3] == 0x31U);
    CHECK(buf[4] == 1U && buf[5] == 0U && buf[6] == 0U && buf[7] == 0U);
    CHECK(buf[8] == 7U && buf[9] == 0U);
    const uint32_t plen = (uint32_t)buf[12] | ((uint32_t)buf[13] << 8);
    CHECK((size_t)plen == len - PROT_STORE_HDR_BYTES);
    uint32_t seq = 0U;
    CHECK(prot_store_decode(buf, len, &b, &seq) == PROT_STORE_OK);
    CHECK(seq == 7U);
    CHECK(prot_block_equal(&a, &b));
    CHECK(prot_store_decode(buf, len, NULL, NULL) == PROT_STORE_OK);

    /* Largest block fits PROT_STORE_RECORD_MAX exactly. */
    full_block(&a);
    const size_t full = prot_store_encode(&a, 1U, buf, sizeof(buf));
    CHECK(full == PROT_STORE_RECORD_MAX);
    CHECK(prot_store_decode(buf, full, &b, NULL) == PROT_STORE_OK);
    CHECK(prot_block_equal(&a, &b));
    CHECK(prot_store_encode(&a, 1U, buf, sizeof(buf) - 1U) == 0U);

    /* Every single-bit flip anywhere in the record is rejected. */
    sample_block(&a, -1.0);
    const size_t n = prot_store_encode(&a, 3U, buf, sizeof(buf));
    unsigned accepted = 0U;
    for (size_t i = 0U; i < n; i++) {
        for (uint32_t bit = 0U; bit < 8U; bit++) {
            buf[i] ^= (uint8_t)(1U << bit);
            if (prot_store_decode(buf, n, &b, NULL) == PROT_STORE_OK) {
                accepted++;
            }
            buf[i] ^= (uint8_t)(1U << bit);
        }
    }
    CHECK(accepted == 0U);
    /* Truncated or extended length. */
    CHECK(prot_store_decode(buf, n - 1U, &b, NULL) == PROT_STORE_E_NONE);
    CHECK(prot_store_decode(buf, n + 1U, &b, NULL) == PROT_STORE_E_NONE);
    CHECK(prot_store_decode(buf, 0U, &b, NULL) == PROT_STORE_E_NONE);
    CHECK(b.n_outputs == 0U); /* zeroed on failure */
    CHECK(prot_store_decode(NULL, n, &b, NULL) == PROT_STORE_E_PARAM);

    /* Schema version is checked (CRC recomputed so only the version differs). */
    {
        uint8_t v2[PROT_STORE_RECORD_MAX];
        memcpy(v2, buf, n);
        v2[4] = 2U;
        uint8_t tmp[PROT_STORE_RECORD_MAX];
        memcpy(tmp, v2, 16U);
        memcpy(tmp + 16U, v2 + PROT_STORE_HDR_BYTES, n - PROT_STORE_HDR_BYTES);
        const uint32_t crc = prot_store_crc32(tmp, n - 4U);
        v2[16] = (uint8_t)crc; v2[17] = (uint8_t)(crc >> 8);
        v2[18] = (uint8_t)(crc >> 16); v2[19] = (uint8_t)(crc >> 24);
        CHECK(prot_store_decode(v2, n, &b, NULL) == PROT_STORE_E_NONE);
        v2[4] = 1U;
        CHECK(prot_store_decode(v2, n, &b, NULL) == PROT_STORE_E_NONE); /* CRC now stale */
    }

    /* Invalid blocks are not encoded. */
    sample_block(&a, -1.0);
    a.out[1].ceiling_dbfs = NAN;
    CHECK(prot_store_encode(&a, 1U, buf, sizeof(buf)) == 0U);
    sample_block(&a, -1.0);
    a.out[2].weighting[0].f_hz = INFINITY;
    CHECK(prot_store_encode(&a, 1U, buf, sizeof(buf)) == 0U);
    sample_block(&a, -1.0);
    memcpy(a.out[1].id, "left_woofer", 12U); /* duplicate id */
    CHECK(prot_store_encode(&a, 1U, buf, sizeof(buf)) == 0U);
    sample_block(&a, -1.0);
    a.out[0].id[0] = ' ';
    CHECK(prot_store_encode(&a, 1U, buf, sizeof(buf)) == 0U);
    sample_block(&a, -1.0);
    a.out[0].id[0] = '\0';
    CHECK(prot_store_encode(&a, 1U, buf, sizeof(buf)) == 0U);
    sample_block(&a, -1.0);
    a.out[0].n_thermal = 0U;
    CHECK(prot_store_encode(&a, 1U, buf, sizeof(buf)) == 0U);
    sample_block(&a, -1.0);
    a.out[0].n_weighting = PROT_MAX_WEIGHTING + 1U;
    CHECK(prot_store_encode(&a, 1U, buf, sizeof(buf)) == 0U);
    sample_block(&a, -1.0);
    a.out[2].weighting[1].type = (dspchain_ftype_t)10;
    CHECK(prot_store_encode(&a, 1U, buf, sizeof(buf)) == 0U);
    sample_block(&a, -1.0);
    a.n_outputs = 0U;
    CHECK(prot_store_encode(&a, 1U, buf, sizeof(buf)) == 0U);
    a.n_outputs = PROT_MAX_OUTPUTS + 1U;
    CHECK(prot_store_encode(&a, 1U, buf, sizeof(buf)) == 0U);
    CHECK(prot_store_encode(NULL, 1U, buf, sizeof(buf)) == 0U);
}

static void test_empty_and_params(void)
{
    shim_t sh;
    prot_store_io_t io;
    prot_store_scratch_t s;
    prot_block_t b;
    shim_init(&sh, &io);
    memset(&b, 0x5A, sizeof(b));
    CHECK(prot_store_load(&io, &s, &b, NULL) == PROT_STORE_E_NONE); /* unprovisioned: muted */
    CHECK(b.n_outputs == 0U);
    CHECK(prot_store_load(NULL, &s, &b, NULL) == PROT_STORE_E_PARAM);
    CHECK(prot_store_load(&io, NULL, &b, NULL) == PROT_STORE_E_PARAM);
    CHECK(prot_store_load(&io, &s, NULL, NULL) == PROT_STORE_E_PARAM);
    prot_store_io_t bad = io;
    bad.write = NULL;
    CHECK(prot_store_save(&bad, &s, &b, NULL) == PROT_STORE_E_PARAM);
    CHECK(prot_store_save(&io, &s, NULL, NULL) == PROT_STORE_E_PARAM);
    b.n_outputs = 0U;
    CHECK(prot_store_save(&io, &s, &b, NULL) == PROT_STORE_E_INVALID);
    CHECK(sh.writes == 0U);
    CHECK(strcmp(prot_store_err_str(PROT_STORE_E_NONE), "E_NONE") == 0);
    CHECK(strcmp(prot_store_err_str(PROT_STORE_E_VERIFY), "E_VERIFY") == 0);
}

static void test_save_load_alternates(void)
{
    shim_t sh;
    prot_store_io_t io;
    prot_store_scratch_t s;
    prot_block_t a, out;
    prot_store_info_t info;
    shim_init(&sh, &io);
    for (uint32_t i = 0U; i < 6U; i++) {
        sample_block(&a, -1.0 - (double)i);
        CHECK(prot_store_save(&io, &s, &a, &info) == PROT_STORE_OK);
        CHECK(info.seq == i + 1U);
        CHECK(info.slot == (uint8_t)(i % 2U)); /* first write slot 0, then alternate */
        prot_store_info_t li;
        CHECK(prot_store_load(&io, &s, &out, &li) == PROT_STORE_OK);
        CHECK(prot_block_equal(&a, &out));
        CHECK(li.slot == info.slot && li.seq == info.seq && li.crc32 == info.crc32);
    }
    /* The other slot still holds the previous record (kept for fallback). */
    CHECK(sh.present[0] && sh.present[1]);
}

static void test_corrupt_slot_falls_back(void)
{
    shim_t sh;
    prot_store_io_t io;
    prot_store_scratch_t s;
    prot_block_t a, b, out;
    shim_init(&sh, &io);
    sample_block(&a, -1.0);
    sample_block(&b, -2.0);
    CHECK(prot_store_save(&io, &s, &a, NULL) == PROT_STORE_OK); /* slot 0 seq 1 */
    CHECK(prot_store_save(&io, &s, &b, NULL) == PROT_STORE_OK); /* slot 1 seq 2 */
    sh.data[1][40] ^= 0x10U;                                    /* corrupt newest */
    CHECK(prot_store_load(&io, &s, &out, NULL) == PROT_STORE_OK);
    CHECK(prot_block_equal(&a, &out));
    sh.data[0][25] ^= 0x01U;                                    /* corrupt both */
    CHECK(prot_store_load(&io, &s, &out, NULL) == PROT_STORE_E_NONE);
    CHECK(out.n_outputs == 0U);
    /* A read error on one slot behaves like a corrupt slot. */
    sh.data[0][25] ^= 0x01U;
    sh.data[1][40] ^= 0x10U;
    sh.fail_read_slot = 1;
    CHECK(prot_store_load(&io, &s, &out, NULL) == PROT_STORE_OK);
    CHECK(prot_block_equal(&a, &out));
    sh.fail_read_slot = 0;
    CHECK(prot_store_load(&io, &s, &out, NULL) == PROT_STORE_OK);
    CHECK(prot_block_equal(&b, &out));
    sh.fail_read_slot = -1;
    /* Saving after a corrupt newest slot replaces the corrupt one, not the good one. */
    sh.data[1][40] ^= 0x10U;
    prot_store_info_t info;
    sample_block(&b, -3.0);
    CHECK(prot_store_save(&io, &s, &b, &info) == PROT_STORE_OK);
    CHECK(info.slot == 1U && info.seq == 2U);
    CHECK(prot_store_load(&io, &s, &out, NULL) == PROT_STORE_OK);
    CHECK(prot_block_equal(&b, &out));
}

static void test_ambiguous_pair_fails_closed(void)
{
    shim_t sh;
    prot_store_io_t io;
    prot_store_scratch_t s;
    prot_block_t a, b, out;
    shim_init(&sh, &io);
    sample_block(&a, -1.0);
    sample_block(&b, -2.0);
    sh.len[0] = prot_store_encode(&a, 5U, sh.data[0], PROT_STORE_RECORD_MAX);
    sh.len[1] = prot_store_encode(&b, 5U, sh.data[1], PROT_STORE_RECORD_MAX);
    sh.present[0] = sh.present[1] = true;
    CHECK(prot_store_load(&io, &s, &out, NULL) == PROT_STORE_E_NONE);
    /* Same seq and same bytes is not ambiguous. */
    sh.len[1] = prot_store_encode(&a, 5U, sh.data[1], PROT_STORE_RECORD_MAX);
    CHECK(prot_store_load(&io, &s, &out, NULL) == PROT_STORE_OK);
    CHECK(prot_block_equal(&a, &out));
    /* A save resolves an ambiguous pair with a higher seq. */
    sh.len[1] = prot_store_encode(&b, 5U, sh.data[1], PROT_STORE_RECORD_MAX);
    prot_store_info_t info;
    CHECK(prot_store_save(&io, &s, &b, &info) == PROT_STORE_OK);
    CHECK(info.seq == 6U);
    CHECK(prot_store_load(&io, &s, &out, NULL) == PROT_STORE_OK);
    CHECK(prot_block_equal(&b, &out));
}

static void test_seq_wrap(void)
{
    shim_t sh;
    prot_store_io_t io;
    prot_store_scratch_t s;
    prot_block_t a, b, out;
    prot_store_info_t info;
    shim_init(&sh, &io);
    sample_block(&a, -1.0);
    sample_block(&b, -2.0);
    sh.len[0] = prot_store_encode(&a, UINT32_MAX, sh.data[0], PROT_STORE_RECORD_MAX);
    sh.present[0] = true;
    CHECK(prot_store_save(&io, &s, &b, &info) == PROT_STORE_OK);
    CHECK(info.seq == 0U && info.slot == 1U);
    CHECK(prot_store_load(&io, &s, &out, &info) == PROT_STORE_OK);
    CHECK(info.slot == 1U);
    CHECK(prot_block_equal(&b, &out));
}

static void test_write_failures_keep_old(void)
{
    shim_t sh;
    prot_store_io_t io;
    prot_store_scratch_t s;
    prot_block_t a, b, out;
    shim_init(&sh, &io);
    sample_block(&a, -1.0);
    sample_block(&b, -2.0);
    CHECK(prot_store_save(&io, &s, &a, NULL) == PROT_STORE_OK);
    sh.fail_write = 1;
    CHECK(prot_store_save(&io, &s, &b, NULL) == PROT_STORE_E_IO);
    CHECK(prot_store_load(&io, &s, &out, NULL) == PROT_STORE_OK);
    CHECK(prot_block_equal(&a, &out));
    /* Read-back mismatch: E_VERIFY, the bad slot is invalidated, old stays active. */
    sh.flip_readback = 3; /* save reads both slots, then reads back */
    CHECK(prot_store_save(&io, &s, &b, NULL) == PROT_STORE_E_VERIFY);
    CHECK(prot_store_load(&io, &s, &out, NULL) == PROT_STORE_OK);
    CHECK(prot_block_equal(&a, &out));
}

/* Power loss after every possible number of written bytes: after "reboot"
 * the store holds exactly the old record or exactly the new one. */
static void test_power_loss_every_byte(void)
{
    prot_block_t a, b, out;
    sample_block(&a, -1.0);
    sample_block(&b, -2.0);
    uint8_t rec[PROT_STORE_RECORD_MAX];
    const size_t len = prot_store_encode(&b, 3U, rec, sizeof(rec));
    unsigned old_seen = 0U, new_seen = 0U, other = 0U;
    for (size_t k = 0U; k <= len; k++) {
        shim_t sh;
        prot_store_io_t io;
        prot_store_scratch_t s;
        shim_init(&sh, &io);
        CHECK(prot_store_save(&io, &s, &a, NULL) == PROT_STORE_OK); /* slot 0, seq 1 */
        CHECK(prot_store_save(&io, &s, &a, NULL) == PROT_STORE_OK); /* slot 1, seq 2 */
        sh.tear_at = (long)k;                                        /* new goes to slot 0 */
        (void)prot_store_save(&io, &s, &b, NULL);
        const prot_store_err_t rc = prot_store_load(&io, &s, &out, NULL);
        if (rc == PROT_STORE_OK && prot_block_equal(&out, &a)) {
            old_seen++;
        } else if (rc == PROT_STORE_OK && prot_block_equal(&out, &b)) {
            new_seen++;
        } else {
            other++;
        }
    }
    CHECK(other == 0U);
    /* A short prefix keeps the old record; the complete write yields the new
     * one (a prefix that already holds every differing byte is the new record). */
    CHECK(old_seen >= 1U && new_seen >= 1U);
    printf("power-loss sweep: %zu cut points, old %u, new %u, other %u\n",
           len + 1U, old_seen, new_seen, other);
}

int main(void)
{
    test_crc32();
    test_encode_decode();
    test_empty_and_params();
    test_save_load_alternates();
    test_corrupt_slot_falls_back();
    test_ambiguous_pair_fails_closed();
    test_seq_wrap();
    test_write_failures_keep_old();
    test_power_loss_every_byte();
    if (g_fail != 0) {
        printf("test_prot_store: %d failure(s)\n", g_fail);
        return 1;
    }
    puts("PASS: protected-block record store");
    return 0;
}
