#ifndef LOOPBACK_CHECK_H
#define LOOPBACK_CHECK_H

/*
 * Pure checker for the I2S loopback self-test (ADR 0024). No ESP-IDF
 * includes, no allocation, no logging.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LB_SLOT_SHIFT 22U
#define LB_FRAME_MASK 0x003FFFFFU /* 22-bit frame counter, wraps every 87.4 s */
#define LB_TAG_MASK 0x7U

/* Pattern word for output slot 0..5 at frame counter f: ((slot + 1) << 22) | (f & mask). */
int32_t lb_pattern(uint32_t slot, uint32_t frame);

typedef struct {
    uint32_t first_slot;      /* 0 for lane 0, 4 for lane 1 */
    uint32_t slots;           /* 4 for lane 0, 2 for lane 1 */
    bool synced;
    uint32_t pos;             /* slot position inside the frame, 0..slots-1 */
    uint32_t expect_frame;
    uint32_t frames;          /* complete frames checked after sync */
    uint32_t bad;             /* words that are not the expected pattern */
    uint32_t gaps;            /* frame counter jumps (dropped or repeated frames) */
    uint32_t skipped;         /* words discarded before sync */
    uint32_t words;           /* words seen after sync */
    uint32_t first_bad_index; /* value of `words` at the first bad word, UINT32_MAX if none */
    int32_t first_bad_got;
    int32_t first_bad_want;
} lb_check_t;

void lb_check_init(lb_check_t *c, uint32_t first_slot, uint32_t slots);
void lb_check_words(lb_check_t *c, const int32_t *w, size_t n);

#endif /* LOOPBACK_CHECK_H */
