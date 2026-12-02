#ifndef BRINGUP_LANEOFFSET_H
#define BRINGUP_LANEOFFSET_H

/*
 * T40 lane-offset diagnostic (bring-up only, CONFIG_XOVER_BRINGUP_MODE_LANEOFFSET).
 *
 * Starts Wi-Fi (if credentials are configured) and a small status web page,
 * then on core 1 starts and stops tdmout (silence, DAC mute held low) for
 * CONFIG_XOVER_LANEOFFSET_CYCLES cycles and logs WS1 minus WS0 per cycle, read
 * with one MCPWM capture timer. Never returns. Call from app_main after the
 * mute pin is driven low.
 */
void bringup_laneoffset_run(void);

#endif /* BRINGUP_LANEOFFSET_H */
