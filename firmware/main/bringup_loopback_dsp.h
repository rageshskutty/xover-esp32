/* V1-31 LOOPBACK-DSP bring-up (ADR 0024 amendment): DSP chain through the internal I2S loopback. */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Never returns. The DAC mute pin is not touched (AGENTS S2); the tone is capped at -30 dBFS (S3). */
void bringup_loopback_dsp_run(void);

#ifdef __cplusplus
}
#endif
