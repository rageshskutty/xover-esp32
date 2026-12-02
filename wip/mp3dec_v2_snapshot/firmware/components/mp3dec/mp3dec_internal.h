/* firmware/components/mp3dec/mp3dec_internal.h
 *
 * Internal declarations shared by the decoder .c files and by host tests.
 * Not part of the public API. These symbols are exported only because the
 * test binary links against the library; they are NOT part of the ABI
 * contract and may change without notice.
 *
 * Q-FORMAT CHOICES (planned; used from Stage 3 onward):
 *   - Requantised spectrum xr[]:       int32_t, Q24.
 *   - IMDCT output (time domain):      int32_t, Q27, in xr[] in place.
 *   - Overlap history hist[]:          int16_t, Q12.
 *   - Polyphase synthesis V[]:         int32_t, Q23.
 *   - PCM output:                      int16_t, saturated from Q15.
 * NO float or double is used anywhere in the decoder.
 */
#ifndef MP3DEC_INTERNAL_H
#define MP3DEC_INTERNAL_H

#include <stdint.h>
#include <stddef.h>
#include "mp3dec.h"

/* ------------------------------------------------------------------ */
/* Bit reader - big-endian, MSB-first. In Stage 2 the read is
 * bit-at-a-time; Stage 3 will replace the implementation with a
 * 32/64-bit refill while keeping the same interface. The bit reader
 * pads with zero bits past the end of the buffer (never OOB reads). */
/* ------------------------------------------------------------------ */
typedef struct {
    const uint8_t *buf;
    uint32_t byte_len;
    uint32_t bit_pos;
} mp3dec_br_t;

void     mp3dec_br_init(mp3dec_br_t *br, const uint8_t *buf, uint32_t byte_len);
uint32_t mp3dec_br_read(mp3dec_br_t *br, unsigned nbits);   /* nbits <= 32 */
void     mp3dec_br_skip(mp3dec_br_t *br, unsigned nbits);

/* ------------------------------------------------------------------ */
/* Flash tables. Defined in mp3dec_tables.c.                          */
/* Index = sample-rate index 0..8:
 *   0=44100, 1=48000, 2=32000, 3=22050, 4=24000, 5=16000,
 *   6=11025, 7=12000, 8=8000.
 * Long table: 23 boundaries = 22 SFB bands.
 * Short table: 14 boundaries = 13 SFB bands per window.
 * CONFIDENCE:
 *   indices 0,1,2 (MPEG-1): HIGH (ISO 11172-3 Table 3-B.8).
 *   indices 3,4,5 (MPEG-2 LSF): MEDIUM (ISO 13818-3, from memory).
 *   indices 6,7,8 (MPEG-2.5): LOW (assumed same as 3,4,5). */
extern const uint16_t mp3dec_sf_long[9][23];
extern const uint8_t  mp3dec_sf_short[9][14];

/* pretab (ISO 11172-3 Table 3-B.6) - 22 entries. HIGH confidence. */
extern const uint8_t  mp3dec_pretab[22];

/* MPEG-1 scalefactor slen table (ISO 11172-3 Table 2.B.4).
 * [sfc & 0xF][0] = slen1 (bands 0..10), [1] = slen2 (bands 11..20).
 * HIGH confidence. */
extern const uint8_t  mp3dec_slen_mpeg1[16][2];

/* Map sample_rate (Hz) to table index 0..8, or -1 if unknown. */
int mp3dec_sf_rate_idx(uint32_t sample_rate);

/* Decode scalefactors for one granule/channel. Advances `br` past the
 * scalefactor bits. Returns 1 on success, 0 on malformed/over-consumption.
 * NOTE (Stage 2): assumes ALL scalefactor bands are present, which is
 * conservative but not spec-correct for real streams. Stage 3 will call
 * with the exact band count derived from Huffman decode. */
int mp3dec_decode_scalefactors(mp3dec_t *dec, int gr, int ch, mp3dec_br_t *br);

/* Huffman decode (mp3dec_huff.c). Returns 0 on success, -1 on error
 * (unsupported table or over-consumption past part2_end_bit).
 * is_int[] receives 576 int32; rzero reports trailing zeros. */
int mp3dec_huff_decode(const mp3dec_t *dec, mp3dec_gr_ch_t *g,
                       int ch_is_right_intensity,
                       mp3dec_br_t *br, uint32_t part2_end_bit,
                       int32_t is_int[MP3DEC_XR_SIZE],
                       uint16_t *rzero_out, uint32_t *count1_end_bit);

/* Requantise one granule/channel into xr_out[] (Q20 int32). */
void mp3dec_requantise(const mp3dec_t *dec, int gr, int ch,
                       const int32_t is_int[MP3DEC_XR_SIZE],
                       int32_t xr_out[MP3DEC_XR_SIZE]);

#ifdef MP3DEC_TESTING
int  mp3dec_huff_table_size(int table_id);
int  mp3dec_huff_iterate(int table_id, int idx,
                         unsigned *hlen, uint32_t *hcod,
                         uint8_t *x, uint8_t *y);
void mp3dec_test_note_unsupported_table(int table_id);
int  mp3dec_test_unsupported_count(void);
void mp3dec_test_reset_unsupported_count(void);
#endif

/* Huffman decode (mp3dec_huff.c). Returns 0 on success, -1 on error
 * (unsupported table or over-consumption past part2_end_bit).
 * is_int[] receives 576 int32; rzero reports trailing zeros. */
int mp3dec_huff_decode(const mp3dec_t *dec, mp3dec_gr_ch_t *g,
                       int ch_is_right_intensity,
                       mp3dec_br_t *br, uint32_t part2_end_bit,
                       int32_t is_int[MP3DEC_XR_SIZE],
                       uint16_t *rzero_out, uint32_t *count1_end_bit);

/* Requantise one granule/channel into xr_out[] (Q20 int32). */
void mp3dec_requantise(const mp3dec_t *dec, int gr, int ch,
                       const int32_t is_int[MP3DEC_XR_SIZE],
                       int32_t xr_out[MP3DEC_XR_SIZE]);

#ifdef MP3DEC_TESTING
int  mp3dec_huff_table_size(int table_id);
int  mp3dec_huff_iterate(int table_id, int idx,
                         unsigned *hlen, uint32_t *hcod,
                         uint8_t *x, uint8_t *y);
void mp3dec_test_note_unsupported_table(int table_id);
int  mp3dec_test_unsupported_count(void);
void mp3dec_test_reset_unsupported_count(void);
#endif

#endif /* MP3DEC_INTERNAL_H */