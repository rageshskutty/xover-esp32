#include "loopback_check.h"

#include <string.h>

static uint32_t lb_tag(int32_t x)
{
    return ((uint32_t)x >> LB_SLOT_SHIFT) & LB_TAG_MASK;
}

int32_t lb_pattern(uint32_t slot, uint32_t frame)
{
    return (int32_t)(((slot + 1U) << LB_SLOT_SHIFT) | (frame & LB_FRAME_MASK));
}

void lb_check_init(lb_check_t *c, uint32_t first_slot, uint32_t slots)
{
    (void)memset(c, 0, sizeof(*c));
    c->first_slot = first_slot;
    c->slots = slots;
    c->first_bad_index = UINT32_MAX;
}

void lb_check_words(lb_check_t *c, const int32_t *w, size_t n)
{
    for (size_t i = 0U; i < n; i++) {
        const int32_t x = w[i];
        const bool is_first = (lb_tag(x) == (c->first_slot + 1U));

        if (!c->synced) {
            if (!is_first) {
                c->skipped++;
                continue;
            }
            c->synced = true;
            c->pos = 0U;
            c->expect_frame = (uint32_t)x & LB_FRAME_MASK;
        }

        c->words++;
        const int32_t want = lb_pattern(c->first_slot + c->pos, c->expect_frame);
        if (x != want) {
            if (c->pos == 0U && is_first) {
                c->gaps++;
                c->expect_frame = (uint32_t)x & LB_FRAME_MASK;
            } else {
                if (c->bad == 0U) {
                    c->first_bad_index = c->words - 1U;
                    c->first_bad_got = x;
                    c->first_bad_want = want;
                }
                c->bad++;
            }
        }

        c->pos++;
        if (c->pos == c->slots) {
            c->pos = 0U;
            c->frames++;
            c->expect_frame = (c->expect_frame + 1U) & LB_FRAME_MASK;
        }
    }
}
