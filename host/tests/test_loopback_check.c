#include "loopback_check.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

#define MAX_WORDS 64U
#define LANE0_SLOTS 4U
#define LANE1_SLOTS 2U
#define S3_CAP_LIMIT 67000000
#define PATTERN_FRAME_STEP 0x1000U

/* Append `count` frames starting at frame `first` (22-bit wrap) of a lane to buf. */
static size_t append_frames(int32_t *buf, size_t n, uint32_t first_slot, uint32_t slots, uint32_t first,
                            uint32_t count)
{
    for (uint32_t i = 0U; i < count; i++) {
        for (uint32_t s = 0U; s < slots; s++) {
            buf[n++] = lb_pattern(first_slot + s, (first + i) & LB_FRAME_MASK);
        }
    }
    return n;
}

static int test_pattern(void)
{
    int32_t largest = 0;
    CHECK(lb_pattern(0U, 0U) == 4194304);
    CHECK(lb_pattern(5U, 0x3FFFFFU) == 29360127);
    CHECK(lb_pattern(0U, 0x400000U) == 4194304);
    for (uint32_t s = 0U; s < 6U; s++) {
        for (uint32_t f = 0U; f <= LB_FRAME_MASK; f += PATTERN_FRAME_STEP) {
            const int32_t v = lb_pattern(s, f);
            if (v > largest) {
                largest = v;
            }
        }
        const int32_t last = lb_pattern(s, LB_FRAME_MASK);
        if (last > largest) {
            largest = last;
        }
    }
    CHECK(largest == 29360127);
    CHECK(largest < S3_CAP_LIMIT);
    return 0;
}

static int test_sync_zero_prefix(void)
{
    int32_t w[MAX_WORDS] = {0, 0, 0};
    lb_check_t c;
    size_t n = 3U;
    n = append_frames(w, n, 0U, LANE0_SLOTS, 10U, 4U);
    CHECK(n == 19U);
    lb_check_init(&c, 0U, LANE0_SLOTS);
    lb_check_words(&c, w, n);
    CHECK(c.synced);
    CHECK(c.frames == 4U);
    CHECK(c.bad == 0U);
    CHECK(c.gaps == 0U);
    CHECK(c.skipped == 3U);
    CHECK(c.words == 16U);
    CHECK(c.first_bad_index == UINT32_MAX);
    return 0;
}

static int test_sync_mid_frame(void)
{
    int32_t w[MAX_WORDS];
    lb_check_t c;
    size_t n = 0U;
    w[n++] = lb_pattern(2U, 9U);
    w[n++] = lb_pattern(3U, 9U);
    n = append_frames(w, n, 0U, LANE0_SLOTS, 10U, 2U);
    lb_check_init(&c, 0U, LANE0_SLOTS);
    lb_check_words(&c, w, n);
    CHECK(c.skipped == 2U);
    CHECK(c.frames == 2U);
    CHECK(c.bad == 0U);
    return 0;
}

static int test_gap(void)
{
    int32_t w[MAX_WORDS];
    lb_check_t c;
    size_t n = 0U;
    n = append_frames(w, n, 0U, LANE0_SLOTS, 10U, 2U);
    n = append_frames(w, n, 0U, LANE0_SLOTS, 13U, 1U);
    lb_check_init(&c, 0U, LANE0_SLOTS);
    lb_check_words(&c, w, n);
    CHECK(c.gaps == 1U);
    CHECK(c.bad == 0U);
    CHECK(c.frames == 3U);
    return 0;
}

static int test_bad_word(void)
{
    int32_t w[MAX_WORDS];
    lb_check_t c;
    const size_t n = append_frames(w, 0U, 0U, LANE0_SLOTS, 10U, 3U);
    w[5] ^= 1;
    lb_check_init(&c, 0U, LANE0_SLOTS);
    lb_check_words(&c, w, n);
    CHECK(c.bad == 1U);
    CHECK(c.first_bad_index == 5U);
    CHECK(c.first_bad_got == (lb_pattern(1U, 11U) ^ 1));
    CHECK(c.first_bad_want == lb_pattern(1U, 11U));
    return 0;
}

static int test_lane1_wrap_and_split(void)
{
    static const uint32_t frames[4] = {0x3FFFFEU, 0x3FFFFFU, 0U, 1U};
    int32_t w[MAX_WORDS];
    lb_check_t a;
    lb_check_t b;
    size_t n = 0U;
    for (uint32_t i = 0U; i < 4U; i++) {
        n = append_frames(w, n, 4U, LANE1_SLOTS, frames[i], 1U);
    }
    CHECK(n == 8U);
    lb_check_init(&a, 4U, LANE1_SLOTS);
    lb_check_words(&a, w, n);
    CHECK(a.gaps == 0U);
    CHECK(a.frames == 4U);
    CHECK(a.bad == 0U);

    lb_check_init(&b, 4U, LANE1_SLOTS);
    for (size_t i = 0U; i < n; i++) {
        lb_check_words(&b, &w[i], 1U);
    }
    CHECK(memcmp(&a, &b, sizeof a) == 0);
    return 0;
}

int main(void)
{
    if (test_pattern() != 0 || test_sync_zero_prefix() != 0 || test_sync_mid_frame() != 0 || test_gap() != 0 ||
        test_bad_word() != 0 || test_lane1_wrap_and_split() != 0) {
        return 1;
    }
    puts("PASS: loopback checker");
    return 0;
}
