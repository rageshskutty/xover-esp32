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

/*
 * USB config drive (V2-10b, ADR 0039; CONFIG_XOVER_USB_CONFIG_DRIVE). A second USB function, a
 * small removable drive with config.json (the active configuration), README.TXT and, after a
 * change, RESULT.TXT. The host edits the files and ejects the drive; the app task then polls.
 * Both functions are called only by the app task. The drive shows no medium until the first
 * publish, and from the eject until the next publish.
 */
typedef enum {
    XOUSB_DRIVE_IDLE = 0, /* nothing to do (not ejected, or the drive is off) */
    XOUSB_DRIVE_NEW,      /* config.json differs from the published one; copied to out, *len set */
    XOUSB_DRIVE_SAME,     /* ejected, config.json unchanged */
    XOUSB_DRIVE_BAD,      /* ejected, config.json missing, too large or the volume unreadable; *why set */
} xousb_drive_ev_t;

/* After any event other than IDLE the drive stays without medium until xousb_drive_publish. */
xousb_drive_ev_t xousb_drive_poll(char *out, size_t cap, size_t *len, const char **why);
/* Rewrites the volume with config.json = cfg[0..len) (no file if len is 0) and RESULT.TXT = result
 * (no file if empty), then shows the medium to the host. ESP_ERR_INVALID_STATE while it is shown. */
esp_err_t xousb_drive_publish(const char *cfg, size_t len, const char *result);

#endif /* XOUSB_H */
