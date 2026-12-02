/* firmware/components/mp3dec/mp3dec_tables.c
 *
 * Constant tables. All live in flash (static const). No mutable state.
 *
 * Citations:
 *   [1] ISO/IEC 11172-3:1993, Table 3-B.8 (scalefactor band boundaries)
 *   [2] ISO/IEC 11172-3:1993, Table 3-B.6 (pretab)
 *   [3] ISO/IEC 11172-3:1993, Table 2.B.4 (scalefactor slen)
 *   [4] ISO/IEC 13818-3:1998, Annex (MPEG-2 LSF scalefactor bands)
 *   [5] MPEG-2.5: unofficial; treated as MPEG-2 half-rates.
 *
 * CONFIDENCE LEVELS (see mp3dec_internal.h):
 *   - MPEG-1 tables [1][2][3]: HIGH
 *   - MPEG-2 LSF tables [4]:   MEDIUM (from memory; verify against spec)
 *   - MPEG-2.5 entries:        LOW (assumed = MPEG-2)
 */
#include "mp3dec_internal.h"

/* Long SFB boundaries. Index [rate][0..22]. Ends at 576 for all rows. */
const uint16_t mp3dec_sf_long[9][23] = {
    /* 44100 Hz - [1] HIGH */
    {  0u,  4u,  8u, 12u, 16u, 20u, 24u, 30u, 36u, 44u, 52u, 62u,
      74u, 90u,110u,134u,162u,196u,238u,288u,342u,418u,576u },
    /* 48000 Hz - [1] HIGH */
    {  0u,  4u,  8u, 12u, 16u, 20u, 24u, 30u, 36u, 42u, 50u, 60u,
      72u, 88u,106u,128u,156u,190u,230u,276u,330u,384u,576u },
    /* 32000 Hz - [1] HIGH */
    {  0u,  4u,  8u, 12u, 16u, 20u, 24u, 30u, 36u, 44u, 54u, 66u,
      82u,102u,126u,156u,194u,240u,296u,364u,448u,550u,576u },
    /* 22050 Hz - [4] MEDIUM */
    {  0u,  6u, 12u, 18u, 24u, 30u, 36u, 44u, 54u, 66u, 80u, 96u,
     116u,140u,168u,200u,238u,284u,336u,396u,464u,522u,576u },
    /* 24000 Hz - [4] MEDIUM */
    {  0u,  6u, 12u, 18u, 24u, 30u, 36u, 44u, 54u, 66u, 80u, 96u,
     114u,136u,162u,194u,232u,278u,332u,394u,464u,540u,576u },
    /* 16000 Hz - [4] MEDIUM */
    {  0u,  6u, 12u, 18u, 24u, 30u, 36u, 44u, 54u, 66u, 80u, 96u,
     116u,140u,168u,200u,238u,284u,336u,396u,464u,522u,576u },
    /* 11025 Hz - [5] LOW (assumed = 22050) */
    {  0u,  6u, 12u, 18u, 24u, 30u, 36u, 44u, 54u, 66u, 80u, 96u,
     116u,140u,168u,200u,238u,284u,336u,396u,464u,522u,576u },
    /* 12000 Hz - [5] LOW (assumed = 24000) */
    {  0u,  6u, 12u, 18u, 24u, 30u, 36u, 44u, 54u, 66u, 80u, 96u,
     114u,136u,162u,194u,232u,278u,332u,394u,464u,540u,576u },
    /*  8000 Hz - [5] LOW (assumed = 16000) */
    {  0u,  6u, 12u, 18u, 24u, 30u, 36u, 44u, 54u, 66u, 80u, 96u,
     116u,140u,168u,200u,238u,284u,336u,396u,464u,522u,576u }
};

/* Short SFB boundaries. Index [rate][0..13]. Ends at 192 for all rows. */
const uint8_t mp3dec_sf_short[9][14] = {
    /* 44100 Hz - [1] HIGH */
    {  0u,  4u,  8u, 12u, 16u, 22u, 30u, 40u, 52u, 66u, 84u,106u,136u,192u },
    /* 48000 Hz - [1] HIGH */
    {  0u,  4u,  8u, 12u, 16u, 22u, 28u, 38u, 50u, 64u, 80u,100u,126u,192u },
    /* 32000 Hz - [1] HIGH */
    {  0u,  4u,  8u, 12u, 16u, 22u, 30u, 42u, 58u, 78u,104u,138u,180u,192u },
    /* 22050 Hz - [4] MEDIUM */
    {  0u,  4u,  8u, 12u, 18u, 24u, 32u, 42u, 56u, 74u,100u,132u,174u,192u },
    /* 24000 Hz - [4] MEDIUM */
    {  0u,  4u,  8u, 12u, 18u, 26u, 36u, 48u, 62u, 80u,104u,136u,180u,192u },
    /* 16000 Hz - [4] MEDIUM */
    {  0u,  4u,  8u, 12u, 18u, 26u, 36u, 48u, 62u, 80u,104u,134u,174u,192u },
    /* 11025 Hz - [5] LOW (assumed = 22050) */
    {  0u,  4u,  8u, 12u, 18u, 24u, 32u, 42u, 56u, 74u,100u,132u,174u,192u },
    /* 12000 Hz - [5] LOW (assumed = 24000) */
    {  0u,  4u,  8u, 12u, 18u, 26u, 36u, 48u, 62u, 80u,104u,136u,180u,192u },
    /*  8000 Hz - [5] LOW (assumed = 16000) */
    {  0u,  4u,  8u, 12u, 18u, 26u, 36u, 48u, 62u, 80u,104u,134u,174u,192u }
};

/* [2] HIGH */
const uint8_t mp3dec_pretab[22] = {
    0u,0u,0u,0u,0u,0u,0u,0u,0u,0u,0u,1u,1u,1u,1u,2u,2u,3u,3u,3u,2u,0u
};

/* [3] HIGH. slen1 and slen2 for MPEG-1, index = scalefac_compress (4 bits). */
const uint8_t mp3dec_slen_mpeg1[16][2] = {
    {0u,0u}, {0u,1u}, {0u,2u}, {0u,3u},
    {3u,0u}, {1u,1u}, {1u,2u}, {1u,3u},
    {2u,1u}, {2u,2u}, {2u,3u}, {3u,1u},
    {3u,2u}, {3u,3u}, {4u,2u}, {4u,3u}
};

int mp3dec_sf_rate_idx(uint32_t sample_rate) {
    switch (sample_rate) {
    case 44100u: return 0;
    case 48000u: return 1;
    case 32000u: return 2;
    case 22050u: return 3;
    case 24000u: return 4;
    case 16000u: return 5;
    case 11025u: return 6;
    case 12000u: return 7;
    case  8000u: return 8;
    default:     return -1;
    }
}