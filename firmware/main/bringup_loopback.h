#ifndef BRINGUP_LOOPBACK_H
#define BRINGUP_LOOPBACK_H

/*
 * I2S internal loopback self-test (ADR 0024, CONFIG_XOVER_BRINGUP_MODE_LOOPBACK).
 *
 * Writes a known pattern to both tdmout lanes, reads it back from the RX
 * channels (din equals dout) and checks slot mapping, data, frame rate and
 * dropped frames for CONFIG_XOVER_LOOPBACK_RUN_S seconds. Logs a result and
 * repeats it every 10 s. Never returns. The DAC mute pin stays low (S2); call
 * from app_main after it is driven low.
 */
void bringup_loopback_run(void);

#endif /* BRINGUP_LOOPBACK_H */
