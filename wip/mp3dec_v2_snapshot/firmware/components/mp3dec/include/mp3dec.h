/* firmware/components/mp3dec/include/mp3dec.h
 *
 * MPEG-1/2/2.5 Layer III decoder for microcontrollers.
 * Push model: caller feeds compressed bytes, decoder emits interleaved
 * signed 16-bit PCM. At most one frame is produced per call.
 *
 * Thread-safety: none per instance. Different mp3dec_t instances can be
 * used concurrently on different threads (no global mutable state).
 *
 * Bounded work per call: every loop is bounded by a named constant.
 * Designed to run in a normal (non-RT) task on core 0 feeding a ring
 * buffer; a frame may take several hundred microseconds on ESP32-S3.
 *
 * CALLER CONTRACT - DRAINING IS REQUIRED:
 *   After the last compressed byte has been fed, the caller MUST keep
 *   calling mp3dec_decode() with in == NULL and in_len == 0 until it
 *   returns a status other than MP3DEC_OK. Only then are all buffered
 *   frames guaranteed to have been emitted. The pattern
 *       while (n) { r = mp3dec_decode(...); p += consumed; n -= consumed; }
 *   is INSUFFICIENT and silently loses trailing frames. Correct pattern:
 *
 *       while (n) {
 *           r = mp3dec_decode(&dec, p, n, out, cap, &consumed, &outs, &info);
 *           p += consumed; n -= consumed;
 *           ... handle r / outs ...
 *       }
 *       // EOS drain:
 *       for (;;) {
 *           r = mp3dec_decode(&dec, NULL, 0, out, cap, &consumed, &outs, &info);
 *           if (r != MP3DEC_OK) break;
 *           ... handle outs ...
 *       }
 *
 * The struct is defined here so the caller can place it in .bss/static.
 * Its members are PRIVATE - do not read or write them.
 */
#ifndef MP3DEC_H
#define MP3DEC_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    MP3DEC_OK = 0,            /* one frame decoded, *out_samples > 0        */
    MP3DEC_NEED_MORE_DATA,    /* input consumed, no complete frame yet       */
    MP3DEC_E_PARAM,           /* NULL / bad argument                         */
    MP3DEC_E_OUT_TOO_SMALL,   /* out_cap < needed; nothing consumed          */
    MP3DEC_E_SYNC,            /* bytes skipped looking for a header          */
    MP3DEC_E_CORRUPT,         /* frame dropped; silent frame written         */
    MP3DEC_E_UNSUPPORTED      /* valid stream, unsupported feature           */
} mp3dec_err_t;

typedef struct {
    uint32_t sample_rate;       /* Hz */
    uint8_t  channels;          /* 1 or 2 */
    uint8_t  mpeg_version;      /* 1, 2 or 25 for 2.5 */
    uint16_t bitrate_kbps;
    uint16_t samples_per_ch;    /* 1152 (MPEG-1) or 576 (MPEG-2/2.5) */
    uint32_t bytes_skipped;     /* resync bytes dropped in this call */
    uint8_t  concealed;         /* 1 if this frame was replaced by silence */
    /* Extension fields (not in the original spec text, added for Xing/LAME) */
    uint32_t encoder_delay;     /* LAME delay, if Xing/LAME header present */
    uint32_t encoder_padding;   /* LAME padding, if Xing/LAME header present */
} mp3dec_info_t;

#define MP3DEC_MAX_SAMPLES_PER_FRAME 2304U   /* 1152 * 2 channels */

/* ------------------------------------------------------------------ */
/* Capacity constants                                                 */
/* ------------------------------------------------------------------ */
/* Bit reservoir size. Sized to hold (MAX_MAIN_DATA_BEGIN + worst-case
 * per-frame main data). Worst case is mono MPEG-1 at 320 kbps / 32 kHz:
 * frame_bytes = 144*320000/32000 + 1 = 1441; side_info = 17;
 * crc = 0 (no CRC); main data = 1441 - 4 - 17 = 1420.
 * 511 + 1420 = 1931; we round up to 2048 for alignment and safety.
 * (The original 1920 figure assumed stereo side-info sizes and is
 * insufficient for mono.) */
#define MP3DEC_MAIN_DATA_SIZE   2048
#define MP3DEC_MAX_MAIN_DATA_BEGIN 511u  /* 9-bit field, MPEG-1 */

#define MP3DEC_IN_BUF_SIZE      1536   /* >= max MPEG-1 frame_bytes = 1441 */
#define MP3DEC_MAX_CHANNELS     2
#define MP3DEC_MAX_GRANULES     2
#define MP3DEC_XR_SIZE          576
#define MP3DEC_SYNTH_V_SIZE     512
#define MP3DEC_SFB_LONG_MAX     22     /* 22 long SFB bands */
#define MP3DEC_SFB_SHORT_MAX    13     /* 13 short SFB bands per window */
#define MP3DEC_IS_SIZE          576

/* Side info for one granule of one channel (ISO 11172-3 §2.4.3.4). */
typedef struct {
    uint16_t part2_3_length;
    uint16_t big_values;
    uint16_t global_gain;
    uint16_t scalefac_compress;
    uint8_t  window_switching_flag;
    uint8_t  block_type;
    uint8_t  mixed_block_flag;
    uint8_t  table_select[3];
    uint8_t  subblock_gain[3];
    uint8_t  region0_count;
    uint8_t  region1_count;
    uint8_t  preflag;
    uint8_t  scalefac_scale;
    uint8_t  count1table_select;
} mp3dec_gr_ch_t;

/* ------------------------------------------------------------------ */
/* Decoder state. PRIVATE - do not access members directly.           */
/* ------------------------------------------------------------------ */
typedef struct mp3dec {
    /* --- Header / configuration --- */
    uint32_t sample_rate;
    uint32_t frame_bytes;
    uint16_t bitrate_kbps;
    uint16_t samples_per_frame;
    uint16_t main_data_begin;
    uint8_t  version;             /* 1, 2, or 25 */
    uint8_t  channels;
    uint8_t  channel_mode;
    uint8_t  mode_extension;
    uint8_t  protection_bit;      /* 1 = no CRC, 0 = CRC present */
    uint8_t  padding_bit;
    uint8_t  private_bit;
    uint8_t  copyright_bit;
    uint8_t  original_bit;
    uint8_t  emphasis;
    uint8_t  valid_header;
    uint8_t  initialized;
    uint8_t  last_concealed;      /* 1 if last frame was concealed */
    uint8_t  reserved_hdr;

    /* --- Bit reservoir --- */
    uint8_t  main_data[MP3DEC_MAIN_DATA_SIZE];
    uint16_t main_data_len;

    /* --- Partial-frame input accumulation --- */
    uint8_t  in_buf[MP3DEC_IN_BUF_SIZE];
    uint16_t in_buf_len;
    uint16_t in_buf_pos;

    /* --- Resync / ID3 skip --- */
    uint32_t skip_bytes;
    uint32_t bytes_skipped;

    /* --- Xing / Info frame pending --- */
    uint8_t  skip_frame_after_header;
    uint8_t  reserved_misc[3];

    /* --- Side info --- */
    uint8_t  scfsi[MP3DEC_MAX_CHANNELS][4];
    mp3dec_gr_ch_t gr[MP3DEC_MAX_GRANULES][MP3DEC_MAX_CHANNELS];

    /* --- Scalefactors --- */
    uint8_t  sf_long[MP3DEC_MAX_CHANNELS][MP3DEC_MAX_GRANULES][MP3DEC_SFB_LONG_MAX];
    uint8_t  sf_short[MP3DEC_MAX_CHANNELS][MP3DEC_MAX_GRANULES][MP3DEC_SFB_SHORT_MAX][3];

    /* --- Intensity-stereo positions (Stage 4) --- */
    int8_t   is_pos[MP3DEC_MAX_CHANNELS][MP3DEC_IS_SIZE];

    /* --- Requantised spectrum (Stage 3-4) --- */
    int32_t  xr[MP3DEC_MAX_CHANNELS][MP3DEC_XR_SIZE];

    /* --- IMDCT overlap history (Stage 4) --- */
    int16_t  hist[MP3DEC_MAX_CHANNELS][MP3DEC_XR_SIZE];

    /* --- Polyphase synthesis V buffer (Stage 5) --- */
    int32_t  synth_v[MP3DEC_MAX_CHANNELS][MP3DEC_SYNTH_V_SIZE];
} mp3dec_t;

void mp3dec_init(mp3dec_t *dec);
size_t mp3dec_state_size(void);

/*
 * in/in_len : compressed bytes; any amount, any alignment. in == NULL is
 *             allowed only when in_len == 0 (EOS drain).
 * out       : interleaved signed 16-bit PCM, saturated.
 * out_cap   : capacity of out in int16_t SAMPLES.
 * consumed  : bytes of `in` taken (always set, also on error).
 * out_samples: total int16 samples written (always set; 0 when none).
 * info      : may be NULL; filled when a frame is produced or bytes skipped.
 *
 * Guarantee: every call either consumes >= 1 input byte, or outputs a
 * frame, or returns MP3DEC_E_OUT_TOO_SMALL (or MP3DEC_NEED_MORE_DATA for
 * a zero-input call with nothing pending).
 */
mp3dec_err_t mp3dec_decode(mp3dec_t *dec,
                           const uint8_t *in, size_t in_len,
                           int16_t *out, size_t out_cap,
                           size_t *consumed, size_t *out_samples,
                           mp3dec_info_t *info);

#ifdef __cplusplus
}
#endif
#endif /* MP3DEC_H */