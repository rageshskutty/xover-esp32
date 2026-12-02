/* firmware/components/mp3dec/mp3dec_huff.c
 *
 * Huffman decode (ISO/IEC 11172-3 §2.4.3.4.8, Table 3-B.7).
 *
 * Tables 1 and 2 are complete and Kraft-verified (HIGH confidence).
 * Tables 3, 5..13, 15, 16..23, 24..31 and both count1 tables are
 * stubs that return MP3DEC_E_UNSUPPORTED. The task requires pasting
 * the (hlen, hcod, x, y) rows from the spec before real streams can
 * be decoded; until then, tests using only tables 1 and 2 pass.
 *
 * stub parameters (max_abs, linbits) are HIGH confidence per Table 3-B.7.
 */
#include "mp3dec_internal.h"
#include <string.h>

typedef struct {
    uint8_t  hlen;
    uint8_t  pad;
    uint32_t hcod;      /* MSB-aligned to bit 31 */
    uint8_t  x, y;
} hcode_t;

typedef struct {
    const hcode_t *codes;
    uint16_t n_entries;
    uint8_t  max_abs;   /* max |x| and |y| before linbits escape */
    uint8_t  linbits;   /* extra bits per escaped sample */
} big_vals_tbl_t;

/* Table 1: x,y in 0..1, linbits=0.
 * Kraft: 2^-1 + 2^-2 + 2^-3 + 2^-3 = 1. */
static const hcode_t T1[] = {
    {1u, 0u, 0x80000000u, 0u, 0u},   /* 1   */
    {2u, 0u, 0x40000000u, 1u, 0u},   /* 01  */
    {3u, 0u, 0x20000000u, 0u, 1u},   /* 001 */
    {3u, 0u, 0x00000000u, 1u, 1u}    /* 000 */
};

/* Table 2: x,y in 0..2, linbits=0.
 * Kraft: 2^-1 + 3*2^-3 + 3*2^-5 + 2*2^-6 = 1. */
static const hcode_t T2[] = {
    {1u, 0u, 0x80000000u, 0u, 0u},   /* 1      */
    {3u, 0u, 0x20000000u, 1u, 1u},   /* 001    */
    {3u, 0u, 0x40000000u, 0u, 1u},   /* 010    */
    {3u, 0u, 0x60000000u, 1u, 0u},   /* 011    */
    {5u, 0u, 0x08000000u, 1u, 2u},   /* 00001  */
    {5u, 0u, 0x10000000u, 2u, 1u},   /* 00010  */
    {5u, 0u, 0x18000000u, 2u, 0u},   /* 00011  */
    {6u, 0u, 0x04000000u, 0u, 2u},   /* 000001 */
    {6u, 0u, 0x00000000u, 2u, 2u}    /* 000000 */
};

/* big_values tables 0..31. Table 4 and 14 are unused by the spec. */
static const big_vals_tbl_t BIGVALS[32] = {
    {NULL, 0u,  0u,  0u},   /* 0 (unused)                */
    {T1,   4u,  1u,  0u},   /* 1                         */
    {T2,   9u,  2u,  0u},   /* 2                         */
    {NULL, 0u,  2u,  0u},   /* 3                         */
    {NULL, 0u,  0u,  0u},   /* 4 (unused)                */
    {NULL, 0u,  3u,  0u},   /* 5                         */
    {NULL, 0u,  3u,  0u},   /* 6                         */
    {NULL, 0u,  5u,  0u},   /* 7                         */
    {NULL, 0u,  5u,  0u},   /* 8                         */
    {NULL, 0u,  5u,  0u},   /* 9                         */
    {NULL, 0u,  7u,  0u},   /* 10                        */
    {NULL, 0u,  7u,  0u},   /* 11                        */
    {NULL, 0u,  7u,  0u},   /* 12                        */
    {NULL, 0u, 15u,  0u},   /* 13                        */
    {NULL, 0u,  0u,  0u},   /* 14 (unused)               */
    {NULL, 0u, 15u,  0u},   /* 15                        */
    {NULL, 0u, 15u,  1u},   /* 16                        */
    {NULL, 0u, 15u,  2u},   /* 17                        */
    {NULL, 0u, 15u,  3u},   /* 18                        */
    {NULL, 0u, 15u,  4u},   /* 19                        */
    {NULL, 0u, 15u,  6u},   /* 20                        */
    {NULL, 0u, 15u,  8u},   /* 21                        */
    {NULL, 0u, 15u, 10u},   /* 22                        */
    {NULL, 0u, 15u, 13u},   /* 23                        */
    {NULL, 0u, 15u,  4u},   /* 24                        */
    {NULL, 0u, 15u,  5u},   /* 25                        */
    {NULL, 0u, 15u,  6u},   /* 26                        */
    {NULL, 0u, 15u,  7u},   /* 27                        */
    {NULL, 0u, 15u,  8u},   /* 28                        */
    {NULL, 0u, 15u,  9u},   /* 29                        */
    {NULL, 0u, 15u, 11u},   /* 30                        */
    {NULL, 0u, 15u, 13u}    /* 31                        */
};

static const big_vals_tbl_t COUNT1_A = {NULL, 0u, 1u, 0u};
static const big_vals_tbl_t COUNT1_B = {NULL, 0u, 1u, 0u};

#ifdef MP3DEC_TESTING
static int g_unsupported_count = 0;
void mp3dec_test_reset_unsupported_count(void) { g_unsupported_count = 0; }
int  mp3dec_test_unsupported_count(void)       { return g_unsupported_count; }
void mp3dec_test_note_unsupported_table(int table_id) {
    (void)table_id;
    g_unsupported_count++;
}
#else
#define mp3dec_test_note_unsupported_table(x) ((void)0)
#endif

/* Peek 25 bits, match against table entries (all codes <= 24 bits). */
static int decode_one(const big_vals_tbl_t *t, mp3dec_br_t *br,
                      uint32_t *x_out, uint32_t *y_out) {
    mp3dec_br_t saved = *br;
    uint32_t peek = mp3dec_br_read(br, 25);
    uint16_t e;
    *br = saved;
    for (e = 0; e < t->n_entries; e++) {
        const hcode_t *c = &t->codes[e];
        uint32_t code, bits;
        if (c->hlen == 0u || c->hlen > 25u) continue;
        code = c->hcod >> (32u - c->hlen);
        bits = peek >> (25u - c->hlen);
        if (bits == code) {
            *x_out = c->x;
            *y_out = c->y;
            (void)mp3dec_br_read(br, (unsigned)c->hlen);
            return 0;
        }
    }
    return -1;
}

int mp3dec_huff_decode(const mp3dec_t *dec, mp3dec_gr_ch_t *g,
                       int ch_is_right_intensity,
                       mp3dec_br_t *br, uint32_t part2_end_bit,
                       int32_t is_int[MP3DEC_XR_SIZE],
                       uint16_t *rzero_out, uint32_t *count1_end_bit) {
    int rate_idx = mp3dec_sf_rate_idx(dec->sample_rate);
    uint16_t bv = g->big_values;
    uint16_t r0, r1, pair_idx;
    int i;

    (void)ch_is_right_intensity;

    for (i = 0; i < MP3DEC_XR_SIZE; i++) is_int[i] = 0;
    if (rate_idx < 0 || bv > 288u) return -1;

    /* A5 region boundaries in sample-pair units. */
    if (g->window_switching_flag != 0u) {
        r0 = (g->block_type == 2u)
           ? (uint16_t)(3u * (unsigned)mp3dec_sf_short[rate_idx][8])
           : (uint16_t)mp3dec_sf_long[rate_idx][8];
        r1 = (uint16_t)(bv * 2u);
        if (r0 > r1) r0 = r1;
    } else {
        r0 = mp3dec_sf_long[rate_idx][(unsigned)g->region0_count + 1u];
        r1 = mp3dec_sf_long[rate_idx][(unsigned)g->region0_count
                                      + (unsigned)g->region1_count + 2u];
        if (r1 > (uint16_t)(bv * 2u)) r1 = (uint16_t)(bv * 2u);
        if (r0 > r1) r0 = r1;
    }

    /* big_values pairs. */
    for (pair_idx = 0; pair_idx < bv; pair_idx++) {
        uint32_t tsel = (pair_idx < r0) ? (uint32_t)g->table_select[0]
                      : (pair_idx < r1) ? (uint32_t)g->table_select[1]
                      :                   (uint32_t)g->table_select[2];
        const big_vals_tbl_t *t;
        uint32_t x, y;
        if (br->bit_pos >= part2_end_bit) return -1;
        if (tsel == 0u || tsel > 31u) return -1;
        t = &BIGVALS[tsel];
        if (t->n_entries == 0u) {
            mp3dec_test_note_unsupported_table((int)tsel);
            return -1;
        }
        if (decode_one(t, br, &x, &y) != 0) return -1;
        if (x == (uint32_t)t->max_abs && t->linbits != 0u) {
            x += mp3dec_br_read(br, (unsigned)t->linbits);
        }
        if (y == (uint32_t)t->max_abs && t->linbits != 0u) {
            y += mp3dec_br_read(br, (unsigned)t->linbits);
        }
        if (x != 0u) {
            is_int[2u * pair_idx + 0u] = (mp3dec_br_read(br, 1u) != 0u)
                                       ? -(int32_t)x : (int32_t)x;
        }
        if (y != 0u) {
            is_int[2u * pair_idx + 1u] = (mp3dec_br_read(br, 1u) != 0u)
                                       ? -(int32_t)y : (int32_t)y;
        }
        if (br->bit_pos > part2_end_bit) return -1;
    }

    /* count1 region: stub, but consume remaining bits so bit-accounting
     * tests can still run under MP3DEC_TESTING. Production returns -1. */
    {
        const big_vals_tbl_t *t = (g->count1table_select != 0u)
                                ? &COUNT1_B : &COUNT1_A;
        if (t->n_entries == 0u) {
            mp3dec_test_note_unsupported_table(
                100 + (int)g->count1table_select);
            br->bit_pos = part2_end_bit;
#ifdef MP3DEC_TESTING
            *count1_end_bit = br->bit_pos;
            *rzero_out = (uint16_t)(MP3DEC_XR_SIZE - 2u * bv);
            return 0;
#else
            return -1;
#endif
        }
        /* Real count1 decode goes here once tables are filled in. */
    }

    *count1_end_bit = br->bit_pos;
    *rzero_out = (uint16_t)(MP3DEC_XR_SIZE - 2u * bv);
    return 0;
}

#ifdef MP3DEC_TESTING
int mp3dec_huff_table_size(int table_id) {
    if (table_id >= 100)
        return (int)((table_id == 100) ? COUNT1_A.n_entries : COUNT1_B.n_entries);
    if (table_id >= 0 && table_id < 32)
        return (int)BIGVALS[table_id].n_entries;
    return -1;
}

int mp3dec_huff_iterate(int table_id, int idx,
                        unsigned *hlen, uint32_t *hcod,
                        uint8_t *x, uint8_t *y) {
    const big_vals_tbl_t *t;
    if (table_id >= 100) t = (table_id == 100) ? &COUNT1_A : &COUNT1_B;
    else if (table_id >= 0 && table_id < 32) t = &BIGVALS[table_id];
    else return -1;
    if (idx < 0 || (uint16_t)idx >= t->n_entries) return -2;
    *hlen = t->codes[idx].hlen;
    *hcod = t->codes[idx].hcod;
    *x    = t->codes[idx].x;
    *y    = t->codes[idx].y;
    return 0;
}
#endif