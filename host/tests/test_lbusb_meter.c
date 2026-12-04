/* V2-10c LOOPBACK-USB meter: CRC-32 equals zlib over 3-byte LE stereo frames, trimmed to the
 * first..last non-zero frame; done after a silence run; max difference of aligned heads. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "lbusb_meter.h"

#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); return 1; } } while (0)

/* Reference: plain bitwise CRC-32 (zlib) over a byte buffer. */
static uint32_t ref_crc(const uint8_t *p, size_t n)
{
    uint32_t c = 0xFFFFFFFFU;
    for (size_t i = 0U; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++) {
            c = (c & 1U) ? ((c >> 1) ^ 0xEDB88320U) : (c >> 1);
        }
    }
    return c ^ 0xFFFFFFFFU;
}

static size_t pack(const int32_t *lr, size_t frames, uint8_t *out)
{
    for (size_t i = 0U; i < frames * 2U; i++) {
        const uint32_t u = (uint32_t)lr[i];
        out[(i * 3U)] = (uint8_t)(u & 0xFFU);
        out[(i * 3U) + 1U] = (uint8_t)((u >> 8) & 0xFFU);
        out[(i * 3U) + 2U] = (uint8_t)((u >> 16) & 0xFFU);
    }
    return frames * 6U;
}

static lbusb_meter_t s_a;
static lbusb_meter_t s_b;

static int test_crc_known(void)
{
    /* "123456789" is not a whole frame count, so check the reference itself first. */
    CHECK(ref_crc((const uint8_t *)"123456789", 9U) == 0xCBF43926U);
    const int32_t lr[] = {0, 0, 1, -1, LBUSB_S24_MAX, LBUSB_S24_MIN, 0, 0, 0x123456, -0x123456, 0, 0, 0, 0};
    lbusb_meter_reset(&s_a);
    lbusb_meter_add(&s_a, lr, 7U);
    uint8_t bytes[64];
    const size_t n = pack(&lr[2], 4U, bytes);   /* frames 1..4: first to last non-zero */
    CHECK(lbusb_meter_crc(&s_a) == ref_crc(bytes, n));
    CHECK(s_a.frames_last == 4U);
    CHECK(s_a.zero_run == 2U);
    CHECK(s_a.peak == 8388608);
    CHECK(s_a.clipped == 0U);
    CHECK(lbusb_meter_done(&s_a, 2U));
    CHECK(!lbusb_meter_done(&s_a, 3U));
    return 0;
}

static int test_split_and_latency(void)
{
    /* Same signal fed in odd chunks with extra leading and trailing silence gives the same CRC. */
    int32_t sig[200 * 2];
    for (int i = 0; i < 200; i++) {
        sig[2 * i] = (i * 7919) % 100000 - 50000;
        sig[(2 * i) + 1] = (i % 3 == 0) ? 0 : -(i * 31);
    }
    sig[0] = 5;   /* first frame non-zero */
    sig[2 * 199] = 3;
    lbusb_meter_reset(&s_a);
    lbusb_meter_add(&s_a, sig, 200U);
    int32_t pad[2 * 300];
    memset(pad, 0, sizeof(pad));
    memcpy(&pad[2 * 37], sig, sizeof(sig));
    lbusb_meter_reset(&s_b);
    lbusb_meter_add(&s_b, pad, 13U);
    lbusb_meter_add(&s_b, &pad[2 * 13], 100U);
    lbusb_meter_add(&s_b, &pad[2 * 113], 187U);
    CHECK(lbusb_meter_crc(&s_a) == lbusb_meter_crc(&s_b));
    CHECK(s_a.frames_last == 200U && s_b.frames_last == 200U);
    uint32_t n = 0U;
    CHECK(lbusb_meter_maxdiff(&s_a, &s_b, &n) == 0 && n == 200U);
    /* One changed sample changes the CRC and shows in maxdiff. */
    pad[2 * 37 + 51] += 4;
    lbusb_meter_reset(&s_b);
    lbusb_meter_add(&s_b, pad, 300U);
    CHECK(lbusb_meter_crc(&s_a) != lbusb_meter_crc(&s_b));
    CHECK(lbusb_meter_maxdiff(&s_a, &s_b, &n) == 4);
    return 0;
}

static int test_edges(void)
{
    const int32_t z[4] = {0, 0, 0, 0};
    lbusb_meter_reset(&s_a);
    lbusb_meter_add(&s_a, z, 2U);
    CHECK(!s_a.started && lbusb_meter_crc(&s_a) == 0U && !lbusb_meter_done(&s_a, 0U));
    const int32_t big[2] = {LBUSB_S24_MAX + 10, LBUSB_S24_MIN - 10};
    lbusb_meter_add(&s_a, big, 1U);
    CHECK(s_a.clipped == 2U && s_a.peak == 8388608);
    lbusb_meter_add(NULL, big, 1U);
    lbusb_meter_add(&s_a, NULL, 1U);
    CHECK(lbusb_meter_maxdiff(NULL, &s_a, NULL) == 0);
    return 0;
}

int main(void)
{
    if (test_crc_known() || test_split_and_latency() || test_edges()) {
        return 1;
    }
    printf("PASS test_lbusb_meter\n");
    return 0;
}
