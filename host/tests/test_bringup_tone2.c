#include "bringup_tone.h"
#include "bringup_tone2.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

#define TONE2_RAMP 960U
#define TONE2_FRAMES 64U
#define TONE2_CH BRINGUP_TONE_CHANNELS

static bringup_tone2_block_t blk;
static int32_t ref[TONE2_CH][TONE2_FRAMES];

static int32_t *const *make_ptrs(int32_t (*b)[TONE2_FRAMES], int32_t *p[TONE2_CH])
{
    for (size_t ch = 0U; ch < TONE2_CH; ch++) p[ch] = b[ch];
    return p;
}

static int check_lanes(const bringup_tone2_block_t *b)
{
    for (uint32_t i = 0U; i < TONE2_FRAMES; i++) {
        for (uint32_t c = 0U; c < 4U; c++) {
            if (b->lane0[4U * i + c] != b->ch[c][i]) return 0;
        }
        for (uint32_t c = 0U; c < 2U; c++) {
            if (b->lane1[2U * i + c] != b->ch[4U + c][i]) return 0;
        }
    }
    return 1;
}

int main(void)
{
    int32_t *p[TONE2_CH];
    int32_t *const *pp;

    /* NULL block is refused. */
    CHECK(bringup_tone2_block(NULL, -30.0f, -30.0f, 0U) == -1);

    /* Level above the effective cap (-30 dBFS and the caller cap): refused, lanes all zero. */
    memset(&blk, 0x5A, sizeof blk);
    CHECK(bringup_tone2_block(&blk, -20.0f, -30.0f, 0U) == -1);
    for (uint32_t i = 0U; i < BRINGUP_TONE2_FRAMES * TDM_PACK_LANE0_SLOTS; i++) CHECK(blk.lane0[i] == 0);
    for (uint32_t i = 0U; i < BRINGUP_TONE2_FRAMES * TDM_PACK_LANE1_SLOTS; i++) CHECK(blk.lane1[i] == 0);

    /* Frame 0 is the start of the S7 ramp: zero in every slot. */
    CHECK(bringup_tone2_block(&blk, -30.0f, -30.0f, 0U) == 0);
    for (uint32_t c = 0U; c < TONE2_CH; c++) CHECK(blk.ch[c][0] == 0);
    for (uint32_t c = 0U; c < 4U; c++) CHECK(blk.lane0[c] == 0);
    for (uint32_t c = 0U; c < 2U; c++) CHECK(blk.lane1[c] == 0);

    /* Past the ramp: lanes carry the channels, and the samples match bringup_tone_fill exactly. */
    CHECK(bringup_tone2_block(&blk, -30.0f, -30.0f, TONE2_RAMP) == 0);
    CHECK(check_lanes(&blk) == 1);
    pp = make_ptrs(ref, p);
    CHECK(bringup_tone_fill(-30.0f, -30.0f, TONE2_RAMP, TONE2_FRAMES, pp) == 0);
    for (uint32_t c = 0U; c < TONE2_CH; c++)
        CHECK(memcmp(ref[c], blk.ch[c], sizeof ref[c]) == 0);

    /* Inside the ramp (start 480): each sample is the fill value scaled by n / 960, truncated toward zero. */
    CHECK(bringup_tone2_block(&blk, -30.0f, -30.0f, 480U) == 0);
    CHECK(check_lanes(&blk) == 1);
    pp = make_ptrs(ref, p);
    CHECK(bringup_tone_fill(-30.0f, -30.0f, 480U, TONE2_FRAMES, pp) == 0);
    for (uint32_t c = 0U; c < TONE2_CH; c++) {
        for (uint32_t i = 0U; i < TONE2_FRAMES; i++) {
            const uint32_t n = 480U + i;
            const int32_t want = (int32_t)(((int64_t)ref[c][i] * (int64_t)n) / (int64_t)TONE2_RAMP);
            CHECK(blk.ch[c][i] == want);
        }
    }

    /* Peak over frames 960..48959 (750 blocks) on every slot: -30 dBFS, bounded and present. */
    {
        int64_t peak_max[TONE2_CH];
        for (size_t c = 0U; c < TONE2_CH; c++) peak_max[c] = 0;
        for (uint32_t k = 0U; k < 750U; k++) {
            CHECK(bringup_tone2_block(&blk, -30.0f, -30.0f, TONE2_RAMP + k * TONE2_FRAMES) == 0);
            for (uint32_t c = 0U; c < TONE2_CH; c++) {
                for (uint32_t i = 0U; i < TONE2_FRAMES; i++) {
                    int64_t v = (int64_t)blk.ch[c][i];
                    if (v < 0) v = -v;
                    if (v > peak_max[c]) peak_max[c] = v;
                }
            }
        }
        for (size_t c = 0U; c < TONE2_CH; c++) {
            CHECK(peak_max[c] <= 67909500);
            CHECK(peak_max[c] >= 67000000);
        }
    }

    puts("PASS: bring-up tone two-lane block");
    return 0;
}
