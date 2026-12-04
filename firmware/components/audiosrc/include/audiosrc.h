/*
 * T42: PCM1808 auxiliary input public API (ADR 0020, proposed).
 *
 * The component owns a fixed SPSC ring (audiosrc_ring.h) whose storage lives
 * in internal SRAM for the lifetime of the firmware. Exactly one producer (the
 * audiosrc producer task, started by audiosrc_start()) writes frames; exactly
 * one consumer (the DSP task) reads via audiosrc_read(). No locks, no
 * allocation in the data path.
 *
 * Frame format: audiosrc_frame_t { left, right }, each a signed 24-bit PCM
 * sample sign-extended into int32_t (range -8388608 .. +8388607).
 *
 * Overflow policy: if the ring is full, the producer drops the newest frames
 * of the incoming block and bumps a dropped-frame counter (see
 * audiosrc_dropped_frames()). Unread entries are never overwritten.
 *
 * Underflow policy: audiosrc_read() returns however many frames are available,
 * possibly zero. It never fabricates samples.
 *
 * Lifecycle: tdmout_init(), audiosrc_init(), tdmout_start(), audiosrc_start().
 * Shutdown: audiosrc_stop(), tdmout_stop(), audiosrc_deinit(), tdmout_deinit().
 * Hardware behaviour is UNVERIFIED (see ADR 0018 and ADR 0020).
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#include "audiosrc_ring.h" /* audiosrc_frame_t, audiosrc_ring_t */

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Capacity in stereo frames. At 48 kHz, 4096 frames are about 85 ms of audio
 * (32 KiB of int32 L/R pairs).
 */
#define AUDIOSRC_RING_CAPACITY 4096U

/*
 * Initialise the ring and the exit semaphore. No task is created. Call once
 * before audiosrc_start(). Returns ESP_ERR_INVALID_STATE if the producer task
 * is still alive.
 */
esp_err_t audiosrc_init(void);

/*
 * Create the RX producer task on core 0. Requires tdmout_init() and
 * tdmout_start(). Returns ESP_OK if already running, ESP_ERR_INVALID_STATE if
 * not initialised or a previous task has not exited yet, ESP_ERR_NO_MEM if the
 * task cannot be created.
 */
esp_err_t audiosrc_start(void);

/*
 * Ask the producer task to exit and wait up to 500 ms. Idempotent. Returns
 * ESP_ERR_TIMEOUT if the task did not exit in time; call again to retry.
 */
esp_err_t audiosrc_stop(void);

/* Stop the producer and release the exit semaphore. Idempotent. */
esp_err_t audiosrc_deinit(void);

/*
 * Pop up to max_frames from the ring. Non-blocking. Consumer (DSP task) only.
 *
 * Returns the number of frames popped (0 if the ring is empty or the
 * arguments are invalid).
 */
size_t audiosrc_read(audiosrc_frame_t *frames, size_t max_frames);

/* Frames currently queued (audiosrc_ring_count of the ring). Consumer (DSP task) use. */
size_t audiosrc_available(void);

/*
 * V2-10a (ADR 0031): input selection. A pull function replaces the samples of every block the
 * producer reads from the PCM1808 with frames from another input (the USB speaker), so the
 * other input is consumed at the DAC clock. It must fill all n frames (silence where it has
 * none) and return n. NULL selects the PCM1808 again. The pointer is swapped atomically (R2);
 * xoapp changes it only while the engine is stopped (S7).
 */
typedef size_t (*audiosrc_pull_fn)(audiosrc_frame_t *dst, size_t n);
void audiosrc_set_pull(audiosrc_pull_fn fn);

/* Total frames dropped because the ring was full (monotonic). */
uint32_t audiosrc_dropped_frames(void);

#ifdef __cplusplus
}
#endif
