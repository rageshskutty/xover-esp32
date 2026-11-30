/* Host test for spike_pattern.c. Build: see docs/gate-spike-v4.md. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../main/spike_pattern.h"

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            printf("FAIL line %d: %s\n", __LINE__, #cond);                       \
            exit(1);                                                             \
        }                                                                        \
    } while (0)

#define N (SPK_RING_FRAMES * 3U)
static uint32_t g[N * SPK_SLOTS];

static void fresh(uint32_t lane, spk_check_t *c)
{
    spk_pattern_fill(lane, g, N);
    spk_check_init(c, lane);
}

static void test_clean(void)
{
    spk_check_t c;
    fresh(0U, &c);
    spk_check_feed(&c, g, N);
    CHECK(c.frames_good == N && c.frames_bad == 0U && c.gap_events == 0U);
    CHECK(c.lead_frames == 0U && c.first_seq == 0U && c.relock_events == 0U);
}

static void test_lane_mismatch(void)
{
    spk_check_t c;
    fresh(0U, &c);
    spk_check_init(&c, 1U); /* lane 0 data checked as lane 1 */
    spk_check_feed(&c, g, 20U);
    CHECK(c.frames_good == 0U && c.lead_frames == 20U);
}

static void test_bit_flip(void)
{
    spk_check_t c;
    fresh(0U, &c);
    g[100U * SPK_SLOTS + 2U] ^= 0x00010000U;
    spk_check_feed(&c, g, N);
    CHECK(c.frames_bad == 1U && c.bit_errors == 1U);
    CHECK(c.gap_events == 0U && c.frames_good == N - 1U);
}

static void test_drop_and_repeat(void)
{
    spk_check_t c;
    fresh(0U, &c);
    memmove(&g[50U * SPK_SLOTS], &g[51U * SPK_SLOTS], (N - 51U) * SPK_SLOTS * sizeof g[0]);
    spk_check_feed(&c, g, N - 1U);
    CHECK(c.gap_events == 1U && c.gap_frames == 1);

    fresh(0U, &c);
    memmove(&g[51U * SPK_SLOTS], &g[50U * SPK_SLOTS], (N - 51U) * SPK_SLOTS * sizeof g[0]);
    spk_check_feed(&c, g, N);
    CHECK(c.gap_events == 1U && c.gap_frames == -1);
}

static void test_lead_zeros(void)
{
    spk_check_t c;
    fresh(0U, &c);
    static uint32_t z[10U * SPK_SLOTS];
    memset(z, 0, sizeof z);
    spk_check_feed(&c, z, 10U);
    spk_check_feed(&c, &g[7U * SPK_SLOTS], 20U); /* first good frame has SEQ 7 */
    CHECK(c.lead_frames == 10U && c.zero_frames == 10U && c.first_seq == 7U);
    CHECK(c.frames_good == 20U && c.gap_events == 0U);
}

static void test_wrap(void)
{
    spk_check_t c;
    fresh(1U, &c);
    spk_check_feed(&c, &g[(SPK_RING_FRAMES - 3U) * SPK_SLOTS], 10U);
    CHECK(c.frames_good == 10U && c.gap_events == 0U);
}

static void shift_frame(uint32_t *f, int left)
{
    uint32_t o[SPK_SLOTS];
    for (size_t i = 0; i < SPK_SLOTS; i++) {
        if (left) {
            o[i] = (f[i] << 1) | (i + 1U < SPK_SLOTS ? f[i + 1U] >> 31 : 0U);
        } else {
            o[i] = (f[i] >> 1) | (i > 0U ? f[i - 1U] << 31 : 0U);
        }
    }
    memcpy(f, o, sizeof o);
}

static void test_slew_and_slot(void)
{
    spk_check_t c;
    fresh(0U, &c);
    shift_frame(&g[200U * SPK_SLOTS], 1);
    shift_frame(&g[300U * SPK_SLOTS], 0);
    spk_check_feed(&c, g, N);
    CHECK(c.frames_bad == 2U && c.bit_slew_events == 2U);

    fresh(0U, &c);
    uint32_t t = g[400U * SPK_SLOTS];
    for (size_t i = 0; i + 1U < SPK_SLOTS; i++) {
        g[400U * SPK_SLOTS + i] = g[400U * SPK_SLOTS + i + 1U];
    }
    g[400U * SPK_SLOTS + SPK_SLOTS - 1U] = t;
    spk_check_feed(&c, g, N);
    CHECK(c.frames_bad == 1U && c.slot_slip_events == 1U);
}

static void test_relock(void)
{
    spk_check_t c;
    fresh(0U, &c);
    for (size_t f = 500U; f < 500U + SPK_RELOCK_BAD_RUN + 2U; f++) {
        g[f * SPK_SLOTS + 3U] = 0xDEADBEEFU;
    }
    spk_check_feed(&c, g, N);
    CHECK(c.relock_events == 1U && c.max_bad_run == SPK_RELOCK_BAD_RUN);
    CHECK(c.frames_unlocked == 2U && c.locked);
}

int main(void)
{
    test_clean();
    test_lane_mismatch();
    test_bit_flip();
    test_drop_and_repeat();
    test_lead_zeros();
    test_wrap();
    test_slew_and_slot();
    test_relock();
    printf("PASS: 8 host tests\n");
    return 0;
}
