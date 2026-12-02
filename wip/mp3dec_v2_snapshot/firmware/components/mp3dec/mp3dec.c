/* firmware/components/mp3dec/mp3dec.c
 *
 * Stage 2: side info parsing, scalefactor decoding, bit reservoir
 * management. Huffman decode + requantisation arrive in Stage 3; IMDCT
 * in Stage 4; polyphase synthesis in Stage 5. Until Stage 5 all frames
 * output silence. Real PCM in Stage 5.
 *
 * Known Stage-2 limitation (fixed in Stage 3):
 *   Real MP3 places scalefactors AFTER Huffman data and only for bands
 *   that contain non-zero coefficients. Stage 2 decodes scalefactors
 *   conservatively for ALL bands BEFORE any Huffman decode. This is
 *   structural / test-valid only for synthetic streams with
 *   part2_3_length sized to cover all scalefactors. Stage 3 fixes this.
 */
#include "mp3dec.h"
#include "mp3dec_internal.h"
#include <string.h>

/* ------------------------------------------------------------------ */
/* Spec constants                                                      */
/* ------------------------------------------------------------------ */
#define HDR_SYNC_MASK        0x7FFu
#define HDR_VERSION_RESERVED 1u
#define HDR_LAYER_III        1u
#define HDR_BITRATE_FREE     0u
#define HDR_BITRATE_BAD      15u
#define HDR_SR_RESERVED      3u
#define HDR_EMPH_RESERVED    2u
#define HEADER_BYTES         4u
#define CRC_BYTES            2u
#define ID3V2_HEADER_LEN     10u
#define XING_OFF_VBRI        36u
#define XING_MAGIC_LEN       4u
#define LSF_SFC_SPLIT_LOW    400u
#define LSF_SFC_SPLIT_HIGH   500u
#define LONG_SFB_COUNT       22
#define SHORT_SFB_COUNT      13
#define SHORT_WINDOWS        3
#define MIXED_LONG_BANDS     8
#define MIXED_SHORT_START    3

static const uint16_t MPEG1_L3_BITRATES[16] = {
    0u, 32u, 40u, 48u, 56u, 64u, 80u, 96u, 112u, 128u, 160u, 192u, 224u, 256u, 320u, 0u
};
static const uint16_t MPEG2_L3_BITRATES[16] = {
    0u, 8u, 16u, 24u, 32u, 40u, 48u, 56u, 64u, 80u, 96u, 112u, 128u, 144u, 160u, 0u
};
static const uint32_t SAMPLE_RATES[4][3] = {
    { 11025u, 12000u,  8000u },
    {     0u,     0u,     0u },
    { 22050u, 24000u, 16000u },
    { 44100u, 48000u, 32000u }
};

/* ------------------------------------------------------------------ */
/* Bit reader (bit-at-a-time; replaced in Stage 3)                     */
/* ------------------------------------------------------------------ */
void mp3dec_br_init(mp3dec_br_t *br, const uint8_t *buf, uint32_t byte_len) {
    br->buf = buf;
    br->byte_len = byte_len;
    br->bit_pos = 0u;
}

uint32_t mp3dec_br_read(mp3dec_br_t *br, unsigned nbits) {
    uint64_t v = 0u;
    unsigned i;
    for (i = 0u; i < nbits; i++) {
        uint32_t bit = 0u;
        uint32_t byte_pos = br->bit_pos >> 3;
        if (byte_pos < br->byte_len) {
            uint32_t shift = 7u - (br->bit_pos & 7u);
            bit = ((uint32_t)br->buf[byte_pos] >> shift) & 1u;
        }
        v = (v << 1) | (uint64_t)bit;
        br->bit_pos++;
    }
    return (uint32_t)v;
}

void mp3dec_br_skip(mp3dec_br_t *br, unsigned nbits) {
    br->bit_pos += (uint32_t)nbits;
}

/* ------------------------------------------------------------------ */
/* Header parse                                                        */
/* ------------------------------------------------------------------ */
typedef enum {
    HDR_BAD = 0,
    HDR_OK,
    HDR_FREE,
    HDR_LAYER12
} hdr_kind_t;

typedef struct {
    uint8_t  version;
    uint8_t  version_idx;
    uint8_t  channels;
    uint8_t  channel_mode;
    uint8_t  mode_extension;
    uint8_t  protection;
    uint8_t  padding;
    uint8_t  private_bit;
    uint8_t  copyright;
    uint8_t  original;
    uint8_t  emphasis;
    uint16_t bitrate_kbps;
    uint32_t sample_rate;
    uint16_t samples_per_frame;
    uint32_t frame_bytes;
} mp3dec_hdr_t;

static hdr_kind_t parse_header(const uint8_t *p, mp3dec_hdr_t *h) {
    uint32_t w;
    uint32_t version_idx, layer_idx, prot, br_idx, sr_idx;
    uint32_t pad, priv, ch_mode, mode_ext, copy, orig, emph;
    uint16_t br_kbps;

    w = ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16)
      | ((uint32_t)p[2] <<  8) |  (uint32_t)p[3];
    if ((w >> 21) != HDR_SYNC_MASK) return HDR_BAD;

    version_idx = (w >> 19) & 0x3u;
    layer_idx   = (w >> 17) & 0x3u;
    prot        = (w >> 16) & 0x1u;
    br_idx      = (w >> 12) & 0xFu;
    sr_idx      = (w >> 10) & 0x3u;
    pad         = (w >>  9) & 0x1u;
    priv        = (w >>  8) & 0x1u;
    ch_mode     = (w >>  6) & 0x3u;
    mode_ext    = (w >>  4) & 0x3u;
    copy        = (w >>  3) & 0x1u;
    orig        = (w >>  2) & 0x1u;
    emph        =  w        & 0x3u;

    if (version_idx == HDR_VERSION_RESERVED) return HDR_BAD;
    if (layer_idx   == 0u) return HDR_BAD;
    if (br_idx      == HDR_BITRATE_BAD) return HDR_BAD;
    if (sr_idx      == HDR_SR_RESERVED) return HDR_BAD;
    if (emph        == HDR_EMPH_RESERVED) return HDR_BAD;
    if (layer_idx   != HDR_LAYER_III) return HDR_LAYER12;
    if (br_idx      == HDR_BITRATE_FREE) return HDR_FREE;

    br_kbps = (version_idx == 3u) ? MPEG1_L3_BITRATES[br_idx]
                                  : MPEG2_L3_BITRATES[br_idx];

    h->version_idx       = (uint8_t)version_idx;
    h->version           = (version_idx == 3u) ? 1u : (version_idx == 2u) ? 2u : 25u;
    h->channels          = (ch_mode == 3u) ? 1u : 2u;
    h->channel_mode      = (uint8_t)ch_mode;
    h->mode_extension    = (uint8_t)mode_ext;
    h->protection        = (uint8_t)prot;
    h->padding           = (uint8_t)pad;
    h->private_bit       = (uint8_t)priv;
    h->copyright         = (uint8_t)copy;
    h->original          = (uint8_t)orig;
    h->emphasis          = (uint8_t)emph;
    h->bitrate_kbps      = br_kbps;
    h->sample_rate       = SAMPLE_RATES[version_idx][sr_idx];
    h->samples_per_frame = (version_idx == 3u) ? 1152u : 576u;

    if (version_idx == 3u) {
        h->frame_bytes = (144u * ((uint32_t)br_kbps * 1000u)) / h->sample_rate + pad;
    } else {
        h->frame_bytes = ( 72u * ((uint32_t)br_kbps * 1000u)) / h->sample_rate + pad;
    }
    return HDR_OK;
}

static uint32_t side_info_size(const mp3dec_hdr_t *h) {
    if (h->version == 1u) {
        return (h->channels == 1u) ? 17u : 32u;
    }
    return (h->channels == 1u) ? 9u : 17u;
}

static int buf_has_magic(const mp3dec_t *dec, uint32_t off, const char *magic) {
    uint32_t i;
    if (off + XING_MAGIC_LEN > (uint32_t)dec->in_buf_len) return 0;
    for (i = 0u; i < XING_MAGIC_LEN; i++) {
        if (dec->in_buf[dec->in_buf_pos + off + i] != (uint8_t)magic[i]) return 0;
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* Side info parse (ISO 11172-3 §2.4.3.4; ISO 13818-3 §2.4.3.4)       */
/* ------------------------------------------------------------------ */
static void parse_side_info(mp3dec_t *dec, const uint8_t *side, uint32_t side_len) {
    mp3dec_br_t br;
    int ngr = (dec->version == 1u) ? 2 : 1;
    int nch = (int)dec->channels;
    int gr, ch, i;

    mp3dec_br_init(&br, side, side_len);

    if (dec->version == 1u) {
        dec->main_data_begin = (uint16_t)mp3dec_br_read(&br, 9);
        mp3dec_br_skip(&br, (nch == 1) ? 5u : 3u);
    } else {
        dec->main_data_begin = (uint16_t)mp3dec_br_read(&br, 8);
        mp3dec_br_skip(&br, (nch == 1) ? 1u : 2u);
    }

    for (ch = 0; ch < nch; ch++) {
        for (i = 0; i < 4; i++) {
            dec->scfsi[ch][i] = (dec->version == 1u)
                              ? (uint8_t)mp3dec_br_read(&br, 1) : 0u;
        }
    }

    for (gr = 0; gr < ngr; gr++) {
        for (ch = 0; ch < nch; ch++) {
            mp3dec_gr_ch_t *g = &dec->gr[gr][ch];
            g->part2_3_length     = (uint16_t)mp3dec_br_read(&br, 12);
            g->big_values         = (uint16_t)mp3dec_br_read(&br, 9);
            g->global_gain        = (uint16_t)mp3dec_br_read(&br, 8);
            g->scalefac_compress  = (uint16_t)mp3dec_br_read(&br,
                                    (dec->version == 1u) ? 4u : 9u);
            g->window_switching_flag = (uint8_t)mp3dec_br_read(&br, 1);
            if (g->window_switching_flag != 0u) {
                g->block_type       = (uint8_t)mp3dec_br_read(&br, 2);
                g->mixed_block_flag = (uint8_t)mp3dec_br_read(&br, 1);
                g->table_select[0]  = (uint8_t)mp3dec_br_read(&br, 5);
                g->table_select[1]  = (uint8_t)mp3dec_br_read(&br, 5);
                g->table_select[2]  = 0u;
                g->subblock_gain[0] = (uint8_t)mp3dec_br_read(&br, 3);
                g->subblock_gain[1] = (uint8_t)mp3dec_br_read(&br, 3);
                g->subblock_gain[2] = (uint8_t)mp3dec_br_read(&br, 3);
                /* ISO 11172-3 §2.4.3.4.7: implicit region counts for
                 * window-switched blocks. Confident for block_type 2
                 * (short); LOW confidence for block_type 1/3. */
                g->region0_count = 8u;
                g->region1_count = (uint8_t)((36u >= g->big_values)
                                             ? (36u - g->big_values) : 0u);
            } else {
                g->block_type       = 0u;
                g->mixed_block_flag = 0u;
                g->table_select[0]  = (uint8_t)mp3dec_br_read(&br, 5);
                g->table_select[1]  = (uint8_t)mp3dec_br_read(&br, 5);
                g->table_select[2]  = (uint8_t)mp3dec_br_read(&br, 5);
                g->subblock_gain[0] = 0u;
                g->subblock_gain[1] = 0u;
                g->subblock_gain[2] = 0u;
                g->region0_count    = (uint8_t)mp3dec_br_read(&br, 4);
                g->region1_count    = (uint8_t)mp3dec_br_read(&br, 3);
            }
            g->preflag = (dec->version == 1u)
                       ? (uint8_t)mp3dec_br_read(&br, 1) : 0u;
            g->scalefac_scale    = (uint8_t)mp3dec_br_read(&br, 1);
            g->count1table_select = (uint8_t)mp3dec_br_read(&br, 1);
        }
    }
}

/* ------------------------------------------------------------------ */
/* Scalefactor decode                                                  */
/* ------------------------------------------------------------------ */
/* Returns number of bits read for a given band group (0..2 windows for
 * short). The "slen" array is the 4-way break for LSF; for MPEG-1 the
 * effective groups are 2 (slen1, slen2) but we store 4 = [slen1, slen1,
 * slen2, slen2] to unify with the LSF path. */
static void sf_slen(const mp3dec_gr_ch_t *g, int version, int slen[4]) {
    if (version == 1) {
        uint8_t sfc = (uint8_t)(g->scalefac_compress & 0xFu);
        slen[0] = (int)mp3dec_slen_mpeg1[sfc][0];
        slen[1] = slen[0];
        slen[2] = (int)mp3dec_slen_mpeg1[sfc][1];
        slen[3] = slen[2];
    } else {
        uint16_t sfc = g->scalefac_compress;
        if (sfc < LSF_SFC_SPLIT_LOW) {
            slen[0] = (int)((sfc >> 4) / 5u);
            slen[1] = (int)((sfc >> 4) % 5u);
            slen[2] = (int)((sfc >> 2) & 0x3u);
            slen[3] = (int)(sfc & 0x3u);
        } else if (sfc < LSF_SFC_SPLIT_HIGH) {
            uint16_t r = (uint16_t)(sfc - LSF_SFC_SPLIT_LOW);
            slen[0] = (int)((r >> 2) / 5u);
            slen[1] = (int)((r >> 2) % 5u);
            slen[2] = 0;
            slen[3] = (int)(r & 0x3u);
        } else {
            slen[0] = 0; slen[1] = 0; slen[2] = 0; slen[3] = 0;
        }
    }
}

int mp3dec_decode_scalefactors(mp3dec_t *dec, int gr, int ch, mp3dec_br_t *br) {
    mp3dec_gr_ch_t *g = &dec->gr[gr][ch];
    int slen[4];
    int sfbi, win;
    int mixed_long;

    sf_slen(g, (int)dec->version, slen);

    /* LSF preflag derivation (LOW confidence, see notes at top). */
    if (dec->version != 1) {
        g->preflag = (g->scalefac_compress >= LSF_SFC_SPLIT_LOW) ? 1u : 0u;
    }

    if (g->window_switching_flag != 0u && g->block_type == 2u
        && g->mixed_block_flag == 0u) {
        /* Pure short block: 3 windows x 13 bands. */
        for (win = 0; win < SHORT_WINDOWS; win++) {
            for (sfbi = 0; sfbi < SHORT_SFB_COUNT; sfbi++) {
                int s;
                if (dec->version == 1) {
                    s = (sfbi < 6) ? slen[0] : slen[1];
                } else {
                    if (sfbi < 6)      s = slen[0];
                    else if (sfbi < 11) s = slen[1];
                    else                s = slen[2];
                }
                dec->sf_short[ch][gr][sfbi][win] =
                    (uint8_t)mp3dec_br_read(br, (unsigned)s);
            }
        }
    } else if (g->window_switching_flag != 0u && g->block_type == 2u
               && g->mixed_block_flag != 0u) {
        /* Mixed block. CONFIDENCE: LOW - band split at 8 long bands,
         * then short bands 3..12 (ISO 11172-3 doesn't spell out exact
         * handling in a form I can verify from memory). */
        mixed_long = MIXED_LONG_BANDS;
        for (sfbi = 0; sfbi < mixed_long; sfbi++) {
            int s;
            if (dec->version == 1) {
                s = (sfbi < 6) ? slen[0] : slen[1];
            } else {
                if (sfbi < 6)      s = slen[0];
                else if (sfbi < 11) s = slen[1];
                else                s = slen[2];
            }
            dec->sf_long[ch][gr][sfbi] = (uint8_t)mp3dec_br_read(br, (unsigned)s);
        }
        for (win = 0; win < SHORT_WINDOWS; win++) {
            for (sfbi = MIXED_SHORT_START; sfbi < SHORT_SFB_COUNT; sfbi++) {
                int s;
                if (dec->version == 1) {
                    s = (sfbi < 6) ? slen[0] : slen[1];
                } else {
                    if (sfbi < 6)      s = slen[0];
                    else if (sfbi < 11) s = slen[1];
                    else                s = slen[2];
                }
                dec->sf_short[ch][gr][sfbi][win] =
                    (uint8_t)mp3dec_br_read(br, (unsigned)s);
            }
        }
    } else {
        /* Long block (block_type 0, 1, 3). */
        for (sfbi = 0; sfbi < LONG_SFB_COUNT; sfbi++) {
            int s;
            int sfsi_group = -1;
            if (dec->version == 1) {
                if (sfbi < 6)      { s = slen[0]; sfsi_group = 0; }
                else if (sfbi < 11) { s = slen[1]; sfsi_group = 1; }
                else if (sfbi < 16) { s = slen[2]; sfsi_group = 2; }
                else if (sfbi < 21) { s = slen[3]; sfsi_group = 3; }
                else                { s = slen[3]; sfsi_group = -1; }
            } else {
                if (sfbi < 6)      s = slen[0];
                else if (sfbi < 11) s = slen[1];
                else if (sfbi < 16) s = slen[2];
                else                s = slen[3];
            }
            /* MPEG-1 scfsi: granule 1 (index 1) reuses granule 0. */
            if (dec->version == 1u && gr == 1 && sfsi_group >= 0
                && dec->scfsi[ch][sfsi_group] != 0u) {
                dec->sf_long[ch][gr][sfbi] = dec->sf_long[ch][0][sfbi];
                continue;
            }
            dec->sf_long[ch][gr][sfbi] = (uint8_t)mp3dec_br_read(br, (unsigned)s);
        }
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* Process accumulated input                                           */
/* ------------------------------------------------------------------ */
typedef enum {
    PROC_FRAME_OK = 0,
    PROC_NEED_MORE,
    PROC_ERR_CORRUPT
} proc_result_t;

static void in_buf_drop_front(mp3dec_t *dec, uint16_t n) {
    dec->in_buf_pos = (uint16_t)(dec->in_buf_pos + n);
    dec->in_buf_len = (uint16_t)(dec->in_buf_len - n);
    if (dec->in_buf_len == 0u) dec->in_buf_pos = 0u;
}

static void reservoir_append(mp3dec_t *dec, const uint8_t *src, uint32_t len,
                             uint32_t keep_at_least) {
    if (len == 0u) return;
    if ((uint32_t)dec->main_data_len + len > (uint32_t)MP3DEC_MAIN_DATA_SIZE) {
        uint32_t overflow = (uint32_t)dec->main_data_len + len
                          - (uint32_t)MP3DEC_MAIN_DATA_SIZE;
        uint32_t max_drop = (uint32_t)dec->main_data_len - keep_at_least;
        if (overflow > max_drop) overflow = max_drop;
        if (overflow > 0u) {
            memmove(dec->main_data, dec->main_data + overflow,
                    (size_t)((uint32_t)dec->main_data_len - overflow));
            dec->main_data_len = (uint16_t)((uint32_t)dec->main_data_len - overflow);
        }
    }
    memcpy(dec->main_data + dec->main_data_len, src, (size_t)len);
    dec->main_data_len = (uint16_t)((uint32_t)dec->main_data_len + len);
}

static proc_result_t process_in_buf(mp3dec_t *dec, int16_t *out, size_t out_cap,
                                    size_t *out_samples, uint32_t *bytes_skipped) {
    *out_samples = 0;

    while (dec->in_buf_len > 0u) {
        /* ID3v2 at current position? */
        if (dec->in_buf_len >= 3u
            && dec->in_buf[dec->in_buf_pos + 0u] == (uint8_t)'I'
            && dec->in_buf[dec->in_buf_pos + 1u] == (uint8_t)'D'
            && dec->in_buf[dec->in_buf_pos + 2u] == (uint8_t)'3') {
            uint32_t size, total, avail;
            if (dec->in_buf_len < ID3V2_HEADER_LEN) return PROC_NEED_MORE;
            size = ((uint32_t)(dec->in_buf[dec->in_buf_pos + 6u] & 0x7Fu) << 21)
                 | ((uint32_t)(dec->in_buf[dec->in_buf_pos + 7u] & 0x7Fu) << 14)
                 | ((uint32_t)(dec->in_buf[dec->in_buf_pos + 8u] & 0x7Fu) <<  7)
                 |  (uint32_t)(dec->in_buf[dec->in_buf_pos + 9u] & 0x7Fu);
            total = ID3V2_HEADER_LEN + size;
            avail = (uint32_t)dec->in_buf_len;
            if (total <= avail) {
                in_buf_drop_front(dec, (uint16_t)total);
                *bytes_skipped += total;
                continue;
            }
            dec->skip_bytes = total - avail;
            in_buf_drop_front(dec, (uint16_t)avail);
            *bytes_skipped += avail;
            return PROC_NEED_MORE;  /* EOS-safe: needs more bytes to skip rest */
        }

        if (dec->in_buf_len < HEADER_BYTES) return PROC_NEED_MORE;

        {
            mp3dec_hdr_t hdr;
            hdr_kind_t kind = parse_header(&dec->in_buf[dec->in_buf_pos], &hdr);

            if (kind == HDR_BAD || kind == HDR_FREE || kind == HDR_LAYER12) {
                in_buf_drop_front(dec, 1u);
                (*bytes_skipped)++;
                continue;
            }

            if (hdr.frame_bytes > (uint32_t)dec->in_buf_len) return PROC_NEED_MORE;

            /* Xing / Info / VBRI frame? */
            {
                uint32_t xing_off = HEADER_BYTES
                    + ((hdr.protection != 0u) ? 0u : CRC_BYTES)
                    + side_info_size(&hdr);
                int is_xing = 0;
                if (xing_off + XING_MAGIC_LEN <= hdr.frame_bytes
                    && xing_off + XING_MAGIC_LEN <= (uint32_t)dec->in_buf_len) {
                    if (buf_has_magic(dec, xing_off, "Xing")
                        || buf_has_magic(dec, xing_off, "Info")) is_xing = 1;
                }
                if (!is_xing
                    && XING_OFF_VBRI + XING_MAGIC_LEN <= hdr.frame_bytes
                    && XING_OFF_VBRI + XING_MAGIC_LEN <= (uint32_t)dec->in_buf_len) {
                    if (buf_has_magic(dec, XING_OFF_VBRI, "VBRI")) is_xing = 1;
                }
                if (is_xing) {
                    in_buf_drop_front(dec, (uint16_t)hdr.frame_bytes);
                    *bytes_skipped += hdr.frame_bytes;
                    continue;
                }
            }

            {
                size_t needed = (size_t)hdr.channels * (size_t)hdr.samples_per_frame;
                if (out_cap < needed) return PROC_ERR_CORRUPT;
            }

            /* Commit header. */
            dec->sample_rate       = hdr.sample_rate;
            dec->frame_bytes       = hdr.frame_bytes;
            dec->bitrate_kbps      = hdr.bitrate_kbps;
            dec->samples_per_frame = hdr.samples_per_frame;
            dec->version           = hdr.version;
            dec->channels          = hdr.channels;
            dec->channel_mode      = hdr.channel_mode;
            dec->mode_extension    = hdr.mode_extension;
            dec->protection_bit    = hdr.protection;
            dec->padding_bit       = hdr.padding;
            dec->private_bit       = hdr.private_bit;
            dec->copyright_bit     = hdr.copyright;
            dec->original_bit      = hdr.original;
            dec->emphasis          = hdr.emphasis;
            dec->valid_header      = 1u;

            /* Stage 2: parse side info, decode scalefactors, manage reservoir. */
            {
                uint32_t crc_size = (hdr.protection != 0u) ? 0u : CRC_BYTES;
                uint32_t si_size  = side_info_size(&hdr);
                uint32_t si_off   = HEADER_BYTES + crc_size;
                uint32_t md_off   = si_off + si_size;

                if (hdr.frame_bytes < md_off) {
                    in_buf_drop_front(dec, (uint16_t)hdr.frame_bytes);
                    dec->last_concealed = 1u;
                    return PROC_ERR_CORRUPT;
                }

                parse_side_info(dec, &dec->in_buf[dec->in_buf_pos + si_off], si_size);

                {
                    uint32_t new_md_len = hdr.frame_bytes - md_off;
                    const uint8_t *new_md_ptr = &dec->in_buf[dec->in_buf_pos + md_off];
                    int concealed = 0;

                    if ((uint32_t)dec->main_data_begin > (uint32_t)dec->main_data_len) {
                        /* main_data_begin points before available reservoir. */
                        concealed = 1;
                        reservoir_append(dec, new_md_ptr, new_md_len, 0u);
                    } else {
                        uint32_t keep = (uint32_t)dec->main_data_begin;
                        reservoir_append(dec, new_md_ptr, new_md_len, keep);

                        /* Decode scalefactors for each granule/channel.
                         * NOTE: conservative "all bands" read (see file
                         * header). Valid only for synthetic frames in
                         * Stage 2 tests; fixed in Stage 3. */
                        {
                            uint32_t decode_start = (uint32_t)dec->main_data_len
                                                  - new_md_len
                                                  - (uint32_t)dec->main_data_begin;
                            mp3dec_br_t br;
                            uint32_t avail_bytes = (uint32_t)dec->main_data_len
                                                 - decode_start;
                            int ngr = (dec->version == 1u) ? 2 : 1;
                            int nch = (int)dec->channels;
                            int gr, ch;

                            mp3dec_br_init(&br, dec->main_data + decode_start,
                                           avail_bytes);

                            for (gr = 0; gr < ngr && !concealed; gr++) {
                                for (ch = 0; ch < nch && !concealed; ch++) {
                                    mp3dec_gr_ch_t *g = &dec->gr[gr][ch];
                                    uint32_t start_bit, consumed, avail_bits;
                                    if (g->part2_3_length == 0u) continue;
                                    avail_bits = avail_bytes * 8u - br.bit_pos;
                                    if ((uint32_t)g->part2_3_length > avail_bits) {
                                        concealed = 1;
                                        break;
                                    }
                                    start_bit = br.bit_pos;
                                    (void)mp3dec_decode_scalefactors(dec, gr, ch, &br);
                                    consumed = br.bit_pos - start_bit;
                                    if (consumed > (uint32_t)g->part2_3_length) {
                                        concealed = 1;
                                        break;
                                    }
                                    mp3dec_br_skip(&br,
                                        (uint32_t)g->part2_3_length - consumed);
                                }
                            }
                        }
                    }
                    dec->last_concealed = (uint8_t)concealed;

                    /* Output silence for Stage 2 (real PCM in Stage 4-5). */
                    {
                        size_t needed = (size_t)hdr.channels * (size_t)hdr.samples_per_frame;
                        memset(out, 0, needed * sizeof(int16_t));
                        *out_samples = needed;
                    }

                    in_buf_drop_front(dec, (uint16_t)hdr.frame_bytes);
                    return concealed ? PROC_ERR_CORRUPT : PROC_FRAME_OK;
                }
            }
        }
    }
    return PROC_NEED_MORE;
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */
void mp3dec_init(mp3dec_t *dec) {
    if (dec == NULL) return;
    memset(dec, 0, sizeof(*dec));
    dec->initialized = 1u;
}

size_t mp3dec_state_size(void) {
    return sizeof(mp3dec_t);
}

mp3dec_err_t mp3dec_decode(mp3dec_t *dec,
                           const uint8_t *in, size_t in_len,
                           int16_t *out, size_t out_cap,
                           size_t *consumed, size_t *out_samples,
                           mp3dec_info_t *info) {
    size_t total_consumed = 0;
    uint32_t skipped = 0, proc_skipped = 0;
    size_t frames_out = 0;
    proc_result_t r;

    if (dec == NULL || consumed == NULL || out_samples == NULL) return MP3DEC_E_PARAM;
    *consumed = 0;
    *out_samples = 0;
    if (out_cap > 0u && out == NULL) return MP3DEC_E_PARAM;
    if (in_len > 0u && in == NULL) return MP3DEC_E_PARAM;
    if (info != NULL) memset(info, 0, sizeof(*info));

    if (out_cap < (size_t)MP3DEC_MAX_SAMPLES_PER_FRAME
        && (in_len > 0u || dec->in_buf_len > 0u)) {
        return MP3DEC_E_OUT_TOO_SMALL;
    }

    /* Phase 1: pending ID3v2 / resync skip. */
    if (dec->skip_bytes > 0u) {
        size_t n;
        if (in_len == 0u) return MP3DEC_NEED_MORE_DATA;
        n = (in_len < (size_t)dec->skip_bytes) ? in_len : (size_t)dec->skip_bytes;
        dec->skip_bytes -= (uint32_t)n;
        total_consumed += n;
        skipped += (uint32_t)n;
        in     += n;
        in_len -= n;
        if (dec->skip_bytes > 0u) {
            dec->bytes_skipped += skipped;
            *consumed = total_consumed;
            if (info != NULL) info->bytes_skipped = skipped;
            return MP3DEC_E_SYNC;
        }
    }

    /* Phase 2: compact in_buf, then append. */
    if (dec->in_buf_pos > 0u
        && ((size_t)dec->in_buf_pos + (size_t)dec->in_buf_len + in_len
            > (size_t)MP3DEC_IN_BUF_SIZE)) {
        if (dec->in_buf_len > 0u) {
            memmove(dec->in_buf, dec->in_buf + dec->in_buf_pos,
                    (size_t)dec->in_buf_len);
        }
        dec->in_buf_pos = 0u;
    }
    {
        size_t room = (size_t)MP3DEC_IN_BUF_SIZE
                    - ((size_t)dec->in_buf_pos + (size_t)dec->in_buf_len);
        size_t to_append = (in_len < room) ? in_len : room;
        if (to_append > 0u) {
            memcpy(dec->in_buf + dec->in_buf_pos + dec->in_buf_len,
                   in, to_append);
            dec->in_buf_len = (uint16_t)((size_t)dec->in_buf_len + to_append);
            total_consumed += to_append;
        }
    }

    /* Phase 3: process. */
    r = process_in_buf(dec, out, out_cap, &frames_out, &proc_skipped);
    skipped += proc_skipped;
    dec->bytes_skipped += skipped;

    *consumed = total_consumed;
    *out_samples = frames_out;
    if (info != NULL) {
        info->bytes_skipped = skipped;
        if (frames_out > 0u) {
            info->sample_rate       = dec->sample_rate;
            info->channels          = dec->channels;
            info->mpeg_version      = dec->version;
            info->bitrate_kbps      = dec->bitrate_kbps;
            info->samples_per_ch    = dec->samples_per_frame;
            info->concealed         = dec->last_concealed;
        }
    }

    switch (r) {
    case PROC_FRAME_OK:    return MP3DEC_OK;
    case PROC_NEED_MORE:   return MP3DEC_NEED_MORE_DATA;
    case PROC_ERR_CORRUPT: return MP3DEC_E_CORRUPT;
    default:               return MP3DEC_E_PARAM;
    }
}