/* V1-26 RESP-API: JSON magnitude response of one output. Core 0 only (double precision, snprintf). */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "dspprot_static.h"
#include "xocfg_resp.h"

/* Appends formatted text at out[*pos]; false when it would not fit (cap includes the NUL). */
static bool append_num(char *out, size_t cap, size_t *pos, const char *fmt, double v, char sep)
{
    char tmp[32];
    const int n = snprintf(tmp, sizeof tmp, fmt, v);
    if (n <= 0 || (size_t)n >= sizeof tmp || *pos + (size_t)n + 2U > cap) {
        return false;
    }
    (void)memcpy(&out[*pos], tmp, (size_t)n);
    *pos += (size_t)n;
    out[*pos] = sep;
    *pos += 1U;
    out[*pos] = '\0';
    return true;
}

/* Appends the grid (want_db false) or the output's bound in dB (want_db true), chunk by chunk, so no
 * 983-point array sits on the stack (V2-08d). The last value is followed by ']'. */
static bool append_grid(const xocfg_candidate_t *cand, size_t index, bool want_db, char *out,
                        size_t cap, size_t *pos)
{
    double f[DSPPROT_STATIC_CHUNK];
    double db[DSPPROT_STATIC_CHUNK];
    for (uint32_t k0 = 0U; k0 < DSPPROT_STATIC_GRID_POINTS; k0 += DSPPROT_STATIC_CHUNK) {
        const uint32_t left = DSPPROT_STATIC_GRID_POINTS - k0;
        const uint32_t n = (left < DSPPROT_STATIC_CHUNK) ? left : DSPPROT_STATIC_CHUNK;
        for (uint32_t j = 0U; j < n; j++) {
            f[j] = dspprot_static_grid_hz(k0 + j);
        }
        if (want_db && dspprot_static_bound_db(&cand->chain, index, f, n, db) != DSPPROT_STATIC_OK) {
            return false;
        }
        for (uint32_t j = 0U; j < n; j++) {
            const char sep = (k0 + j + 1U < DSPPROT_STATIC_GRID_POINTS) ? ',' : ']';
            if (!append_num(out, cap, pos, want_db ? "%.3f" : "%.6g", want_db ? db[j] : f[j], sep)) {
                return false;
            }
        }
    }
    return true;
}

static bool find_output(const xocfg_candidate_t *cand, const char *id, size_t *index)
{
    for (size_t o = 0U; o < cand->chain.n_outputs; ++o) {
        const uint8_t slot = cand->chain.out[o].slot;
        if (slot < DSPCHAIN_NUM_SLOTS && (cand->slot_mask & (UINT32_C(1) << slot)) != 0U &&
            strcmp(cand->id[slot], id) == 0) {
            *index = o;
            return true;
        }
    }
    return false;
}

size_t xocfg_response_json(const xocfg_candidate_t *cand, const char *id, char *out, size_t cap)
{
    if (cand == NULL || id == NULL || out == NULL || cap == 0U || strlen(id) > PROT_ID_MAX) {
        return 0U;
    }
    size_t index = 0U;
    if (!find_output(cand, id, &index)) {
        return 0U;
    }
    out[0] = '\0';
    size_t pos = 0U;
    const int head = snprintf(out, cap, "{\"id\":\"%s\",\"f_hz\":[", id);
    if (head <= 0 || (size_t)head >= cap) {
        out[0] = '\0';
        return 0U;
    }
    pos = (size_t)head;
    if (!append_grid(cand, index, false, out, cap, &pos) || pos + 8U > cap) {
        out[0] = '\0';
        return 0U;
    }
    (void)memcpy(&out[pos], ",\"db\":[", 7U);
    pos += 7U;
    out[pos] = '\0';
    if (!append_grid(cand, index, true, out, cap, &pos) || pos + 2U > cap) {
        out[0] = '\0';
        return 0U;
    }
    out[pos] = '}';
    pos += 1U;
    out[pos] = '\0';
    return pos;
}
