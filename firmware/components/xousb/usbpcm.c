/* V2-10a USB speaker sample helpers (ADR 0031). Pure C, host-tested (test_usbpcm). */
#include "usbpcm.h"

#include <math.h>

#define S24_SIGN_BIT   0x00800000UL
#define S24_RANGE      0x01000000L
#define DB_PER_20      20.0

size_t usbpcm_unpack_s24le(const uint8_t *src, size_t n_frames, int32_t *lr)
{
    if (src == NULL || lr == NULL) {
        return 0U;
    }
    const size_t n = n_frames * USBPCM_CHANNELS;
    for (size_t i = 0U; i < n; ++i) {
        const uint8_t *p = &src[i * USBPCM_BYTES_PER_SAMPLE];
        const uint32_t u = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16);
        int32_t v = (int32_t)u;
        if ((u & S24_SIGN_BIT) != 0U) {
            v -= (int32_t)S24_RANGE;
        }
        lr[i] = v;
    }
    return n_frames;
}

void usbpcm_gate_reset(usbpcm_gate_t *g)
{
    if (g != NULL) {
        g->primed = false;
    }
}

static size_t min_sz(size_t a, size_t b)
{
    return (a < b) ? a : b;
}

size_t usbpcm_gate_plan(usbpcm_gate_t *g, size_t avail, size_t want, size_t level, size_t *drop)
{
    if (drop != NULL) {
        *drop = 0U;
    }
    if (g == NULL || drop == NULL || level == 0U) {
        return 0U;
    }
    if (!g->primed) {
        if (avail < level) {
            return 0U;
        }
        g->primed = true;
        *drop = avail - level;
        return min_sz(want, level);
    }
    if (avail < want) {
        g->primed = false;
        return avail;
    }
    return want;
}

void usbpcm_gain_init(usbpcm_gain_t *g)
{
    if (g != NULL) {
        g->cur = 1.0f;
        g->target = 1.0f;
        g->step = 0.0f;
        g->left = 0U;
    }
}

void usbpcm_gain_set(usbpcm_gain_t *g, float target)
{
    if (g == NULL) {
        return;
    }
    if (!(target > 0.0f)) {          /* also catches NaN */
        target = 0.0f;
    } else if (target > 1.0f) {
        target = 1.0f;
    }
    if (target == g->target) {
        return;
    }
    g->target = target;
    g->step = (target - g->cur) / (float)USBPCM_RAMP_FRAMES;
    g->left = USBPCM_RAMP_FRAMES;
}

void usbpcm_gain_apply(usbpcm_gain_t *g, int32_t *lr, size_t n_frames)
{
    if (g == NULL || lr == NULL) {
        return;
    }
    for (size_t i = 0U; i < n_frames; ++i) {
        if (g->left > 0U) {
            g->left--;
            g->cur = (g->left == 0U) ? g->target : (g->cur + g->step);
        }
        lr[2U * i] = (int32_t)((float)lr[2U * i] * g->cur);
        lr[(2U * i) + 1U] = (int32_t)((float)lr[(2U * i) + 1U] * g->cur);
    }
}

int16_t usbpcm_vol_clamp(int16_t db256)
{
    int32_t v = db256;
    const int32_t lo = USBPCM_VOL_MIN_DB * USBPCM_VOL_RES_DB256;
    const int32_t hi = USBPCM_VOL_MAX_DB * USBPCM_VOL_RES_DB256;
    if (v < lo) {
        v = lo;
    } else if (v > hi) {
        v = hi;
    }
    /* round to the nearest whole dB; a tie goes to the quieter side */
    const int32_t half = USBPCM_VOL_RES_DB256 / 2;
    v = ((v - half) / USBPCM_VOL_RES_DB256) * USBPCM_VOL_RES_DB256;
    if (v < lo) {
        v = lo;
    }
    return (int16_t)v;
}

float usbpcm_vol_lin(int16_t db256, bool mute)
{
    if (mute) {
        return 0.0f;
    }
    const double db = (double)usbpcm_vol_clamp(db256) / (double)USBPCM_VOL_RES_DB256;
    return (float)pow(10.0, db / DB_PER_20);
}
