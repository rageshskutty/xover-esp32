/* V2-10c LOOPBACK-USB bring-up (ADR 0024 amendment): USB speaker through the DSP chain and the
 * internal I2S loopback. */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Never returns. The DAC mute pin is not touched (AGENTS S2); the stream is scaled by -30.1 dB
 * before the DSP (S3). */
void bringup_loopback_usb_run(void);

#ifdef __cplusplus
}
#endif
