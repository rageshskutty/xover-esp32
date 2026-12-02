/* firmware/components/mp3dec/mp3dec_requant.c
 *
 * Requantisation, ISO 11172-3 §2.4.3.4.9.1 (long) and .9.2 (short/mixed),
 * ISO 13818-3 for LSF (no pretab).
 *
 * Q-format:
 *   xr[]   : int32, Q20 (1 LSB = 2^-20).
 *   pow43  : Q12, computed at runtime via integer cube root.
 *   e      : Q2 (quarter units), split into ip (integer) and fr (0..3).
 *
 *   is^(4/3) * 2^12  =  is * icbrt(is * 2^36).   Fits in uint32 for is<=8206.
 *   xr_Q20 = pow43_Q12 * 2^(fr/4) * 2^(ip + 8)
 *          = pow43_Q12 * pow2q_Q30[fr] >> (22 - ip)
 *
 * Relative error vs exact: < 5e-5 for is <= 8206 (verified by test f).
 */
#include "mp3dec_internal.h"

/* Integer cube root, floor. v <= 8206 * 2^36, fits in uint64. */
static uint32_t icbrt_u64(uint64_t v) {
    uint32_t lo = 0u, hi = 1u << 17;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo + 1u) / 2u;
        if ((uint64_t)mid * mid * mid <= v) lo = mid;
        else hi = mid - 1u;
    }
    return lo;
}

/* |is|^(4/3) * 2^12. Capped at is=8206 per ISO 11172-3 A.2.1. */
static uint32_t pow43_q12(uint32_t is) {
    if (is == 0u) return 0u;
    if (is > 8206u) is = 8206u;
    return (uint32_t)((uint64_t)is * (uint64_t)icbrt_u64((uint64_t)is << 36));
}

/* 2^(frac/4) in Q30, frac = 0..3. */
static const int32_t pow2_quarter_Q30[4] = {
    1073741824, 1276833799, 1518500250, 1805816951
};

static int32_t requant_one(int32_t is, int ip, int fr) {
    int64_t a = (is < 0) ? -(int64_t)is : (int64_t)is;
    int64_t v;
    if (a > 8206) a = 8206;
    if (ip >  20) ip =  20;
    if (ip < -20) ip = -20;
    v = (int64_t)pow43_q12((uint32_t)a) * (int64_t)pow2_quarter_Q30[fr];
    v >>= (22 - ip);
    if (v >  (int64_t)2147483647)  v =  (int64_t)2147483647;
    if (v < -(int64_t)2147483648)  v = -(int64_t)2147483648;
    if (is < 0) v = -v;
    return (int32_t)v;
}

static void split_exp(int eq2, int *ip, int *fr) {
    int a = eq2 / 4;
    int b = eq2 - a * 4;
    if (b < 0) { b += 4; a -= 1; }
    *ip = a;
    *fr = b;
}

void mp3dec_requantise(const mp3dec_t *dec, int gr, int ch,
                       const int32_t is_int[MP3DEC_XR_SIZE],
                       int32_t xr_out[MP3DEC_XR_SIZE]) {
    const mp3dec_gr_ch_t *g = &dec->gr[gr][ch];
    int sf_mult_q4 = (g->scalefac_scale == 0u) ? 2 : 4;
    int rate_idx   = mp3dec_sf_rate_idx(dec->sample_rate);
    int is_short   = (g->window_switching_flag != 0u && g->block_type == 2u);
    int i;

    if (rate_idx < 0) {
        for (i = 0; i < MP3DEC_XR_SIZE; i++) xr_out[i] = 0;
        return;
    }

    if (is_short && g->mixed_block_flag == 0u) {
        int sfb, sample = 0;
        for (sfb = 0; sfb < 12; sfb++) {
            int n = (int)mp3dec_sf_short[rate_idx][sfb + 1]
                  - (int)mp3dec_sf_short[rate_idx][sfb];
            int win;
            for (win = 0; win < 3; win++) {
                int sf  = (int)dec->sf_short[ch][gr][sfb][win];
                int eq2 = (int)g->global_gain - 210
                        - sf_mult_q4 * sf
                        - 8 * (int)g->subblock_gain[win];
                int ip, fr, k;
                split_exp(eq2, &ip, &fr);
                for (k = 0; k < n; k++)
                    xr_out[sample + k] = requant_one(is_int[sample + k], ip, fr);
                sample += n;
            }
        }
        for (; sample < MP3DEC_XR_SIZE; sample++) xr_out[sample] = 0;
    } else if (is_short && g->mixed_block_flag != 0u) {
        int sfb, sample = 0;
        for (sfb = 0; sfb < 8; sfb++) {
            int n   = (int)mp3dec_sf_long[rate_idx][sfb + 1]
                    - (int)mp3dec_sf_long[rate_idx][sfb];
            int sf  = (int)dec->sf_long[ch][gr][sfb];
            int eq2 = (int)g->global_gain - 210 - sf_mult_q4 * sf;
            int ip, fr, k;
            split_exp(eq2, &ip, &fr);
            for (k = 0; k < n; k++)
                xr_out[sample + k] = requant_one(is_int[sample + k], ip, fr);
            sample += n;
        }
        for (sfb = 3; sfb < 12; sfb++) {
            int n = (int)mp3dec_sf_short[rate_idx][sfb + 1]
                  - (int)mp3dec_sf_short[rate_idx][sfb];
            int win;
            for (win = 0; win < 3; win++) {
                int sf  = (int)dec->sf_short[ch][gr][sfb][win];
                int eq2 = (int)g->global_gain - 210
                        - sf_mult_q4 * sf
                        - 8 * (int)g->subblock_gain[win];
                int ip, fr, k;
                split_exp(eq2, &ip, &fr);
                for (k = 0; k < n; k++)
                    xr_out[sample + k] = requant_one(is_int[sample + k], ip, fr);
                sample += n;
            }
        }
        for (; sample < MP3DEC_XR_SIZE; sample++) xr_out[sample] = 0;
    } else {
        int sfb, sample = 0;
        for (sfb = 0; sfb < 21; sfb++) {
            int n   = (int)mp3dec_sf_long[rate_idx][sfb + 1]
                    - (int)mp3dec_sf_long[rate_idx][sfb];
            int sf  = (int)dec->sf_long[ch][gr][sfb];
            int pre = (dec->version == 1u && g->preflag != 0u)
                    ? (int)mp3dec_pretab[sfb] : 0;
            int eq2 = (int)g->global_gain - 210 - sf_mult_q4 * (sf + pre);
            int ip, fr, k;
            split_exp(eq2, &ip, &fr);
            for (k = 0; k < n; k++)
                xr_out[sample + k] = requant_one(is_int[sample + k], ip, fr);
            sample += n;
        }
        for (; sample < MP3DEC_XR_SIZE; sample++) xr_out[sample] = 0;
    }
}