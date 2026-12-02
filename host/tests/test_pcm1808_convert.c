/*
 * T42 host test: pure PCM1808 slot -> int32_t conversion.
 * No ESP-IDF headers. Built with -Wall -Wextra -Wconversion -Werror.
 */
#include "pcm1808_convert.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

static int s_failures = 0;

static void expect(int32_t raw_slot, int32_t want)
{
    int32_t got = pcm1808_slot_to_s32(raw_slot);
    if (got != want) {
        (void)fprintf(stderr,
                      "FAIL: pcm1808_slot_to_s32(0x%08lX) -> %ld, want %ld\n",
                      (unsigned long)(uint32_t)raw_slot,
                      (long)got, (long)want);
        s_failures++;
    }
}

int main(void)
{
    /* Required vectors (T42 section 6). */
    expect((int32_t)0x00000000u,   0);
    expect((int32_t)0x00000100u,   1);
    expect((int32_t)0x0000FF00u,   255);
    expect((int32_t)0x7FFFFF00u,   8388607);
    expect((int32_t)0x80000000u,   -8388608);
    expect((int32_t)0xFFFF0000u,   -256);
    expect((int32_t)0xFFFFFF00u,   -1);

    /* Padding bits must be discarded. */
    expect((int32_t)0x000000FFu,   0);
    expect((int32_t)0x000001FFu,   1);
    expect((int32_t)0x7FFFFFABu,   8388607);
    expect((int32_t)0x800000CDu,   -8388608);
    expect((int32_t)0xFFFFFFEFu,   -1);

    /* Intermediate positive/negative. */
    expect((int32_t)0x00400000u,   16384);   /* 0x00400000 >> 8 = 0x004000 */
    expect((int32_t)0x00C00000u,   49152);   /* 0x00C00000 >> 8 = 0x00C000, bit 23 clear */
    expect((int32_t)0xFFC00000u,   -16384);  /* 0xFFC000 sign-extended = -0x4000 */

    if (s_failures != 0) {
        (void)fprintf(stderr, "%d failure(s)\n", s_failures);
        return EXIT_FAILURE;
    }
    (void)printf("test_pcm1808_convert: OK\n");
    return EXIT_SUCCESS;
}
