#include "tdm_pack.h"

#include <stdint.h>
#include <stdio.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

#define FRAMES 2U
#define SENTINEL 777

/* ch[c][f] = 0x1000 * (c + 1) + f, the values of the T29a card. */
static int32_t g_ch[4][FRAMES] = {
    {0x1000, 0x1001}, {0x2000, 0x2001}, {0x3000, 0x3001}, {0x4000, 0x4001},
};

static void fill(int32_t *buf, size_t n, int32_t v)
{
    for (size_t i = 0U; i < n; i++) {
        buf[i] = v;
    }
}

static int all_equal(const int32_t *buf, size_t n, int32_t v)
{
    for (size_t i = 0U; i < n; i++) {
        if (buf[i] != v) {
            return 0;
        }
    }
    return 1;
}

static int test_4slot(void)
{
    const int32_t *const ch[4] = {g_ch[0], g_ch[1], g_ch[2], g_ch[3]};
    int32_t out[8];
    const int32_t four[8] = {0x1000, 0x2000, 0x3000, 0x4000, 0x1001, 0x2001, 0x3001, 0x4001};
    const int32_t two[8] = {0x1000, 0x2000, 0, 0, 0x1001, 0x2001, 0, 0};

    fill(out, 8U, SENTINEL);
    CHECK(tdm_pack_4slot(ch, 4U, FRAMES, out, 8U) == 0);
    for (size_t i = 0U; i < 8U; i++) CHECK(out[i] == four[i]);

    fill(out, 8U, SENTINEL);
    CHECK(tdm_pack_4slot(ch, 2U, FRAMES, out, 8U) == 0);
    for (size_t i = 0U; i < 8U; i++) CHECK(out[i] == two[i]);

    /* Larger output buffer than needed is accepted and the tail is untouched. */
    fill(out, 8U, SENTINEL);
    CHECK(tdm_pack_4slot(ch, 4U, 1U, out, 8U) == 0);
    CHECK(out[3] == 0x4000 && out[4] == SENTINEL);

    /* Rejections leave the buffer unmodified. */
    fill(out, 8U, SENTINEL);
    CHECK(tdm_pack_4slot(ch, 0U, FRAMES, out, 8U) == -1);
    CHECK(tdm_pack_4slot(ch, 5U, FRAMES, out, 8U) == -1);
    CHECK(tdm_pack_4slot(NULL, 4U, FRAMES, out, 8U) == -1);
    CHECK(tdm_pack_4slot(ch, 4U, FRAMES, NULL, 8U) == -1);
    CHECK(tdm_pack_4slot(ch, 4U, FRAMES, out, 7U) == -1);
    CHECK(tdm_pack_4slot(ch, 4U, SIZE_MAX / TDM_PACK_LANE0_SLOTS + 1U, out, SIZE_MAX) == -1);
    {
        const int32_t *const bad[4] = {g_ch[0], g_ch[1], NULL, g_ch[3]};
        CHECK(tdm_pack_4slot(bad, 4U, FRAMES, out, 8U) == -1);
        /* A NULL beyond n_channels is not used and is not an error. */
        CHECK(tdm_pack_4slot(bad, 2U, FRAMES, out, 8U) == 0);
    }
    fill(out, 8U, SENTINEL);
    CHECK(tdm_pack_4slot(ch, 4U, 0U, NULL, 0U) == 0);
    CHECK(all_equal(out, 8U, SENTINEL));
    return 0;
}

static int test_2slot(void)
{
    const int32_t *const ch[2] = {g_ch[0], g_ch[1]};
    int32_t out[4];
    const int32_t two[4] = {0x1000, 0x2000, 0x1001, 0x2001};
    const int32_t one[4] = {0x1000, 0, 0x1001, 0};

    fill(out, 4U, SENTINEL);
    CHECK(tdm_pack_2slot(ch, 2U, FRAMES, out, 4U) == 0);
    for (size_t i = 0U; i < 4U; i++) CHECK(out[i] == two[i]);

    fill(out, 4U, SENTINEL);
    CHECK(tdm_pack_2slot(ch, 1U, FRAMES, out, 4U) == 0);
    for (size_t i = 0U; i < 4U; i++) CHECK(out[i] == one[i]);

    fill(out, 4U, SENTINEL);
    CHECK(tdm_pack_2slot(ch, 0U, FRAMES, out, 4U) == -1);
    CHECK(tdm_pack_2slot(ch, 3U, FRAMES, out, 4U) == -1);
    CHECK(tdm_pack_2slot(NULL, 2U, FRAMES, out, 4U) == -1);
    CHECK(tdm_pack_2slot(ch, 2U, FRAMES, NULL, 4U) == -1);
    CHECK(tdm_pack_2slot(ch, 2U, FRAMES, out, 3U) == -1);
    CHECK(tdm_pack_2slot(ch, 2U, SIZE_MAX / TDM_PACK_LANE1_SLOTS + 1U, out, SIZE_MAX) == -1);
    {
        const int32_t *const bad[2] = {g_ch[0], NULL};
        CHECK(tdm_pack_2slot(bad, 2U, FRAMES, out, 4U) == -1);
    }
    CHECK(all_equal(out, 4U, SENTINEL));
    CHECK(tdm_pack_2slot(ch, 2U, 0U, NULL, 0U) == 0);
    return 0;
}

int main(void)
{
    if (test_4slot() != 0 || test_2slot() != 0) {
        return 1;
    }
    puts("PASS: lane slot packers");
    return 0;
}
