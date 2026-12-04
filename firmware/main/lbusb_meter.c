/* LOOPBACK-USB stream meter (V2-10c). See lbusb_meter.h. */
#include "lbusb_meter.h"

#include <string.h>

#define CRC_INIT       0xFFFFFFFFU
#define CRC_POLY_REFL  0xEDB88320U   /* IEEE 802.3, reflected (zlib) */
#define BITS_PER_BYTE  8U
#define BYTE_MASK      0xFFU
#define S24_BYTES      3U
#define CHANNELS       2U

#define CRC_TABLE_SIZE 256U

/* Byte-wise table, built once by the first lbusb_meter_reset (callers reset every meter before
 * any task feeds one, so the build never races a reader). */
static uint32_t s_crc_table[CRC_TABLE_SIZE];
static bool s_crc_table_ready;

static void crc_table_build(void)
{
    for (uint32_t i = 0U; i < CRC_TABLE_SIZE; i++) {
        uint32_t c = i;
        for (uint32_t k = 0U; k < BITS_PER_BYTE; k++) {
            const uint32_t mask = (uint32_t)0U - (c & 1U);
            c = (c >> 1) ^ (CRC_POLY_REFL & mask);
        }
        s_crc_table[i] = c;
    }
    s_crc_table_ready = true;
}

static uint32_t crc_byte(uint32_t crc, uint8_t b)
{
    return (crc >> BITS_PER_BYTE) ^ s_crc_table[(crc ^ (uint32_t)b) & BYTE_MASK];
}

static int32_t sat24(int32_t v, uint32_t *clipped)
{
    if (v > LBUSB_S24_MAX) {
        (*clipped)++;
        return LBUSB_S24_MAX;
    }
    if (v < LBUSB_S24_MIN) {
        (*clipped)++;
        return LBUSB_S24_MIN;
    }
    return v;
}

static uint32_t crc_s24(uint32_t crc, int32_t v)
{
    const uint32_t u = (uint32_t)v;
    for (uint32_t i = 0U; i < S24_BYTES; i++) {
        crc = crc_byte(crc, (uint8_t)((u >> (i * BITS_PER_BYTE)) & BYTE_MASK));
    }
    return crc;
}

static int32_t abs32(int32_t v)
{
    return (v < 0) ? -v : v;   /* |v| <= 2^23 here, no overflow */
}

void lbusb_meter_reset(lbusb_meter_t *m)
{
    if (!s_crc_table_ready) {
        crc_table_build();
    }
    if (m != NULL) {
        (void)memset(m, 0, sizeof(*m));
        m->crc = CRC_INIT;
        m->crc_last = CRC_INIT;
    }
}

void lbusb_meter_add(lbusb_meter_t *m, const int32_t *lr, size_t n_frames)
{
    if (m == NULL || lr == NULL) {
        return;
    }
    for (size_t f = 0U; f < n_frames; f++) {
        const int32_t l = sat24(lr[f * CHANNELS], &m->clipped);
        const int32_t r = sat24(lr[(f * CHANNELS) + 1U], &m->clipped);
        const bool nonzero = (l != 0) || (r != 0);
        if (!m->started) {
            if (!nonzero) {
                continue;
            }
            m->started = true;
        }
        m->crc = crc_s24(crc_s24(m->crc, l), r);
        m->frames++;
        if (m->kept < LBUSB_DIFF_FRAMES) {
            m->head[m->kept * CHANNELS] = l;
            m->head[(m->kept * CHANNELS) + 1U] = r;
            m->kept++;
        }
        if (nonzero) {
            m->crc_last = m->crc;
            m->frames_last = m->frames;
            m->zero_run = 0U;
            const int32_t a = (abs32(l) > abs32(r)) ? abs32(l) : abs32(r);
            if (a > m->peak) {
                m->peak = a;
            }
        } else {
            m->zero_run++;
        }
    }
}

uint32_t lbusb_meter_crc(const lbusb_meter_t *m)
{
    if (m == NULL || !m->started) {
        return 0U;
    }
    return m->crc_last ^ CRC_INIT;
}

bool lbusb_meter_done(const lbusb_meter_t *m, uint32_t silence_frames)
{
    return (m != NULL) && m->started && (m->zero_run >= silence_frames);
}

int32_t lbusb_meter_maxdiff(const lbusb_meter_t *a, const lbusb_meter_t *b, uint32_t *n)
{
    uint32_t k = 0U;
    int32_t worst = 0;
    if (a != NULL && b != NULL) {
        k = (a->kept < b->kept) ? a->kept : b->kept;
        for (uint32_t i = 0U; i < k * CHANNELS; i++) {
            const int32_t d = abs32(a->head[i] - b->head[i]);
            if (d > worst) {
                worst = d;
            }
        }
    }
    if (n != NULL) {
        *n = k;
    }
    return worst;
}
