#ifndef USBPCM_H
#define USBPCM_H

/*
 * USB speaker sample path helpers (V2-10a, ADR 0031). Pure C, no ESP-IDF: host-tested.
 * The host sends 48 kHz stereo, 24-bit little-endian in 3-byte subframes (UAC1 Type I PCM).
 * Core 0 only (the audiosrc producer task); nothing here runs in the DSP task.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define USBPCM_CHANNELS        2U
#define USBPCM_BYTES_PER_SAMPLE 3U
#define USBPCM_BYTES_PER_FRAME (USBPCM_CHANNELS * USBPCM_BYTES_PER_SAMPLE)
#define USBPCM_VOL_MIN_DB      (-60)   /* host volume range offered to the host, 1 dB steps */
#define USBPCM_VOL_MAX_DB      0
#define USBPCM_VOL_RES_DB256   256     /* 1 dB in UAC 1/256 dB units */
#define USBPCM_RAMP_FRAMES     1000U   /* 20.8 ms at 48 kHz: S7 needs >= 5 ms down, >= 20 ms up */

/* Unpacks n_frames frames of S24_3LE into lr (2 per frame, sign-extended int32, the audiosrc
 * range -8388608..8388607). Returns n_frames, or 0 if src or lr is NULL. */
size_t usbpcm_unpack_s24le(const uint8_t *src, size_t n_frames, int32_t *lr);

/* Start-up gate: wait until the USB FIFO holds `level` frames (the level the feedback endpoint
 * regulates to), drop any excess once so the latency starts at that level, then read. An
 * underrun closes the gate again, so playback restarts at the level instead of stuttering. */
typedef struct {
    bool primed;
} usbpcm_gate_t;

void usbpcm_gate_reset(usbpcm_gate_t *g);
/* avail: frames in the FIFO; want: frames the caller needs. Returns frames to read (the caller
 * fills the rest of want with silence) and sets *drop to frames to discard before reading. */
size_t usbpcm_gate_plan(usbpcm_gate_t *g, size_t avail, size_t want, size_t level, size_t *drop);

/* Host volume and mute as a linear gain in [0, 1] (attenuation only). Every change is a linear
 * ramp of USBPCM_RAMP_FRAMES frames from the current gain, also when a new target arrives
 * mid-ramp. Single thread: set and apply from the same task. */
typedef struct {
    float cur;
    float target;
    float step;
    uint32_t left;   /* frames left in the ramp */
} usbpcm_gain_t;

void usbpcm_gain_init(usbpcm_gain_t *g);          /* unity, no ramp pending */
void usbpcm_gain_set(usbpcm_gain_t *g, float target);   /* clamped to [0, 1]; NaN gives 0 */
void usbpcm_gain_apply(usbpcm_gain_t *g, int32_t *lr, size_t n_frames);

/* UAC volume (1/256 dB) clamped to the offered range and rounded to whole dB. */
int16_t usbpcm_vol_clamp(int16_t db256);
/* Linear gain for a clamped volume and the mute flag (double precision, core 0 only, R4). */
float usbpcm_vol_lin(int16_t db256, bool mute);

#endif /* USBPCM_H */
