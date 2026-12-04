#ifndef XOUSB_H
#define XOUSB_H

/*
 * USB speaker input (V2-10a, ADR 0031). Target only, core 0. The ESP32-S3 OTG port enumerates
 * as a UAC1 speaker (48 kHz, stereo, 24-bit) with an asynchronous feedback endpoint. The
 * samples are pulled by the audiosrc producer task, which runs at the DAC clock, so the
 * feedback makes the host follow the DAC clock (no resampling).
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "audiosrc.h"
#include "esp_err.h"

typedef struct {
    bool mounted;          /* enumerated by a host */
    bool streaming;        /* the host selected the streaming alternate setting */
    bool host_mute;
    int16_t host_vol_db256; /* host volume, 1/256 dB, -60..0 dB */
    uint32_t silent_frames; /* frames filled with silence (gate closed or FIFO short) */
    uint32_t dropped_frames; /* frames dropped to bring a full FIFO down to the start level */
} xousb_stats_t;

/* PHY to the OTG controller (the USB Serial/JTAG port disappears), TinyUSB device stack and its
 * task on core 0. Idempotent. */
esp_err_t xousb_start(void);
/* audiosrc_pull_fn: fills n frames, silence where the host sent nothing; returns n. Called only
 * by the audiosrc producer task. */
size_t xousb_pull(audiosrc_frame_t *dst, size_t n);
void xousb_get_stats(xousb_stats_t *out);

#endif /* XOUSB_H */
