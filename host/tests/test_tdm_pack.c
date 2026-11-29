#include "tdm_pack.h"

#include <stdint.h>
#include <stdio.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

#define SENTINEL 0x5A5A5A5A

static void fill(int32_t *buf, size_t n, int32_t v)
{
    for (size_t i = 0U; i < n; i++) buf[i] = v;
}

static int untouched(const int32_t *buf, size_t n)
{
    for (size_t i = 0U; i < n; i++) {
        if (buf[i] != SENTINEL) return 0;
    }
    return 1;
}

int main(void)
{
    /* ch[c][f] = 0x1000 * (c + 1) + f, two frames, four channels. */
    int32_t c0[] = {0x1000, 0x1001}, c1[] = {0x2000, 0x2001};
    int32_t c2[] = {0x3000, 0x3001}, c3[] = {0x4000, 0x4001};
    const int32_t *const channels[] = {c0, c1, c2, c3};
    int32_t out[16];

    CHECK(TDM_PACK_SLOTS_PER_FRAME == 4U);

    /* Four channels (lane A: DAC0 slots 0-1, DAC1 slots 2-3). */
    fill(out, 16U, SENTINEL);
    CHECK(tdm_pack_4slot(channels, 4U, 2U, out, 8U) == 0);
    {
        const int32_t want[8] = {0x1000, 0x2000, 0x3000, 0x4000, 0x1001, 0x2001, 0x3001, 0x4001};
        for (size_t i = 0U; i < 8U; i++) CHECK(out[i] == want[i]);
        for (size_t i = 8U; i < 16U; i++) CHECK(out[i] == SENTINEL); /* no write past n_frames * 4 */
    }

    /* Two channels (lane B: DAC2 slots 0-1, slots 2-3 zero), buffer pre-filled non-zero. */
    fill(out, 16U, SENTINEL);
    CHECK(tdm_pack_4slot(channels, 2U, 2U, out, 8U) == 0);
    {
        const int32_t want[8] = {0x1000, 0x2000, 0, 0, 0x1001, 0x2001, 0, 0};
        for (size_t i = 0U; i < 8U; i++) CHECK(out[i] == want[i]);
    }

    /* One and three channels are accepted; unused slots are zero. */
    fill(out, 16U, SENTINEL);
    CHECK(tdm_pack_4slot(channels, 1U, 2U, out, 8U) == 0);
    {
        const int32_t want[8] = {0x1000, 0, 0, 0, 0x1001, 0, 0, 0};
        for (size_t i = 0U; i < 8U; i++) CHECK(out[i] == want[i]);
    }
    fill(out, 16U, SENTINEL);
    CHECK(tdm_pack_4slot(channels, 3U, 2U, out, 8U) == 0);
    {
        const int32_t want[8] = {0x1000, 0x2000, 0x3000, 0, 0x1001, 0x2001, 0x3001, 0};
        for (size_t i = 0U; i < 8U; i++) CHECK(out[i] == want[i]);
    }

    /* Exact-size and oversize output buffers are accepted (checked above with 8 of 16). */
    fill(out, 16U, SENTINEL);
    CHECK(tdm_pack_4slot(channels, 4U, 2U, out, 16U) == 0);
    CHECK(out[0] == 0x1000 && out[7] == 0x4001);

    /* Only the used channel pointers must be non-NULL. */
    {
        const int32_t *partial[4] = {c0, c1, NULL, NULL};
        fill(out, 16U, SENTINEL);
        CHECK(tdm_pack_4slot(partial, 2U, 2U, out, 8U) == 0);
        CHECK(out[0] == 0x1000 && out[1] == 0x2000 && out[2] == 0 && out[3] == 0);
    }

    /* Rejected inputs return -1 and leave the output buffer unmodified. */
    fill(out, 16U, SENTINEL);
    CHECK(tdm_pack_4slot(channels, 0U, 2U, out, 8U) == -1);          /* n_channels == 0 */
    CHECK(untouched(out, 16U));
    CHECK(tdm_pack_4slot(channels, 5U, 2U, out, 8U) == -1);          /* n_channels > 4 */
    CHECK(untouched(out, 16U));
    CHECK(tdm_pack_4slot(NULL, 2U, 2U, out, 8U) == -1);              /* channels == NULL */
    CHECK(untouched(out, 16U));
    {
        const int32_t *bad2[4] = {c0, c1, NULL, c3};                 /* used channel NULL */
        CHECK(tdm_pack_4slot(bad2, 3U, 2U, out, 8U) == -1);
        CHECK(untouched(out, 16U));
        const int32_t *bad0[4] = {NULL, c1, c2, c3};
        CHECK(tdm_pack_4slot(bad0, 1U, 2U, out, 8U) == -1);
        CHECK(untouched(out, 16U));
    }
    CHECK(tdm_pack_4slot(channels, 4U, 2U, NULL, 8U) == -1);         /* interleaved == NULL */
    CHECK(tdm_pack_4slot(channels, 4U, 2U, out, 7U) == -1);          /* out_words too small */
    CHECK(untouched(out, 16U));
    CHECK(tdm_pack_4slot(channels, 4U, 2U, out, 0U) == -1);
    CHECK(untouched(out, 16U));
    CHECK(tdm_pack_4slot(channels, 4U, SIZE_MAX / 4U + 1U, out, SIZE_MAX) == -1); /* overflow */
    CHECK(untouched(out, 16U));

    /* n_frames == 0 returns 0 without touching the buffer, even with a NULL buffer. */
    CHECK(tdm_pack_4slot(channels, 4U, 0U, NULL, 0U) == 0);
    CHECK(tdm_pack_4slot(channels, 4U, 0U, out, 16U) == 0);
    CHECK(untouched(out, 16U));

    puts("PASS: TDM 4-slot packer");
    return 0;
}
