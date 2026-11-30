#pragma once
/*
 * GATE-SPIKE v4 known-data pattern and streaming checker.
 * Plain C11, no ESP-IDF includes, so it builds and runs on the host
 * (host_test/test_pattern.c).
 *
 * One frame is four 32-bit TDM slots, sent MSB first:
 *   slot 0  SEQ        frame counter, 0 .. SPK_RING_FRAMES-1, wraps with the DMA ring
 *   slot 1  ~SEQ       integrity partner of slot 0
 *   slot 2  PRBS       function of (lane, SEQ), regenerated at the receiver
 *   slot 3  1 << (SEQ mod 32)  walking one, shows bit-level shifts
 * The counter tells the receiver which frame it got, so a late, dropped or
 * repeated frame shows up as a gap and a flipped bit shows up as a bit error.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SPK_SLOTS 4U
#define SPK_RING_FRAMES 1440U
#define SPK_RELOCK_BAD_RUN 8U

typedef struct {
    uint32_t lane;
    bool locked;
    uint32_t expect_seq;        /* next SEQ expected while locked */
    uint32_t first_seq;         /* SEQ of the first frame that passed the self check */
    uint64_t frames_total;      /* all frames fed */
    uint64_t lead_frames;       /* frames before the first lock (startup latency, in frames) */
    uint64_t frames_unlocked;   /* bad frames seen while not locked, lead frames included */
    uint64_t frames_good;       /* locked and self-consistent */
    uint64_t frames_bad;        /* locked and failed the self check */
    uint64_t bit_errors;        /* bits that differ from the expected frame, bad frames only */
    uint32_t gap_events;        /* good frame whose SEQ is not the expected one */
    int64_t gap_frames;         /* signed sum of (SEQ - expected): + dropped, - repeated */
    uint32_t relock_events;     /* lock lost after SPK_RELOCK_BAD_RUN bad frames in a row */
    uint32_t bit_slew_events;   /* bad frame equal to the expected frame shifted by one bit */
    uint32_t slot_slip_events;  /* bad frame equal to the expected frame rotated by one slot */
    uint32_t zero_frames;       /* all-zero frames (FIFO underrun or no data) */
    uint32_t bad_run;
    uint32_t max_bad_run;
} spk_check_t;

void spk_pattern_frame(uint32_t lane, uint32_t seq, uint32_t out[SPK_SLOTS]);
void spk_pattern_fill(uint32_t lane, uint32_t *buf, size_t frames);
void spk_check_init(spk_check_t *c, uint32_t lane);
void spk_check_feed(spk_check_t *c, const uint32_t *frames, size_t n_frames);
