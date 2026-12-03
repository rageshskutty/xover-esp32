#include "loopback_dsp_meter.h"

#include <math.h>
#include <string.h>

#define LBDSP_FS_REF 2147483648.0
#define LBDSP_SILENCE_DB (-200.0)
#define LBDSP_DB_PER_DECADE 20.0
#define LBDSP_PCT_LOW 1
#define LBDSP_PCT_HIGH 99
#define LBDSP_PCT 100

void lbdsp_meter_reset(lbdsp_meter_t *m)
{
    if (m != NULL) {
        (void)memset(m, 0, sizeof(*m));
    }
}

void lbdsp_meter_add(lbdsp_meter_t *m, uint32_t lane, const int32_t *words, size_t n_frames)
{
    if (m == NULL || words == NULL || lane > 1U) {
        return;
    }
    const uint32_t stride = (lane == 0U) ? LBDSP_LANE0_SLOTS : LBDSP_LANE1_SLOTS;
    const uint32_t base = (lane == 0U) ? 0U : LBDSP_LANE0_SLOTS;
    for (size_t i = 0U; i < n_frames; i++) {
        for (uint32_t s = 0U; s < stride; s++) {
            const int32_t w = words[(i * stride) + s];
            const double d = (double)w;
            m->sumsq[base + s] += d * d;
            const int64_t a = (w < 0) ? -(int64_t)w : (int64_t)w;
            const int32_t pk = (a > (int64_t)INT32_MAX) ? INT32_MAX : (int32_t)a;
            if (pk > m->peak[base + s]) {
                m->peak[base + s] = pk;
            }
        }
    }
    m->frames += (uint32_t)n_frames;
}

double lbdsp_meter_level_db(const lbdsp_meter_t *m, uint32_t slot)
{
    if (m == NULL || slot >= LBDSP_SLOTS || m->frames == 0U || m->sumsq[slot] <= 0.0) {
        return LBDSP_SILENCE_DB;
    }
    const double rms = sqrt(2.0 * m->sumsq[slot] / (double)m->frames);
    return LBDSP_DB_PER_DECADE * log10(rms / LBDSP_FS_REF);
}

static bool at_or_above(int32_t peak, int32_t steady, int32_t pct)
{
    return (int64_t)peak * LBDSP_PCT >= (int64_t)steady * pct;
}

int32_t lbdsp_ramp_ms(const int32_t *win_peak, size_t n_win, int32_t steady, bool up)
{
    if (win_peak == NULL || n_win == 0U || steady <= 0) {
        return -1;
    }
    if (up) {
        size_t s = 0U;
        while (s < n_win && !((int64_t)win_peak[s] * LBDSP_PCT > (int64_t)steady * LBDSP_PCT_LOW)) {
            s++;
        }
        if (s == 0U || s >= n_win) {
            return -1;
        }
        size_t e = s;
        while (e < n_win && !at_or_above(win_peak[e], steady, LBDSP_PCT_HIGH)) {
            e++;
        }
        return (e < n_win) ? (int32_t)(e - s) : -1;
    }
    size_t last = n_win;
    for (size_t w = 0U; w < n_win; w++) {
        if (at_or_above(win_peak[w], steady, LBDSP_PCT_HIGH)) {
            last = w;
        }
    }
    if (last == n_win) {
        return -1;
    }
    for (size_t w = last + 1U; w < n_win; w++) {
        if ((int64_t)win_peak[w] * LBDSP_PCT < (int64_t)steady * LBDSP_PCT_LOW) {
            return (int32_t)(w - last);
        }
    }
    return -1;
}
