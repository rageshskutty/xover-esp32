#include "tdm_pack.h"

#include <stdint.h>
#include <stdio.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

int main(void)
{
    int32_t c0[] = {10, 20}, c1[] = {11, 21}, c2[] = {12, 22};
    int32_t c3[] = {13, 23}, c4[] = {14, 24}, c5[] = {15, 25};
    const int32_t *const channels[] = {c0, c1, c2, c3, c4, c5};
    int32_t lane0[8], lane1[8];
    for (size_t i = 0U; i < 8U; i++) { lane0[i] = -1; lane1[i] = -1; }
    CHECK(tdm_pack_4slot(channels, 2U, lane0, 8U, lane1, 8U) == 0);
    for (size_t f = 0U; f < 2U; f++) {
        CHECK(lane0[f * 4U] == c0[f]);
        CHECK(lane0[f * 4U + 1U] == c1[f]);
        CHECK(lane0[f * 4U + 2U] == c2[f]);
        CHECK(lane0[f * 4U + 3U] == c3[f]);
        CHECK(lane1[f * 4U] == c4[f]);
        CHECK(lane1[f * 4U + 1U] == c5[f]);
        CHECK(lane1[f * 4U + 2U] == 0 && lane1[f * 4U + 3U] == 0);
    }
    for (size_t i = 0U; i < 8U; i++) { lane0[i] = 777; lane1[i] = 888; }
    CHECK(tdm_pack_4slot(channels, 2U, lane0, 7U, lane1, 8U) == -1);
    for (size_t i = 0U; i < 8U; i++) CHECK(lane0[i] == 777 && lane1[i] == 888);
    CHECK(tdm_pack_4slot(channels, 2U, lane0, 8U, lane1, 7U) == -1);
    {
        const int32_t *bad[TDM_PACK_AUDIO_CHANNELS] = {c0, c1, NULL, c3, c4, c5};
        CHECK(tdm_pack_4slot(bad, 2U, lane0, 8U, lane1, 8U) == -1);
        CHECK(tdm_pack_4slot(channels, SIZE_MAX / 4U + 1U, lane0, SIZE_MAX, lane1, SIZE_MAX) == -1);
    }
    for (size_t i = 0U; i < 8U; i++) CHECK(lane0[i] == 777 && lane1[i] == 888);
    CHECK(tdm_pack_4slot(NULL, 2U, lane0, 8U, lane1, 8U) == -1);
    CHECK(tdm_pack_4slot(channels, 2U, NULL, 8U, lane1, 8U) == -1);
    CHECK(tdm_pack_4slot(channels, 2U, lane0, 8U, NULL, 8U) == -1);
    CHECK(tdm_pack_4slot(channels, 0U, NULL, 0U, NULL, 0U) == 0);
    puts("PASS: dual-lane TDM slot packer");
    return 0;
}