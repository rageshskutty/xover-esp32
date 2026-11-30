#include "spike_pattern.h"

#define LANE_SALT_BASE 0x1F00D000U
#define SEQ_MIX 0x9E3779B1U
#define WORD_BITS 32U
#define SHIFT_A 13U
#define SHIFT_B 17U
#define SHIFT_C 5U
#define LOW_BIT_MASK 0x7FFFFFFFU
#define MSB_CLEAR_MASK 0xFFFFFFFEU

static uint32_t xorshift32(uint32_t x)
{
    x ^= x << SHIFT_A;
    x ^= x >> SHIFT_B;
    x ^= x << SHIFT_C;
    return x;
}

static uint32_t prbs_word(uint32_t lane, uint32_t seq)
{
    uint32_t s = (seq * SEQ_MIX) + LANE_SALT_BASE + lane;
    if (s == 0U) {
        s = 1U;
    }
    return xorshift32(xorshift32(s));
}

void spk_pattern_frame(uint32_t lane, uint32_t seq, uint32_t out[SPK_SLOTS])
{
    out[0] = seq;
    out[1] = ~seq;
    out[2] = prbs_word(lane, seq);
    out[3] = 1U << (seq % WORD_BITS);
}

void spk_pattern_fill(uint32_t lane, uint32_t *buf, size_t frames)
{
    for (size_t f = 0; f < frames; f++) {
        spk_pattern_frame(lane, (uint32_t)(f % SPK_RING_FRAMES), &buf[f * SPK_SLOTS]);
    }
}

void spk_check_init(spk_check_t *c, uint32_t lane)
{
    *c = (spk_check_t){.lane = lane};
}

static bool frame_self_ok(const spk_check_t *c, const uint32_t *f)
{
    if (f[0] >= SPK_RING_FRAMES || f[1] != ~f[0]) {
        return false;
    }
    uint32_t ex[SPK_SLOTS];
    spk_pattern_frame(c->lane, f[0], ex);
    return f[2] == ex[2] && f[3] == ex[3];
}

static bool all_zero(const uint32_t *f)
{
    return (f[0] | f[1] | f[2] | f[3]) == 0U;
}

/* rx equals ex moved one bit toward the MSB (left) or LSB (right) across the whole
 * frame. The one bit that enters from the neighbouring frame is not compared. */
static bool is_shift1(const uint32_t *rx, const uint32_t *ex, bool left)
{
    for (size_t i = 0; i < SPK_SLOTS; i++) {
        uint32_t want;
        uint32_t mask = 0xFFFFFFFFU;
        if (left) {
            want = ex[i] << 1;
            if (i + 1U < SPK_SLOTS) {
                want |= ex[i + 1U] >> (WORD_BITS - 1U);
            } else {
                mask = MSB_CLEAR_MASK;
            }
        } else {
            want = ex[i] >> 1;
            if (i > 0U) {
                want |= ex[i - 1U] << (WORD_BITS - 1U);
            } else {
                mask = LOW_BIT_MASK;
            }
        }
        if (((rx[i] ^ want) & mask) != 0U) {
            return false;
        }
    }
    return true;
}

static bool is_slot_rotate(const uint32_t *rx, const uint32_t *ex, size_t by)
{
    for (size_t i = 0; i < SPK_SLOTS; i++) {
        if (rx[i] != ex[(i + by) % SPK_SLOTS]) {
            return false;
        }
    }
    return true;
}

static int32_t signed_gap(uint32_t seq, uint32_t expect)
{
    const uint32_t d = (seq + SPK_RING_FRAMES - expect) % SPK_RING_FRAMES;
    return (d > SPK_RING_FRAMES / 2U) ? ((int32_t)d - (int32_t)SPK_RING_FRAMES) : (int32_t)d;
}

static void feed_one(spk_check_t *c, const uint32_t *f)
{
    c->frames_total++;
    const bool ok = frame_self_ok(c, f);

    if (!c->locked) {
        if (ok) {
            if (c->frames_good == 0U && c->frames_bad == 0U && c->relock_events == 0U) {
                c->first_seq = f[0];
            }
            c->locked = true;
            c->bad_run = 0U;
            c->frames_good++;
            c->expect_seq = (f[0] + 1U) % SPK_RING_FRAMES;
        } else {
            c->frames_unlocked++;
            if (c->frames_good == 0U && c->relock_events == 0U) {
                c->lead_frames++;
            }
            if (all_zero(f)) {
                c->zero_frames++;
            }
        }
        return;
    }

    if (ok) {
        const int32_t gap = signed_gap(f[0], c->expect_seq);
        if (gap != 0) {
            c->gap_events++;
            c->gap_frames += gap;
        }
        c->frames_good++;
        c->bad_run = 0U;
        c->expect_seq = (f[0] + 1U) % SPK_RING_FRAMES;
        return;
    }

    uint32_t ex[SPK_SLOTS];
    spk_pattern_frame(c->lane, c->expect_seq, ex);
    c->frames_bad++;
    for (size_t i = 0; i < SPK_SLOTS; i++) {
        c->bit_errors += (uint64_t)__builtin_popcount(f[i] ^ ex[i]);
    }
    if (all_zero(f)) {
        c->zero_frames++;
    } else if (is_shift1(f, ex, true) || is_shift1(f, ex, false)) {
        c->bit_slew_events++;
    } else if (is_slot_rotate(f, ex, 1U) || is_slot_rotate(f, ex, SPK_SLOTS - 1U)) {
        c->slot_slip_events++;
    }
    c->bad_run++;
    if (c->bad_run > c->max_bad_run) {
        c->max_bad_run = c->bad_run;
    }
    c->expect_seq = (c->expect_seq + 1U) % SPK_RING_FRAMES;
    if (c->bad_run >= SPK_RELOCK_BAD_RUN) {
        c->locked = false;
        c->relock_events++;
    }
}

void spk_check_feed(spk_check_t *c, const uint32_t *frames, size_t n_frames)
{
    for (size_t i = 0; i < n_frames; i++) {
        feed_one(c, &frames[i * SPK_SLOTS]);
    }
}
