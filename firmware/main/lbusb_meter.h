/*
 * LOOPBACK-USB stream meter (V2-10c, ADR 0024 amendment). Pure C, host-tested (test_lbusb_meter).
 *
 * One meter per tap. It hashes stereo frames of signed 24-bit samples as 3-byte little-endian
 * (left then right), the bytes a 24-bit WAV file holds, from the first frame with a non-zero
 * sample to the last such frame, with the IEEE CRC-32 used by zlib (zlib.crc32 on the PC gives
 * the same value). Silence before the first and after the last non-zero frame is not hashed, so
 * taps with different latency and a host that pads with silence still compare equal.
 * Single writer per meter; no allocation; work bounded by the frames passed in.
 */
#ifndef LBUSB_METER_H
#define LBUSB_METER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LBUSB_S24_MIN (-8388608)
#define LBUSB_S24_MAX 8388607
#define LBUSB_DIFF_FRAMES 1024U   /* frames kept after the first non-zero one, for lbusb_meter_maxdiff */

typedef struct {
    uint32_t crc;          /* running CRC state (not finalised), from the first non-zero frame */
    uint32_t crc_last;     /* state after the last non-zero frame */
    uint32_t frames;       /* frames hashed into crc */
    uint32_t frames_last;  /* frames up to and including the last non-zero frame */
    uint32_t zero_run;     /* consecutive all-zero frames since the last non-zero frame */
    uint32_t clipped;      /* samples outside the signed 24-bit range (saturated before hashing) */
    int32_t peak;          /* largest absolute sample */
    bool started;
    uint32_t kept;         /* frames stored in head[] */
    int32_t head[LBUSB_DIFF_FRAMES * 2U];
} lbusb_meter_t;

void lbusb_meter_reset(lbusb_meter_t *m);

/* lr: n_frames interleaved left/right samples, nominally signed 24-bit. */
void lbusb_meter_add(lbusb_meter_t *m, const int32_t *lr, size_t n_frames);

/* Finalised CRC-32 of the hashed span (0 if nothing non-zero was seen). */
uint32_t lbusb_meter_crc(const lbusb_meter_t *m);

/* True once a non-zero frame was seen and at least `silence_frames` zero frames followed it. */
bool lbusb_meter_done(const lbusb_meter_t *m, uint32_t silence_frames);

/* Largest absolute sample difference over the frames both meters stored (aligned on their first
 * non-zero frame); 0 if either stored none. *n gets the number of frames compared. */
int32_t lbusb_meter_maxdiff(const lbusb_meter_t *a, const lbusb_meter_t *b, uint32_t *n);

#endif /* LBUSB_METER_H */
