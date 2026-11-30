#pragma once
/*
 * Example pins for the GATE-SPIKE v4 kit. Copy to spike_pins.h.
 *
 * These are NOT confirmed hardware facts (AGENTS S1). They are the same values as
 * tools/gate-spike-two-master/main/spike_pins.example.h (ADR 0018 proposal, not
 * accepted). Check each number against your board and wiring, and against
 * firmware/main/board_config.h, before you flash. Do not use strapping, flash,
 * PSRAM, USB or console pins.
 *
 * Loopback: by default each DOUT pad is also read back by its own I2S RX through
 * the GPIO matrix (SPIKE4_LOOPBACK_INTERNAL 1), so no jumper is needed. For an
 * external jumper loopback build with -DSPIKE4_LOOPBACK_INTERNAL=0, define the two
 * DIN pins below and wire DOUT0 to DIN0 and DOUT1 to DIN1.
 */
#define SPIKE_PIN_L0_MCLK 4  /* GPIO4  MCLK0 */
#define SPIKE_PIN_L0_BCLK 5  /* GPIO5  BCLK0 */
#define SPIKE_PIN_L0_WS 6    /* GPIO6  WS0 */
#define SPIKE_PIN_L0_DOUT 7  /* GPIO7  DOUT0 */
#define SPIKE_PIN_L1_MCLK 13 /* GPIO13 MCLK1 */
#define SPIKE_PIN_L1_BCLK 11 /* GPIO11 BCLK1 */
#define SPIKE_PIN_L1_WS 12   /* GPIO12 WS1 */
#define SPIKE_PIN_L1_DOUT 15 /* GPIO15 DOUT2 */
/* Only for SPIKE4_LOOPBACK_INTERNAL 0: */
/* #define SPIKE_PIN_L0_DIN <gpio> */
/* #define SPIKE_PIN_L1_DIN <gpio> */
