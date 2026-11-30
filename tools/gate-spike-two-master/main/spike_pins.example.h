#pragma once
/*
 * Example pins for the two-master GATE-SPIKE kit. Copy to spike_pins.h.
 *
 * These are NOT confirmed hardware facts (AGENTS S1). They are copied from the
 * ADR 0018 proposal and docs/hardware/shield-wiring-two-master.svg, which are
 * Proposed and not accepted. Check each number against your board and wiring,
 * and against firmware/main/board_config.h, before you flash. Do not use pins
 * that are strapping, flash, PSRAM, USB or console pins on your board.
 */
#define SPIKE_PIN_L0_MCLK 4  /* GPIO4  MCLK0 */
#define SPIKE_PIN_L0_BCLK 5  /* GPIO5  BCLK0 */
#define SPIKE_PIN_L0_WS 6    /* GPIO6  WS0 */
#define SPIKE_PIN_L0_DOUT 7  /* GPIO7  DOUT0 */
#define SPIKE_PIN_L1_MCLK 13 /* GPIO13 MCLK1 */
#define SPIKE_PIN_L1_BCLK 11 /* GPIO11 BCLK1 */
#define SPIKE_PIN_L1_WS 12   /* GPIO12 WS1 */
#define SPIKE_PIN_L1_DOUT 15 /* GPIO15 DOUT2 */
