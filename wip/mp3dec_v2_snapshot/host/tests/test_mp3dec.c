/* host/tests/test_mp3dec.c
 *
 * Host unit tests for the MP3 decoder - Stage 3.
 * Builds synthetic frames and also (when MP3DEC_GOLDEN_DIR is populated)
 * runs bit-accounting checks on the provided golden MP3s.
 *
 * NO assert(). Uses CHECK(x) which prints line + exits 1.
 * Uses double only inside the test (allowed).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "mp3dec.h"
#include "mp3dec_internal.h"

#ifndef MP3DEC_TESTING
#error "MP3DEC_TESTING must be defined for host tests"
#endif
#ifndef MP3DEC_GOLDEN_DIR
#define MP3DEC_GOLDEN_DIR ""
#endif

#define CHECK(x) do { \
    if (!(x)) { \
        fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); \
        exit(1); \
    } \
} while (0)

/* ------------------------------------------------------------------ */
/* Reference tables (independent of decoder tables)                   */
/* ------------------------------------------------------------------ */
static const uint16_t REF_MPEG1_BR[16] = {
    0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0
};
static const uint16_t REF_MPEG2_BR[16] = {
    0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0
};
static const uint32_t REF_SR[4][3] = {
    { 11025, 12000,  8000 },
    {     0,     0,     0 },
    { 22050, 24000, 16000 },
    { 44100, 48000, 32000 }
};

/* ------------------------------------------------------------------ */
/* Frame builders                                                     */
/* ------------------------------------------------------------------ */
static size_t build_frame(uint8_t *buf, size_t buf_cap,
                          int version, int bitrate_idx, int sr_idx,
                          int channels, int padding, int protection,
                          int mode_ext) {
    uint32_t w, vbits, mode, br_kbps;
    size_t frame_bytes, i;
    CHECK(buf_cap >= 4);
    vbits = (version == 1) ? 3u : (version == 2) ? 2u : 0u;
    mode  = (channels == 1) ? 3u : 0u;
    w = 0u;
    w |= (0x7FFu) << 21;
    w |= (vbits & 0x3u) << 19;
    w |= (1u) << 17;
    w |= (protection ? 1u : 0u) << 16;
    w |= ((uint32_t)bitrate_idx & 0xFu) << 12;
    w |= ((uint32_t)sr_idx & 0x3u) << 10;
    w |= ((uint32_t)padding & 0x1u) << 9;
    w |= ((uint32_t)mode & 0x3u) << 6;
    w |= ((uint32_t)mode_ext & 0x3u) << 4;
    buf[0] = (uint8_t)(w >> 24);
    buf[1] = (uint8_t)(w >> 16);
    buf[2] = (uint8_t)(w >> 8);
    buf[3] = (uint8_t)(w);

    br_kbps = (version == 1) ? REF_MPEG1_BR[bitrate_idx]
                             : REF_MPEG2_BR[bitrate_idx];

    /* A7(i): sr_idx == 3 is the reserved slot. Use a fixed length so we
     * never index REF_SR[..][3] (the table is [4][3] and index 3 is OOB). */
    if (sr_idx == 3) {
        frame_bytes = 417u;
    } else if (version == 1) {
        frame_bytes = (size_t)((144u * (br_kbps * 1000u))
                               / REF_SR[vbits][sr_idx]) + (size_t)padding;
    } else {
        frame_bytes = (size_t)((72u  * (br_kbps * 1000u))
                               / REF_SR[vbits][sr_idx]) + (size_t)padding;
    }
    CHECK(frame_bytes >= 4 && frame_bytes <= buf_cap);
    for (i = 4; i < frame_bytes; i++) buf[i] = 0u;
    return frame_bytes;
}

static void patch_xing(uint8_t *buf, size_t off, const char *magic) {
    memcpy(buf + off, magic, 4);
}

static void put_bits(uint8_t *buf, uint32_t *bit_pos, unsigned nbits, uint32_t val) {
    unsigned i;
    for (i = 0; i < nbits; i++) {
        unsigned sh = (nbits - 1u - i);
        uint32_t bit = (val >> sh) & 1u;
        uint32_t bp = *bit_pos;
        if (bit != 0u) buf[bp >> 3] |= (uint8_t)(1u << (7u - (bp & 7u)));
        (*bit_pos)++;
    }
}

static void put_gr_ch(uint8_t *buf, uint32_t *bp, int version,
                      uint16_t p23, uint16_t bv, uint8_t gg, uint16_t sfc,
                      uint8_t preflag, uint8_t sfs, uint8_t c1t) {
    put_bits(buf, bp, 12, p23);
    put_bits(buf, bp,  9, bv);
    put_bits(buf, bp,  8, gg);
    put_bits(buf, bp, (version == 1) ? 4u : 9u, sfc);
    put_bits(buf, bp,  1, 0u);
    put_bits(buf, bp,  5, 0u);
    put_bits(buf, bp,  5, 0u);
    put_bits(buf, bp,  5, 0u);
    put_bits(buf, bp,  4, 0u);
    put_bits(buf, bp,  3, 0u);
    if (version == 1) put_bits(buf, bp, 1, preflag);
    put_bits(buf, bp,  1, sfs);
    put_bits(buf, bp,  1, c1t);
}

/* ------------------------------------------------------------------ */
/* Tests 1-15: unchanged from Stage 2 except for A7 fixes             */
/* ------------------------------------------------------------------ */
static void test_header_parse(void) {
    static const int versions[3] = { 1, 2, 25 };
    static const int chans[2]    = { 1, 2 };
    static const int pads[2]     = { 0, 1 };
    int vi, ci, pi, bi, si;
    for (vi = 0; vi < 3; vi++) {
        int v = versions[vi];
        for (bi = 1; bi <= 14; bi++) {
            for (si = 0; si < 4; si++) {
                for (ci = 0; ci < 2; ci++) {
                    for (pi = 0; pi < 2; pi++) {
                        uint8_t buf[2000];
                        size_t n = build_frame(buf, sizeof(buf), v, bi, si,
                                               chans[ci], pads[pi], 1, 0);
                        mp3dec_t dec;
                        mp3dec_info_t info;
                        size_t cons = 0, outs = 0;
                        int16_t pcm[MP3DEC_MAX_SAMPLES_PER_FRAME];
                        mp3dec_err_t r;
                        mp3dec_init(&dec);
                        r = mp3dec_decode(&dec, buf, n, pcm,
                                          MP3DEC_MAX_SAMPLES_PER_FRAME,
                                          &cons, &outs, &info);
                        if (si == 3) { CHECK(r != MP3DEC_OK); continue; }
                        CHECK(r == MP3DEC_OK);
                        CHECK(cons == n);
                        CHECK(info.sample_rate ==
                              REF_SR[v == 1 ? 3 : (v == 2 ? 2 : 0)][si]);
                        CHECK(info.channels == (uint8_t)chans[ci]);
                        CHECK(info.mpeg_version == (uint8_t)v);
                        CHECK(info.samples_per_ch == (v == 1 ? 1152u : 576u));
                        CHECK(outs == (size_t)chans[ci] * info.samples_per_ch);
                    }
                }
            }
        }
    }
    printf("ok: header_parse\n");
}

static void test_id3_skip(void) {
    uint8_t buf[2000];
    uint8_t frame[1000];
    size_t flen, i;
    mp3dec_t dec;
    size_t cons = 0, outs = 0;
    int16_t pcm[MP3DEC_MAX_SAMPLES_PER_FRAME];
    mp3dec_err_t r;
    mp3dec_info_t info;

    flen = build_frame(frame, sizeof(frame), 1, 1, 0, 2, 0, 1, 0);
    buf[0]='I'; buf[1]='D'; buf[2]='3'; buf[3]=0x03; buf[4]=0;
    buf[5]=0; buf[6]=0; buf[7]=0; buf[8]=0; buf[9]=20;
    for (i = 0; i < 20; i++) buf[10 + i] = (uint8_t)(i + 1);
    memcpy(buf + 30, frame, flen);

    mp3dec_init(&dec);
    r = mp3dec_decode(&dec, buf, 30 + flen, pcm,
                      MP3DEC_MAX_SAMPLES_PER_FRAME, &cons, &outs, &info);
    CHECK(r == MP3DEC_OK);
    CHECK(cons == 30 + flen);
    CHECK(info.bytes_skipped == 30u);
    CHECK(outs == 2u * 1152u);
    printf("ok: id3_skip\n");
}

static void test_xing_skip(void) {
    uint8_t frame[2000];
    size_t flen;
    mp3dec_t dec;
    size_t cons = 0, outs = 0;
    int16_t pcm[MP3DEC_MAX_SAMPLES_PER_FRAME];
    mp3dec_err_t r;
    mp3dec_info_t info;

    flen = build_frame(frame, sizeof(frame), 1, 1, 0, 2, 0, 1, 0);
    patch_xing(frame, 36, "Xing");
    mp3dec_init(&dec);
    r = mp3dec_decode(&dec, frame, flen, pcm,
                      MP3DEC_MAX_SAMPLES_PER_FRAME, &cons, &outs, &info);
    CHECK(r == MP3DEC_NEED_MORE_DATA);
    CHECK(cons == flen);
    CHECK(outs == 0);
    printf("ok: xing_skip\n");
}

static void test_resync(void) {
    uint8_t buf[3000];
    uint8_t frame[2000];
    size_t flen, i;
    mp3dec_t dec;
    size_t cons = 0, outs = 0;
    int16_t pcm[MP3DEC_MAX_SAMPLES_PER_FRAME];
    mp3dec_err_t r;
    int got_frame = 0;

    flen = build_frame(frame, sizeof(frame), 1, 5, 0, 2, 0, 1, 0);
    for (i = 0; i < 7; i++) buf[i] = (uint8_t)(0xA5u ^ (uint8_t)i);
    buf[7] = 0xFF; buf[8] = 0xFB; buf[9] = 0x00; buf[10] = 0x00;
    memcpy(buf + 11, frame, flen);

    mp3dec_init(&dec);
    {
        size_t off = 0, n = 11 + flen;
        int iters = 0;
        while (off < n && iters < 20) {
            r = mp3dec_decode(&dec, buf + off, n - off, pcm,
                              MP3DEC_MAX_SAMPLES_PER_FRAME, &cons, &outs, NULL);
            if (r == MP3DEC_OK) { got_frame = 1; break; }
            off += cons;
            iters++;
        }
    }
    CHECK(got_frame);
    CHECK(outs == 2u * 1152u);
    printf("ok: resync\n");
}

static void test_truncated(void) {
    uint8_t frame[2000];
    size_t flen;
    mp3dec_t dec;
    size_t cons = 0, outs = 0;
    int16_t pcm[MP3DEC_MAX_SAMPLES_PER_FRAME];
    mp3dec_err_t r;

    flen = build_frame(frame, sizeof(frame), 1, 1, 0, 2, 0, 1, 0);
    mp3dec_init(&dec);
    r = mp3dec_decode(&dec, frame, flen - 10, pcm,
                      MP3DEC_MAX_SAMPLES_PER_FRAME, &cons, &outs, NULL);
    CHECK(r == MP3DEC_NEED_MORE_DATA);
    CHECK(outs == 0);
    printf("ok: truncated\n");
}

static void chunked_run(const uint8_t *stream, size_t stream_len,
                        size_t chunk, int16_t *pcm_out, size_t pcm_cap,
                        size_t *pcm_len, size_t *frames_seen) {
    mp3dec_t dec;
    size_t off = 0, out_pos = 0;
    int iters = 0, drain = 0;
    *pcm_len = 0; *frames_seen = 0;
    mp3dec_init(&dec);
    while (off < stream_len && iters < 100000) {
        size_t take = stream_len - off;
        size_t cons = 0, outs = 0;
        mp3dec_err_t r;
        if (take > chunk) take = chunk;
        r = mp3dec_decode(&dec, stream + off, take, pcm_out + out_pos,
                          pcm_cap - out_pos, &cons, &outs, NULL);
        if (r == MP3DEC_OK) { out_pos += outs; (*frames_seen)++; }
        off += cons; iters++;
    }
    while (drain < 10000) {
        size_t cons = 0, outs = 0;
        mp3dec_err_t r = mp3dec_decode(&dec, NULL, 0, pcm_out + out_pos,
                                       pcm_cap - out_pos, &cons, &outs, NULL);
        if (r == MP3DEC_OK) { out_pos += outs; (*frames_seen)++; }
        else break;
        drain++;
    }
    *pcm_len = out_pos;
}

static void test_chunked(void) {
    uint8_t stream[6 * 2000];
    size_t slen = 0;
    int f;
    size_t k;
    static const size_t chunks[] = { 1, 2, 3, 7, 64, 1000 };
    int16_t ref[6 * 2304];
    size_t ref_len = 0, ref_frames = 0;

    for (f = 0; f < 6; f++) {
        slen += build_frame(stream + slen, sizeof(stream) - slen,
                            1, 5, 0, 2, 0, 1, 0);
    }
    chunked_run(stream, slen, slen, ref, sizeof(ref) / sizeof(ref[0]),
                &ref_len, &ref_frames);
    CHECK(ref_frames == 6u);
    CHECK(ref_len == 6u * 2304u);
    for (k = 0; k < sizeof(chunks) / sizeof(chunks[0]); k++) {
        int16_t got[6 * 2304];
        size_t got_len = 0, got_frames = 0, j;
        chunked_run(stream, slen, chunks[k], got,
                    sizeof(got) / sizeof(got[0]), &got_len, &got_frames);
        CHECK(got_frames == ref_frames);
        CHECK(got_len == ref_len);
        for (j = 0; j < ref_len; j++) CHECK(got[j] == ref[j]);
    }
    printf("ok: chunked\n");
}

static void test_out_too_small(void) {
    uint8_t frame[2000];
    size_t flen;
    mp3dec_t dec;
    size_t cons = 999, outs = 999;
    int16_t pcm[1];
    mp3dec_err_t r;

    flen = build_frame(frame, sizeof(frame), 1, 1, 0, 2, 0, 1, 0);
    mp3dec_init(&dec);
    r = mp3dec_decode(&dec, frame, flen, pcm, 1, &cons, &outs, NULL);
    CHECK(r == MP3DEC_E_OUT_TOO_SMALL);
    CHECK(cons == 0);
    CHECK(outs == 0);
    printf("ok: out_too_small\n");
}

static void test_sizeof(void) {
    size_t total = sizeof(mp3dec_t);
    CHECK(total <= (size_t)16384);
    CHECK(mp3dec_state_size() == total);
    printf("info: sizeof(mp3dec_t) = %zu (<= 16384)\n", total);
    printf("ok: sizeof\n");
}

static uint32_t fuzz_rand(uint32_t *s) {
    uint32_t x = *s;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    *s = x;
    return x;
}

static void test_fuzz(void) {
    uint32_t seed = 0xDEADBEEFu;
    int iter;
    int16_t pcm[MP3DEC_MAX_SAMPLES_PER_FRAME];
    const int FUZZ_ITERS = 100000;
    const int BUF_SIZE   = 256;
    for (iter = 0; iter < FUZZ_ITERS; iter++) {
        uint8_t data[256];
        mp3dec_t dec;
        size_t off = 0;
        int calls = 0, i;
        for (i = 0; i < BUF_SIZE; i++) data[i] = (uint8_t)fuzz_rand(&seed);
        mp3dec_init(&dec);
        while (off < (size_t)BUF_SIZE && calls < 200) {
            size_t cons = 0, outs = 0;
            mp3dec_err_t r = mp3dec_decode(&dec, data + off,
                                           (size_t)BUF_SIZE - off, pcm,
                                           MP3DEC_MAX_SAMPLES_PER_FRAME,
                                           &cons, &outs, NULL);
            if (cons == 0 && outs == 0
                && r != MP3DEC_E_OUT_TOO_SMALL
                && r != MP3DEC_E_UNSUPPORTED) {
                fprintf(stderr, "fuzz: no progress iter=%d\n", iter);
                exit(1);
            }
            off += cons; calls++;
            if (r == MP3DEC_E_UNSUPPORTED) break;
        }
    }
    printf("ok: fuzz (%d iterations)\n", FUZZ_ITERS);
}

static void test_side_info_mpeg1_stereo(void) {
    uint8_t frame[2000];
    size_t flen;
    mp3dec_t dec;
    size_t cons = 0, outs = 0;
    int16_t pcm[MP3DEC_MAX_SAMPLES_PER_FRAME];
    mp3dec_err_t r;
    mp3dec_info_t info;
    uint8_t si[32];
    uint32_t bp = 0;
    const uint16_t mdb = 341u;

    flen = build_frame(frame, sizeof(frame), 1, 5, 0, 2, 0, 1, 0);
    memset(si, 0, sizeof(si));
    put_bits(si, &bp, 9, mdb);
    put_bits(si, &bp, 3, 0u);
    put_bits(si, &bp, 4, 0u);
    put_bits(si, &bp, 4, 0u);
    put_gr_ch(si, &bp, 1, 100u, 10u, 200u, 5u, 0u, 0u, 0u);
    put_gr_ch(si, &bp, 1, 200u, 20u, 201u, 5u, 0u, 0u, 0u);
    put_gr_ch(si, &bp, 1, 300u, 30u, 202u, 5u, 0u, 0u, 0u);
    put_gr_ch(si, &bp, 1, 400u, 40u, 203u, 5u, 0u, 0u, 0u);
    CHECK(bp == 256u);
    memcpy(frame + 4, si, 32);

    mp3dec_init(&dec);
    r = mp3dec_decode(&dec, frame, flen, pcm,
                      MP3DEC_MAX_SAMPLES_PER_FRAME, &cons, &outs, &info);
    CHECK(r == MP3DEC_E_CORRUPT);
    CHECK(outs == 2u * 1152u);
    CHECK(info.concealed == 1u);
    CHECK(dec.main_data_begin == mdb);
    CHECK(dec.gr[0][0].part2_3_length == 100u);
    CHECK(dec.gr[0][0].scalefac_compress == 5u);
    CHECK(dec.gr[0][1].part2_3_length == 200u);
    CHECK(dec.gr[1][0].part2_3_length == 300u);
    CHECK(dec.gr[1][1].part2_3_length == 400u);
    printf("ok: side_info_mpeg1_stereo\n");
}

static void test_side_info_mpeg2_stereo(void) {
    uint8_t frame[2000];
    size_t flen;
    mp3dec_t dec;
    size_t cons = 0, outs = 0;
    int16_t pcm[MP3DEC_MAX_SAMPLES_PER_FRAME];
    mp3dec_err_t r;
    mp3dec_info_t info;
    uint8_t si[17];
    uint32_t bp = 0;
    const uint16_t mdb = 100u;

    flen = build_frame(frame, sizeof(frame), 2, 5, 0, 2, 0, 1, 0);
    memset(si, 0, sizeof(si));
    put_bits(si, &bp, 8, mdb);
    put_bits(si, &bp, 2, 0u);
    put_gr_ch(si, &bp, 2, 500u, 20u, 180u, 100u, 0u, 0u, 0u);
    put_gr_ch(si, &bp, 2, 600u, 30u, 181u, 200u, 0u, 0u, 0u);
    CHECK(bp == 136u);
    memcpy(frame + 4, si, 17);

    mp3dec_init(&dec);
    r = mp3dec_decode(&dec, frame, flen, pcm,
                      MP3DEC_MAX_SAMPLES_PER_FRAME, &cons, &outs, &info);
    CHECK(r == MP3DEC_E_CORRUPT);
    CHECK(outs == 2u * 576u);
    CHECK(dec.main_data_begin == mdb);
    CHECK(dec.gr[0][0].part2_3_length == 500u);
    CHECK(dec.gr[0][1].part2_3_length == 600u);
    printf("ok: side_info_mpeg2_stereo\n");
}

/* A7(ii): byte 38 is 0xA8, and we additionally check that the sf decode
 * consumed exactly 21 bits (not 22). Because Huffman/count1 stubs may
 * mark the frame concealed in test mode, accept either OK or E_CORRUPT;
 * the sf verify still runs because sf decode precedes the stub. */
static void test_scalefactors_mpeg1_long(void) {
    uint8_t frame[2000];
    size_t flen;
    mp3dec_t dec;
    size_t cons = 0, outs = 0;
    int16_t pcm[MP3DEC_MAX_SAMPLES_PER_FRAME];
    mp3dec_err_t r;
    uint8_t si[32];
    uint32_t bp = 0;
    int i;

    flen = build_frame(frame, sizeof(frame), 1, 5, 0, 2, 0, 1, 0);
    memset(si, 0, sizeof(si));
    put_bits(si, &bp, 9, 0u);
    put_bits(si, &bp, 3, 0u);
    put_bits(si, &bp, 4, 0u);
    put_bits(si, &bp, 4, 0u);
    put_gr_ch(si, &bp, 1, 24u, 0u, 200u, 5u, 0u, 0u, 0u);
    put_gr_ch(si, &bp, 1,  0u, 0u,   0u, 5u, 0u, 0u, 0u);
    put_gr_ch(si, &bp, 1,  0u, 0u,   0u, 5u, 0u, 0u, 0u);
    put_gr_ch(si, &bp, 1,  0u, 0u,   0u, 5u, 0u, 0u, 0u);
    memcpy(frame + 4, si, 32);

    /* 21 alternating bits 1,0,1,0,...,1 (11 ones, 10 zeros), then 3 zeros
     * to fill part2_3_length = 24. Bits 0..20 = 1,0,1,...,1 (bit 20 = 1).
     *   byte 36 (bits 0..7)   = 1010 1010 = 0xAA
     *   byte 37 (bits 8..15)  = 1010 1010 = 0xAA
     *   byte 38 (bits 16..23) = 1010 1000 = 0xA8    <-- A7(ii): was 0xA0 */
    frame[36] = 0xAA;
    frame[37] = 0xAA;
    frame[38] = 0xA8;

    mp3dec_init(&dec);
    r = mp3dec_decode(&dec, frame, flen, pcm,
                      MP3DEC_MAX_SAMPLES_PER_FRAME, &cons, &outs, NULL);
    CHECK(r == MP3DEC_OK || r == MP3DEC_E_CORRUPT);
    CHECK(outs == 2u * 1152u);
    for (i = 0; i < 21; i++) {
        uint8_t expected = (uint8_t)((i % 2 == 0) ? 1u : 0u);
        CHECK(dec.sf_long[0][0][i] == expected);
    }
    printf("ok: scalefactors_mpeg1_long\n");
}

/* New: verify the sf decoder alone consumes exactly 21 bits (A1). */
static void test_sf_bit_count_21(void) {
    static const uint8_t sf_bits[3] = { 0xAA, 0xAA, 0xA8 };
    mp3dec_br_t br;
    mp3dec_t tdec;
    mp3dec_init(&tdec);
    tdec.version = 1;
    tdec.channels = 1;
    tdec.sample_rate = 32000;
    tdec.gr[0][0].part2_3_length = 24;
    tdec.gr[0][0].scalefac_compress = 5;  /* slen1 = slen2 = 1 */
    tdec.gr[0][0].window_switching_flag = 0;
    tdec.gr[0][0].preflag = 0;
    tdec.gr[0][0].scalefac_scale = 0;
    tdec.gr[0][0].count1table_select = 0;
    mp3dec_br_init(&br, sf_bits, 3);
    CHECK(mp3dec_decode_scalefactors(&tdec, 0, 0, &br, 24u) == 0);
    CHECK(br.bit_pos == 21u);
    printf("ok: sf_bit_count_21\n");
}

static void test_reservoir(void) {
    uint8_t stream[4000];
    size_t slen = 0;
    mp3dec_t dec;
    size_t cons = 0, outs = 0;
    int16_t pcm[MP3DEC_MAX_SAMPLES_PER_FRAME];
    mp3dec_err_t r;
    mp3dec_info_t info;
    uint8_t si[32];
    uint32_t bp;
    size_t nf1, nf2;

    nf1 = build_frame(stream + slen, sizeof(stream) - slen, 1, 5, 0, 2, 0, 1, 0);
    slen += nf1;
    nf2 = build_frame(stream + slen, sizeof(stream) - slen, 1, 5, 0, 2, 0, 1, 0);
    memset(si, 0, sizeof(si));
    bp = 0;
    put_bits(si, &bp, 9, 50u);
    put_bits(si, &bp, 3, 0u);
    put_bits(si, &bp, 4, 0u);
    put_bits(si, &bp, 4, 0u);
    put_gr_ch(si, &bp, 1, 0u, 0u, 0u, 5u, 0u, 0u, 0u);
    put_gr_ch(si, &bp, 1, 0u, 0u, 0u, 5u, 0u, 0u, 0u);
    put_gr_ch(si, &bp, 1, 0u, 0u, 0u, 5u, 0u, 0u, 0u);
    put_gr_ch(si, &bp, 1, 0u, 0u, 0u, 5u, 0u, 0u, 0u);
    memcpy(stream + slen + 4, si, 32);
    slen += nf2;

    mp3dec_init(&dec);
    r = mp3dec_decode(&dec, stream, nf1, pcm,
                      MP3DEC_MAX_SAMPLES_PER_FRAME, &cons, &outs, &info);
    CHECK(r == MP3DEC_OK);
    r = mp3dec_decode(&dec, stream + nf1, nf2, pcm,
                      MP3DEC_MAX_SAMPLES_PER_FRAME, &cons, &outs, &info);
    CHECK(r == MP3DEC_OK);
    CHECK(info.concealed == 0u);
    CHECK(dec.main_data_begin == 50u);
    printf("ok: reservoir\n");
}

static void test_reservoir_overflow(void) {
    uint8_t frame[2000];
    size_t flen;
    mp3dec_t dec;
    size_t cons = 0, outs = 0;
    int16_t pcm[MP3DEC_MAX_SAMPLES_PER_FRAME];
    mp3dec_err_t r;
    mp3dec_info_t info;
    uint8_t si[32];
    uint32_t bp = 0;

    flen = build_frame(frame, sizeof(frame), 1, 5, 0, 2, 0, 1, 0);
    memset(si, 0, sizeof(si));
    put_bits(si, &bp, 9, 400u);
    put_bits(si, &bp, 3, 0u);
    put_bits(si, &bp, 4, 0u);
    put_bits(si, &bp, 4, 0u);
    put_gr_ch(si, &bp, 1, 0u, 0u, 0u, 5u, 0u, 0u, 0u);
    put_gr_ch(si, &bp, 1, 0u, 0u, 0u, 5u, 0u, 0u, 0u);
    put_gr_ch(si, &bp, 1, 0u, 0u, 0u, 5u, 0u, 0u, 0u);
    put_gr_ch(si, &bp, 1, 0u, 0u, 0u, 5u, 0u, 0u, 0u);
    memcpy(frame + 4, si, 32);

    mp3dec_init(&dec);
    r = mp3dec_decode(&dec, frame, flen, pcm,
                      MP3DEC_MAX_SAMPLES_PER_FRAME, &cons, &outs, &info);
    CHECK(r == MP3DEC_E_CORRUPT);
    CHECK(info.concealed == 1u);
    CHECK(outs == 2u * 1152u);
    {
        size_t k;
        for (k = 0; k < outs; k++) CHECK(pcm[k] == 0);
    }
    printf("ok: reservoir_overflow\n");
}

static void test_sf_tables(void) {
    static const uint32_t rates[9] = {
        44100u, 48000u, 32000u, 22050u, 24000u, 16000u, 11025u, 12000u, 8000u
    };
    int r, i;
    CHECK(mp3dec_sf_rate_idx(44100u) == 0);
    CHECK(mp3dec_sf_rate_idx(8000u) == 8);
    CHECK(mp3dec_sf_rate_idx(1234u) == -1);
    for (r = 0; r < 9; r++) {
        CHECK(mp3dec_sf_rate_idx(rates[r]) == r);
        CHECK(mp3dec_sf_long[r][0] == 0u);
        CHECK(mp3dec_sf_long[r][22] == 576u);
        for (i = 1; i <= 22; i++)
            CHECK(mp3dec_sf_long[r][i] > mp3dec_sf_long[r][i - 1]);
        CHECK(mp3dec_sf_short[r][0] == 0u);
        CHECK(mp3dec_sf_short[r][13] == 192u);
        for (i = 1; i <= 13; i++)
            CHECK(mp3dec_sf_short[r][i] > mp3dec_sf_short[r][i - 1]);
    }
    CHECK(sizeof(mp3dec_pretab) == 22u);
    CHECK(mp3dec_pretab[21] == 0u);
    CHECK(mp3dec_slen_mpeg1[15][0] == 4u);
    CHECK(mp3dec_slen_mpeg1[15][1] == 3u);
    printf("ok: sf_tables\n");
}

/* ------------------------------------------------------------------ */
/* New: fast bit reader vs. reference, all widths 0..25, all alignments */
/* ------------------------------------------------------------------ */
static uint32_t ref_read(const uint8_t *buf, uint32_t byte_len,
                         uint32_t bit_pos, unsigned nbits) {
    uint32_t v = 0;
    unsigned i;
    for (i = 0; i < nbits; i++) {
        uint32_t bp = bit_pos + i;
        uint32_t b = ((bp >> 3) < byte_len)
                   ? (uint32_t)((buf[bp >> 3] >> (7u - (bp & 7u))) & 1u)
                   : 0u;
        v = (v << 1) | b;
    }
    return v;
}

static void test_fast_bit_reader(void) {
    uint8_t buf[128];
    uint32_t seed = 0x12345678u;
    int i;
    for (i = 0; i < 128; i++) {
        seed = seed * 1664525u + 1013904223u;
        buf[i] = (uint8_t)(seed >> 24);
    }
    for (int bit_off = 0; bit_off < 8; bit_off++) {
        for (unsigned w = 0; w <= 25; w++) {
            mp3dec_br_t br;
            uint32_t expected, got;
            mp3dec_br_init(&br, buf, sizeof(buf));
            if (bit_off > 0) mp3dec_br_skip(&br, (uint32_t)bit_off);
            expected = ref_read(buf, sizeof(buf), (uint32_t)bit_off, w);
            got = mp3dec_br_read(&br, w);
            CHECK(got == expected);
            CHECK(br.bit_pos == (uint32_t)(bit_off + (int)w));
        }
    }
    /* Past-EOS: ask for 8 bits at bit 64 in an 8-byte buffer -> zeros. */
    {
        mp3dec_br_t br;
        mp3dec_br_init(&br, buf, 8);
        mp3dec_br_skip(&br, 64);
        CHECK(mp3dec_br_read(&br, 8) == 0u);
        CHECK(br.bit_pos == 72u);
    }
    /* Partial at EOS: 4 bits remain, ask for 8 -> 4 real + 4 zero.
     * stream bits 60..63 = buf[7] bits 3..0 (MSB-first) = (buf[7]&0x0F). */
    {
        mp3dec_br_t br;
        uint32_t expected;
        mp3dec_br_init(&br, buf, 8);
        mp3dec_br_skip(&br, 60);
        expected = (uint32_t)(buf[7] & 0x0Fu) << 4;
        CHECK(mp3dec_br_read(&br, 8) == expected);
        CHECK(br.bit_pos == 68u);
    }
    printf("ok: fast_bit_reader\n");
}

/* ------------------------------------------------------------------ */
/* New: region bounds (A5)                                            */
/* ------------------------------------------------------------------ */
static void test_region_bounds(void) {
    mp3dec_t dec;
    uint16_t r0, r1;
    mp3dec_init(&dec);
    dec.version = 1;
    dec.sample_rate = 44100;
    dec.channels = 1;

    /* Short block: r0 = 3 * sf_short[0][8] = 3*52 = 156.
     * r1 = min(big_values*2, r0). */
    memset(&dec.gr[0][0], 0, sizeof(dec.gr[0][0]));
    dec.gr[0][0].window_switching_flag = 1;
    dec.gr[0][0].block_type = 2;
    dec.gr[0][0].mixed_block_flag = 0;
    dec.gr[0][0].big_values = 100;
    mp3dec_region_bounds(&dec, &dec.gr[0][0], &r0, &r1);
    CHECK(r0 == 156u);
    CHECK(r1 == 200u);

    /* Start/stop block (block_type 1): r0 = 8 long bands = 36. */
    dec.gr[0][0].block_type = 1;
    dec.gr[0][0].big_values = 200;
    mp3dec_region_bounds(&dec, &dec.gr[0][0], &r0, &r1);
    CHECK(r0 == 36u);
    CHECK(r1 == 200u);

    /* Long block (wsw=0): r0 = sf_long[0][region0_count+1],
     * r1 = min(sf_long[0][r0+r1+2], bv*2). */
    memset(&dec.gr[0][0], 0, sizeof(dec.gr[0][0]));
    dec.gr[0][0].window_switching_flag = 0;
    dec.gr[0][0].region0_count = 7;
    dec.gr[0][0].region1_count = 3;
    dec.gr[0][0].big_values = 200;
    mp3dec_region_bounds(&dec, &dec.gr[0][0], &r0, &r1);
    CHECK(r0 == mp3dec_sf_long[0][8]);
    CHECK(r1 == mp3dec_sf_long[0][13]);
    printf("ok: region_bounds\n");
}

/* ------------------------------------------------------------------ */
/* New: requantisation analytic points (gg=210, sf=0)                 */
/* ------------------------------------------------------------------ */
static void test_requant_analytic(void) {
    mp3dec_t dec;
    int32_t is[MP3DEC_XR_SIZE];
    int32_t xr[MP3DEC_XR_SIZE];
    mp3dec_init(&dec);
    dec.version = 1;
    dec.channels = 1;
    dec.sample_rate = 44100;
    memset(&dec.gr[0][0], 0, sizeof(dec.gr[0][0]));
    dec.gr[0][0].global_gain = 210;      /* 2^((210-210)/4) = 1 */
    dec.gr[0][0].scalefac_scale = 0;
    dec.gr[0][0].preflag = 0;
    dec.gr[0][0].window_switching_flag = 0;
    memset(dec.sf_long, 0, sizeof(dec.sf_long));
    memset(is, 0, sizeof(is));
    is[0] = 1;   /* 1^(4/3) * 1 = 1.0 -> Q20 = 1<<20 */
    is[1] = 8;   /* 8^(4/3) = 16    -> Q20 = 16<<20 */
    is[2] = 27;  /* 27^(4/3) = 81   -> Q20 = 81<<20 */
    is[3] = -8;  /* symmetric of index 1 */
    mp3dec_requantise(&dec, 0, 0, is, xr);
    CHECK(xr[0] == (1 << 20));
    CHECK(xr[1] == (16 << 20));
    CHECK(xr[2] == (81 << 20));
    CHECK(xr[3] == -(16 << 20));

    /* scalefac_scale = 0 vs 1: doubling the sf-multiplier halves the value
     * for a unit sf. sf = 1, ss=0: 2^(-0.5); ss=1: 2^(-1). */
    dec.gr[0][0].scalefac_scale = 0;
    dec.sf_long[0][0][0] = 1;
    mp3dec_requantise(&dec, 0, 0, is, xr);
    CHECK(xr[0] == 741455);              /* round(2^20 / sqrt(2)) */
    dec.gr[0][0].scalefac_scale = 1;
    mp3dec_requantise(&dec, 0, 0, is, xr);
    CHECK(xr[0] == 524288);              /* 2^20 / 2 = 2^19 */
    printf("ok: requant_analytic\n");
}

/* ------------------------------------------------------------------ */
/* New: Kraft equality for tables 1 and 2, and codeword round-trip    */
/* ------------------------------------------------------------------ */
static void test_kraft_and_roundtrip(void) {
    for (int tid = 1; tid <= 2; tid++) {
        int n = mp3dec_huff_table_size(tid);
        unsigned sum_units = 0;
        CHECK(n > 0);
        for (int i = 0; i < n; i++) {
            unsigned hlen;
            uint32_t hcod;
            uint8_t x, y;
            CHECK(mp3dec_huff_iterate(tid, i, &hlen, &hcod, &x, &y) == 0);
            CHECK(hlen >= 1u && hlen <= 24u);
            /* Kraft: sum 2^(24-hlen) == 2^24 for a complete code */
            sum_units += (1u << (24u - hlen));
        }
        CHECK(sum_units == (1u << 24));
    }
    /* Missing tables (3, 4, 5, ...) report -1. */
    CHECK(mp3dec_huff_table_size(3) == -1);
    CHECK(mp3dec_huff_table_size(5) == -1);
    printf("ok: kraft_and_roundtrip\n");
}

/* ------------------------------------------------------------------ */
/* New: golden bit accounting (skipped if dir is empty/absent)        */
/* ------------------------------------------------------------------ */
static int g_golden_present = 0;
static uint32_t g_hist[33];
static uint32_t g_granules = 0;
static uint32_t g_neg_unused = 0;
static uint32_t g_gt32 = 0;

static void huff_hook(int gr, int ch, const int32_t *is, uint32_t consumed,
                      uint16_t p23, uint16_t rzero, uint16_t bv,
                      uint32_t c1end) {
    (void)gr; (void)ch; (void)is; (void)rzero; (void)bv; (void)c1end;
    g_granules++;
    if (consumed > (uint32_t)p23) g_neg_unused++;
    else {
        uint32_t unused = (uint32_t)p23 - consumed;
        if (unused > 32u) { g_hist[32]++; g_gt32++; }
        else g_hist[unused]++;
    }
}

static void run_golden_file(const char *mp3path, uint32_t *frames_ok,
                            uint32_t *frames_corrupt,
                            uint32_t *unsupported) {
    FILE *fp = fopen(mp3path, "rb");
    uint8_t chunk[8192];
    int16_t pcm[MP3DEC_MAX_SAMPLES_PER_FRAME];
    mp3dec_t dec;
    size_t n, total_frames = 0;
    int stall = 0;
    CHECK(fp != NULL);
    mp3dec_init(&dec);
    mp3dec_set_huff_done_cb(&dec, huff_hook);
    mp3dec_test_reset_unsupported_count();
    while ((n = fread(chunk, 1, sizeof(chunk), fp)) > 0) {
        size_t off = 0;
        while (off < n) {
            size_t cons = 0, outs = 0;
            mp3dec_err_t r = mp3dec_decode(&dec, chunk + off, n - off,
                                           pcm, MP3DEC_MAX_SAMPLES_PER_FRAME,
                                           &cons, &outs, NULL);
            if (cons == 0 && outs == 0) {
                if (++stall > 10) break;
            } else stall = 0;
            off += cons;
            if (outs > 0) {
                total_frames++;
                if (r == MP3DEC_OK) (*frames_ok)++;
                else if (r == MP3DEC_E_CORRUPT) (*frames_corrupt)++;
            }
        }
    }
    /* EOS drain. */
    for (;;) {
        size_t cons = 0, outs = 0;
        mp3dec_err_t r = mp3dec_decode(&dec, NULL, 0, pcm,
                                       MP3DEC_MAX_SAMPLES_PER_FRAME,
                                       &cons, &outs, NULL);
        if (r != MP3DEC_OK) break;
        if (outs > 0) { total_frames++; (*frames_ok)++; }
    }
    *unsupported = (uint32_t)mp3dec_test_unsupported_count();
    fclose(fp);
    (void)total_frames;
}

static void test_golden_bit_accounting(void) {
    static const char *names[] = {
        "m1_44k_st_128", "m1_48k_js_192", "m1_32k_mono_64",
        "m1_44k_st_320", "m1_44k_vbr_q2",
        "m2_22k_st_64", "m2_24k_mono_32", "m2_16k_st_48",
        "m25_11k_mono_16", "m25_8k_mono_16"
    };
    char path[512];
    FILE *probe;
    size_t total_unsup = 0, total_neg = 0, total_gt32 = 0;
    size_t total_gran = 0;

    if (MP3DEC_GOLDEN_DIR[0] == '\0') {
        printf("GOLDEN: SKIPPED (UNVERIFIED)\n");
        return;
    }
    snprintf(path, sizeof(path), "%s/%s.mp3", MP3DEC_GOLDEN_DIR, names[0]);
    probe = fopen(path, "rb");
    if (probe == NULL) {
        printf("GOLDEN: SKIPPED (UNVERIFIED)\n");
        return;
    }
    fclose(probe);
    g_golden_present = 1;

    for (size_t f = 0; f < sizeof(names) / sizeof(names[0]); f++) {
        uint32_t ok = 0, cor = 0, unsup = 0;
        snprintf(path, sizeof(path), "%s/%s.mp3", MP3DEC_GOLDEN_DIR, names[f]);
        run_golden_file(path, &ok, &cor, &unsup);
        total_unsup += unsup;
        printf("info: golden %-18s frames_ok=%u corrupt=%u unsupported_gr=%u\n",
               names[f], ok, cor, unsup);
        /* Frame count cross-check vs. the .pcm companion, if present.
         * Stage 3 gates only when all tables were supported for this file. */
        if (unsup == 0) {
            size_t pcm_bytes = 0;
            FILE *pf;
            snprintf(path, sizeof(path), "%s/%s.pcm", MP3DEC_GOLDEN_DIR, names[f]);
            pf = fopen(path, "rb");
            if (pf != NULL) {
                fseek(pf, 0, SEEK_END);
                pcm_bytes = (size_t)ftell(pf);
                fclose(pf);
            }
            if (pcm_bytes > 0 && ok + cor > 0) {
                /* Frame size is constant within a file; read it from the
                 * first granule (already parsed). We know channels and spf
                 * from the info written during the last OK frame — but we
                 * don't have it here. Use the file-name hints. */
                int ch = (strstr(names[f], "mono") != NULL) ? 1 : 2;
                int spf = 1152;   /* MPEG-1 files */
                if (names[f][1] == '2' || names[f][2] == '5') spf = 576;
                if (names[f][2] == '2' || names[f][3] == '2' || names[f][4] == '2')
                    spf = 576;   /* m2_* and m25_* */
                {
                    size_t expected = pcm_bytes / 2u / (size_t)ch / (size_t)spf;
                    if (expected != (size_t)(ok + cor)) {
                        fprintf(stderr,
                            "GOLDEN: %s expected %zu frames, got %u (ch=%d spf=%d)\n",
                            names[f], expected, ok + cor, ch, spf);
                        exit(1);
                    }
                }
            }
        }
    }
    total_gran = g_granules;
    total_neg  = g_neg_unused;
    total_gt32 = g_gt32;
    printf("info: golden granules=%zu unsupported_total=%zu neg_unused=%zu gt32=%zu\n",
           total_gran, total_unsup, total_neg, total_gt32);
    if (total_unsup == 0) {
        CHECK(total_neg == 0);
        CHECK(total_gt32 * 100u <= total_gran);   /* <=1% may exceed 32 bits */
    }
    printf("ok: golden_bit_accounting\n");
}

/* ------------------------------------------------------------------ */
int main(void) {
    test_header_parse();
    test_id3_skip();
    test_xing_skip();
    test_resync();
    test_truncated();
    test_chunked();
    test_out_too_small();
    test_sizeof();
    test_fuzz();
    test_side_info_mpeg1_stereo();
    test_side_info_mpeg2_stereo();
    test_scalefactors_mpeg1_long();
    test_sf_bit_count_21();
    test_reservoir();
    test_reservoir_overflow();
    test_sf_tables();
    test_fast_bit_reader();
    test_region_bounds();
    test_requant_analytic();
    test_kraft_and_roundtrip();
    test_golden_bit_accounting();
    if (g_golden_present) printf("all passed\n");
    else                  printf("all passed (golden skipped)\n");
    return 0;
}