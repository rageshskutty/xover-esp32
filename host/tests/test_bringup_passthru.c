#include "bringup_passthru.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

#define N BRINGUP_PASSTHRU_FRAMES
#define FULL_POS 8388607
#define FULL_NEG (-8388608)
#define CAP_DBFS (-30.0f)
#define MID_L 1000000
#define MID_R 500000
#define SCALE24 8388608.0

static bringup_passthru_state_t st;
static bringup_passthru_block_t blk;
static audiosrc_frame_t in[N];

static void fill(int32_t l, int32_t r)
{
    for (size_t i = 0U; i < N; i++) { in[i].left = l; in[i].right = r; }
}

static int settle(void)
{
    for (uint32_t f = 0U; f < BRINGUP_PASSTHRU_RAMP_FRAMES; f += N) {
        fill(MID_L, MID_R);
        if (bringup_passthru_block(&st, &blk, in, N, N) != 0) return 0;
    }
    return 1;
}

int main(void)
{
    const double cap_lin = pow(10.0, -30.0 / 20.0) * 2147483648.0;
    const double up_step = cap_lin / (double)BRINGUP_PASSTHRU_RAMP_FRAMES * (double)MID_L / SCALE24 + 2.0;
    const double down_step = up_step * (double)BRINGUP_PASSTHRU_DOWN_STEP;

    CHECK(bringup_passthru_init(&st, CAP_DBFS) == 0);
    CHECK(bringup_passthru_init(NULL, CAP_DBFS) == -1);
    CHECK(bringup_passthru_init(&st, NAN) == -1);

    /* full scale never exceeds the cap; first 960 frames rise from 0 monotonically */
    CHECK(bringup_passthru_init(&st, CAP_DBFS) == 0);
    int32_t prev = 0;
    double maxabs = 0.0;
    for (uint32_t f = 0U; f < 2U * BRINGUP_PASSTHRU_RAMP_FRAMES; f += N) {
        fill(FULL_POS, FULL_NEG);
        CHECK(bringup_passthru_block(&st, &blk, in, N, N) == 0);
        for (size_t i = 0U; i < N; i++) {
            const int32_t l = blk.lane0[4U * i];
            const int32_t r = blk.lane0[4U * i + 1U];
            CHECK(fabs((double)l) <= cap_lin && fabs((double)r) <= cap_lin);
            if (fabs((double)l) > maxabs) maxabs = fabs((double)l);
            if (f + i == 0U) CHECK(l == 0 && r == 0);
            if (f + i < BRINGUP_PASSTHRU_RAMP_FRAMES) {
                CHECK(l >= prev);
                prev = l;
            }
        }
    }
    CHECK(prev > 0);
    CHECK(maxabs > 0.99 * cap_lin);
    CHECK(st.underruns == 0U);

    /* channel mapping: L to slots 0/2/4, R to slots 1/3/5 */
    CHECK(bringup_passthru_init(&st, CAP_DBFS) == 0);
    CHECK(settle());
    fill(MID_L, MID_R);
    CHECK(bringup_passthru_block(&st, &blk, in, N, N) == 0);
    for (size_t i = 0U; i < N; i++) {
        CHECK(blk.lane0[4U * i] == blk.lane0[4U * i + 2U]);
        CHECK(blk.lane0[4U * i] == blk.lane1[2U * i]);
        CHECK(blk.lane0[4U * i + 1U] == blk.lane0[4U * i + 3U]);
        CHECK(blk.lane0[4U * i + 1U] == blk.lane1[2U * i + 1U]);
        CHECK(blk.lane0[4U * i] > 0 && blk.lane0[4U * i + 1U] > 0);
        CHECK(blk.lane0[4U * i] > blk.lane0[4U * i + 1U]);
    }
    const int32_t settled_l = blk.lane0[0];

    /* underrun: ramp to 0 over about 240 frames, no step above one down-increment */
    int32_t last = settled_l;
    uint32_t zero_at = 0U;
    uint32_t frames = 0U;
    for (int b = 0; b < 6; b++) {
        fill(0, 0);
        CHECK(bringup_passthru_block(&st, &blk, in, N, 0U) == 0);
        for (size_t i = 0U; i < N; i++) {
            const int32_t l = blk.lane0[4U * i];
            CHECK(fabs((double)(l - last)) <= down_step);
            CHECK(l <= last);
            last = l;
            frames++;
            if (l == 0 && zero_at == 0U) zero_at = frames;
        }
    }
    CHECK(st.underruns == 6U);
    CHECK(zero_at >= 240U - 1U);
    CHECK(zero_at <= 240U + 4U);
    CHECK(last == 0);

    /* recovery: 960-frame ramp up, monotonic, no step above one up-increment */
    last = 0;
    frames = 0U;
    for (uint32_t f = 0U; f < BRINGUP_PASSTHRU_RAMP_FRAMES; f += N) {
        fill(MID_L, MID_R);
        CHECK(bringup_passthru_block(&st, &blk, in, N, N) == 0);
        for (size_t i = 0U; i < N; i++) {
            const int32_t l = blk.lane0[4U * i];
            CHECK(l >= last);
            CHECK(fabs((double)(l - last)) <= up_step);
            last = l;
            frames++;
        }
    }
    CHECK(frames == BRINGUP_PASSTHRU_RAMP_FRAMES);
    fill(MID_L, MID_R);
    CHECK(bringup_passthru_block(&st, &blk, in, N, N) == 0);
    CHECK(blk.lane0[0] == settled_l);

    /* partial underrun pads with the last received frame, then ramps down */
    CHECK(bringup_passthru_init(&st, CAP_DBFS) == 0);
    CHECK(settle());
    fill(2 * MID_L, 2 * MID_R);
    CHECK(bringup_passthru_block(&st, &blk, in, N, 10U) == 0);
    CHECK(st.underruns == 1U);
    CHECK(blk.lane0[4U * 20U] > 0);
    CHECK(blk.lane0[4U * 20U] < blk.lane0[4U * 9U]);
    CHECK(blk.lane0[4U * 20U] > blk.lane0[4U * 21U]);

    /* errors zero the outputs */
    memset(&blk, 0x55, sizeof blk);
    CHECK(bringup_passthru_block(&st, &blk, in, 0U, 0U) == -1);
    for (size_t i = 0U; i < sizeof blk.lane0 / sizeof blk.lane0[0]; i++) CHECK(blk.lane0[i] == 0);
    for (size_t i = 0U; i < sizeof blk.lane1 / sizeof blk.lane1[0]; i++) CHECK(blk.lane1[i] == 0);
    memset(&blk, 0x55, sizeof blk);
    CHECK(bringup_passthru_block(&st, &blk, NULL, N, N) == -1);
    CHECK(blk.lane0[0] == 0 && blk.lane1[0] == 0);
    memset(&blk, 0x55, sizeof blk);
    CHECK(bringup_passthru_block(NULL, &blk, in, N, N) == -1);
    CHECK(blk.lane0[0] == 0 && blk.lane1[0] == 0);
    CHECK(bringup_passthru_block(&st, NULL, in, N, N) == -1);
    memset(&blk, 0x55, sizeof blk);
    CHECK(bringup_passthru_block(&st, &blk, in, N, N + 1U) == -1);
    CHECK(blk.lane0[0] == 0);
    memset(&blk, 0x55, sizeof blk);
    CHECK(bringup_passthru_block(&st, &blk, in, N + 1U, 0U) == -1);
    CHECK(blk.lane0[0] == 0);

    /* a cap above -30 dBFS is clamped to -30 dBFS */
    CHECK(bringup_passthru_init(&st, 0.0f) == 0);
    for (uint32_t f = 0U; f <= BRINGUP_PASSTHRU_RAMP_FRAMES; f += N) {
        fill(FULL_POS, FULL_POS);
        CHECK(bringup_passthru_block(&st, &blk, in, N, N) == 0);
    }
    CHECK(fabs((double)blk.lane0[0]) <= cap_lin);
    CHECK(fabs((double)blk.lane0[0]) > 0.99 * cap_lin);

    /* a lower cap is honoured */
    CHECK(bringup_passthru_init(&st, -60.0f) == 0);
    for (uint32_t f = 0U; f <= BRINGUP_PASSTHRU_RAMP_FRAMES; f += N) {
        fill(FULL_POS, FULL_POS);
        CHECK(bringup_passthru_block(&st, &blk, in, N, N) == 0);
    }
    CHECK(fabs((double)blk.lane0[0]) <= 2147483648.0 * 0.001);

    printf("test_bringup_passthru OK\n");
    return 0;
}
