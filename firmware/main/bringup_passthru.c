#include "bringup_passthru.h"

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define PASSTHRU_LANE0_CHANNELS 4U
#define PASSTHRU_LANE1_CHANNELS 2U
#define PASSTHRU_S24_MAX 8388607
#define PASSTHRU_S24_MIN (-8388608)
#define PASSTHRU_S24_TO_S32 256.0f /* 24-bit sample to the 32-bit TDM word */
#define PASSTHRU_GAIN_MARGIN 0.9999f /* absorbs float rounding so the peak stays at or below the cap */
#define PASSTHRU_BASE_10 10.0f
#define PASSTHRU_DB_SCALE 20.0f

static void passthru_zero(bringup_passthru_block_t *b)
{
    (void)memset(b->lane0, 0, sizeof b->lane0);
    (void)memset(b->lane1, 0, sizeof b->lane1);
}

static int32_t passthru_clamp24(int32_t x)
{
    if (x > PASSTHRU_S24_MAX) {
        return PASSTHRU_S24_MAX;
    }
    if (x < PASSTHRU_S24_MIN) {
        return PASSTHRU_S24_MIN;
    }
    return x;
}

int bringup_passthru_init(bringup_passthru_state_t *st, float cap_dbfs)
{
    if (st == NULL) {
        return -1;
    }
    (void)memset(st, 0, sizeof *st);
    if (!isfinite(cap_dbfs) || cap_dbfs < BRINGUP_PASSTHRU_MIN_DBFS) {
        return -1;
    }
    const float eff = (cap_dbfs < BRINGUP_PASSTHRU_MAX_DBFS) ? cap_dbfs : BRINGUP_PASSTHRU_MAX_DBFS;
    st->gain = powf(PASSTHRU_BASE_10, eff / PASSTHRU_DB_SCALE) * PASSTHRU_S24_TO_S32 * PASSTHRU_GAIN_MARGIN;
    return 0;
}

int bringup_passthru_block(bringup_passthru_state_t *st, bringup_passthru_block_t *b,
                           const audiosrc_frame_t *in, size_t n, size_t n_read)
{
    if (b == NULL) {
        return -1;
    }
    passthru_zero(b);
    if (st == NULL || in == NULL || n == 0U || n > BRINGUP_PASSTHRU_FRAMES || n_read > n) {
        return -1;
    }

    if (n_read < n) {
        st->underruns++;
    }

    for (size_t i = 0U; i < n; i++) {
        if (i < n_read) {
            st->last_l = passthru_clamp24(in[i].left);
            st->last_r = passthru_clamp24(in[i].right);
        }
        const float g = st->gain * (float)st->pos / (float)BRINGUP_PASSTHRU_RAMP_FRAMES;
        const int32_t l = (int32_t)lrintf((float)st->last_l * g);
        const int32_t r = (int32_t)lrintf((float)st->last_r * g);
        for (size_t c = 0U; c < BRINGUP_PASSTHRU_CHANNELS; c += 2U) {
            b->ch[c][i] = l;
            b->ch[c + 1U][i] = r;
        }

        if (i < n_read) {
            if (st->pos < BRINGUP_PASSTHRU_RAMP_FRAMES) {
                st->pos++;
            }
        } else if (st->pos > BRINGUP_PASSTHRU_DOWN_STEP) {
            st->pos -= BRINGUP_PASSTHRU_DOWN_STEP;
        } else {
            st->pos = 0U;
        }
    }

    const int32_t *const lane0_src[PASSTHRU_LANE0_CHANNELS] = {
        b->ch[0], b->ch[1], b->ch[2], b->ch[3]
    };
    const int32_t *const lane1_src[PASSTHRU_LANE1_CHANNELS] = {
        b->ch[4], b->ch[5]
    };
    if (tdm_pack_4slot(lane0_src, PASSTHRU_LANE0_CHANNELS, n,
                       b->lane0, sizeof b->lane0 / sizeof b->lane0[0]) != 0 ||
        tdm_pack_2slot(lane1_src, PASSTHRU_LANE1_CHANNELS, n,
                       b->lane1, sizeof b->lane1 / sizeof b->lane1[0]) != 0) {
        passthru_zero(b);
        return -1;
    }
    return 0;
}
