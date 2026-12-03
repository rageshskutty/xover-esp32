/* V1-31 LOOPBACK-DSP: tone generator (pure C). */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "audiosrc_tone.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

#define N_FRAMES 48000U
#define START_OFFSET 48U
#define PEAK_AT_M30 265271L

static audiosrc_frame_t g_a[N_FRAMES];
static audiosrc_frame_t g_b[N_FRAMES];

int main(void)
{
    CHECK(audiosrc_tone_fill(NULL, 5U, 1000U, -30.0f, 0U) == -1);
    CHECK(audiosrc_tone_fill(g_a, 5U, 1000U, -29.9f, 0U) == -1);
    CHECK(audiosrc_tone_fill(g_a, 5U, 20001U, -30.0f, 0U) == -1);
    CHECK(audiosrc_tone_fill(g_a, 5U, 1000U, -120.5f, 0U) == -1);
    CHECK(audiosrc_tone_fill(g_a, 5U, 1000U, NAN, 0U) == -1);
    CHECK(audiosrc_tone_fill(NULL, 0U, 1000U, -30.0f, 0U) == 0);

    for (size_t i = 0U; i < 5U; i++) {
        g_a[i].left = 7;
        g_a[i].right = 7;
    }
    CHECK(audiosrc_tone_fill(g_a, 5U, 20001U, -30.0f, 0U) == -1);
    CHECK(g_a[0].left == 7 && g_a[4].right == 7);

    CHECK(audiosrc_tone_fill(g_a, 100U, 0U, -30.0f, 0U) == 0);
    for (size_t i = 0U; i < 100U; i++) {
        CHECK(g_a[i].left == 0 && g_a[i].right == 0);
    }

    CHECK(audiosrc_tone_fill(g_a, N_FRAMES, 1000U, -30.0f, 0U) == 0);
    int32_t max_abs = 0;
    for (size_t i = 0U; i < N_FRAMES; i++) {
        CHECK(g_a[i].left == g_a[i].right);
        const int32_t a = (g_a[i].left < 0) ? -g_a[i].left : g_a[i].left;
        if (a > max_abs) {
            max_abs = a;
        }
    }
    CHECK(labs((long)max_abs - PEAK_AT_M30) <= 1L);
    CHECK(PEAK_AT_M30 == lrintf(powf(10.0f, -1.5f) * 8388607.0f));

    CHECK(audiosrc_tone_fill(g_b, N_FRAMES - START_OFFSET, 1000U, -30.0f, START_OFFSET) == 0);
    for (size_t i = 0U; i < N_FRAMES - START_OFFSET; i++) {
        CHECK(g_b[i].left == g_a[i + START_OFFSET].left);
        CHECK(g_b[i].right == g_a[i + START_OFFSET].right);
    }
    printf("PASS: test_audiosrc_tone (peak %ld)\n", (long)max_abs);
    return 0;
}
