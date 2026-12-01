/*
 * board_config.h - proposed board facts for the xover-esp32 bring-up hardware.
 *
 * Board: ESP32-S3-WROOM-1-N16R8 dev board with three Adafruit PCM5122 I2S DACs.
 * Status: PROPOSED; verify wiring and shared-pad operation on hardware before
 * marking HW-VERIFIED. See docs/adr/0015-tdm-feed-two-lanes.md.
 */
#ifndef BOARD_CONFIG_H
#define BOARD_CONFIG_H

/* I2S0 drives the shared clocks and DAC0/DAC1 data; I2S1 supplies DAC2 data. */
#define XOVER_PIN_I2S_MCLK 4
#define XOVER_PIN_I2S_BCLK 5
#define XOVER_PIN_I2S_WS 6
#define XOVER_PIN_I2S_DOUT0 7
#define XOVER_PIN_I2S_DOUT1 15
/* Compatibility alias for the I2S0 data lane. */
#define XOVER_PIN_I2S_DOUT XOVER_PIN_I2S_DOUT0

#define XOVER_PIN_I2C_SDA 8
#define XOVER_PIN_I2C_SCL 9
#define XOVER_I2C_FREQ_HZ 100000
#define XOVER_PIN_DAC_MUTE_N 10
#define XOVER_PIN_ADMIN_BUTTON 0
#define XOVER_PIN_ADMIN_LED 21

/* ADR 0015: each controller transmits a separate four-slot / 128-BCK frame. */
#define XOVER_SAMPLE_RATE_HZ 48000
#define XOVER_TDM_SLOT_BITS 32
#define XOVER_TDM_SLOTS_PER_FRAME 4
#define XOVER_TDM_SLOT_MASK 0x0F

#define XOVER_DAC_COUNT 3
#define XOVER_DAC0_I2C_ADDR 0x4C
#define XOVER_DAC1_I2C_ADDR 0x4D
#define XOVER_DAC2_I2C_ADDR 0x4E
#define XOVER_DAC0_TDM_OFFSET_BCK 0
#define XOVER_DAC1_TDM_OFFSET_BCK 64
#define XOVER_DAC2_TDM_OFFSET_BCK 0 /* lane-local offset on I2S1 */

/* Missing board facts should fail at compile time. */
#ifndef XOVER_PIN_I2S_MCLK
#error "XOVER_PIN_I2S_MCLK is not set; see docs/hw-pinmap.md"
#endif
#ifndef XOVER_PIN_I2S_BCLK
#error "XOVER_PIN_I2S_BCLK is not set; see docs/hw-pinmap.md"
#endif
#ifndef XOVER_PIN_I2S_WS
#error "XOVER_PIN_I2S_WS is not set; see docs/hw-pinmap.md"
#endif
#ifndef XOVER_PIN_I2S_DOUT0
#error "XOVER_PIN_I2S_DOUT0 is not set; see docs/hw-pinmap.md"
#endif
#ifndef XOVER_PIN_I2S_DOUT1
#error "XOVER_PIN_I2S_DOUT1 is not set; see docs/hw-pinmap.md"
#endif
#ifndef XOVER_PIN_I2C_SDA
#error "XOVER_PIN_I2C_SDA is not set; see docs/hw-pinmap.md"
#endif
#ifndef XOVER_PIN_I2C_SCL
#error "XOVER_PIN_I2C_SCL is not set; see docs/hw-pinmap.md"
#endif
#ifndef XOVER_PIN_DAC_MUTE_N
#error "XOVER_PIN_DAC_MUTE_N is not set; see docs/hw-pinmap.md"
#endif
#ifndef XOVER_PIN_ADMIN_BUTTON
#error "XOVER_PIN_ADMIN_BUTTON is not set; see docs/hw-pinmap.md"
#endif
#ifndef XOVER_PIN_ADMIN_LED
#error "XOVER_PIN_ADMIN_LED is not set; see docs/hw-pinmap.md"
#endif

#define XOVER_PIN_UNUSABLE(p) \
    (((p) >= 26 && (p) <= 37) || (p) == 19 || (p) == 20 || (p) == 43 || (p) == 44)
#define XOVER_PIN_STRAPPING(p) ((p) == 0 || (p) == 3 || (p) == 45 || (p) == 46)
#define XOVER_PIN_BAD_FOR_SIGNAL(p) (XOVER_PIN_UNUSABLE(p) || XOVER_PIN_STRAPPING(p))

#if XOVER_PIN_BAD_FOR_SIGNAL(XOVER_PIN_I2S_MCLK) || XOVER_PIN_BAD_FOR_SIGNAL(XOVER_PIN_I2S_BCLK) || \
    XOVER_PIN_BAD_FOR_SIGNAL(XOVER_PIN_I2S_WS) || XOVER_PIN_BAD_FOR_SIGNAL(XOVER_PIN_I2S_DOUT0) || \
    XOVER_PIN_BAD_FOR_SIGNAL(XOVER_PIN_I2S_DOUT1) || XOVER_PIN_BAD_FOR_SIGNAL(XOVER_PIN_I2C_SDA) || \
    XOVER_PIN_BAD_FOR_SIGNAL(XOVER_PIN_I2C_SCL) || XOVER_PIN_BAD_FOR_SIGNAL(XOVER_PIN_DAC_MUTE_N) || \
    XOVER_PIN_BAD_FOR_SIGNAL(XOVER_PIN_ADMIN_LED)
#error "a signal pin is a strapping, flash, PSRAM, USB or console pin; see docs/hw-pinmap.md"
#endif
#if XOVER_PIN_UNUSABLE(XOVER_PIN_ADMIN_BUTTON)
#error "the admin button pin is not usable on this module; see docs/hw-pinmap.md"
#endif

#define XOVER_PIN_BIT(p) (1ULL << (p))
#if (XOVER_PIN_BIT(XOVER_PIN_I2S_MCLK) + XOVER_PIN_BIT(XOVER_PIN_I2S_BCLK) + XOVER_PIN_BIT(XOVER_PIN_I2S_WS) + \
     XOVER_PIN_BIT(XOVER_PIN_I2S_DOUT0) + XOVER_PIN_BIT(XOVER_PIN_I2S_DOUT1) + \
     XOVER_PIN_BIT(XOVER_PIN_I2C_SDA) + XOVER_PIN_BIT(XOVER_PIN_I2C_SCL) + \
     XOVER_PIN_BIT(XOVER_PIN_DAC_MUTE_N) + XOVER_PIN_BIT(XOVER_PIN_ADMIN_BUTTON) + XOVER_PIN_BIT(XOVER_PIN_ADMIN_LED)) != \
    (XOVER_PIN_BIT(XOVER_PIN_I2S_MCLK) | XOVER_PIN_BIT(XOVER_PIN_I2S_BCLK) | XOVER_PIN_BIT(XOVER_PIN_I2S_WS) | \
     XOVER_PIN_BIT(XOVER_PIN_I2S_DOUT0) | XOVER_PIN_BIT(XOVER_PIN_I2S_DOUT1) | \
     XOVER_PIN_BIT(XOVER_PIN_I2C_SDA) | XOVER_PIN_BIT(XOVER_PIN_I2C_SCL) | \
     XOVER_PIN_BIT(XOVER_PIN_DAC_MUTE_N) | XOVER_PIN_BIT(XOVER_PIN_ADMIN_BUTTON) | XOVER_PIN_BIT(XOVER_PIN_ADMIN_LED))
#error "two signals share one GPIO; see docs/hw-pinmap.md"
#endif

#if (XOVER_TDM_SLOT_BITS * XOVER_TDM_SLOTS_PER_FRAME) != 128
#error "each ESP32-S3 I2S lane must be exactly 128 BCK (ADR 0015)"
#endif
#if XOVER_DAC1_TDM_OFFSET_BCK != (2 * XOVER_TDM_SLOT_BITS) || XOVER_DAC2_TDM_OFFSET_BCK != 0
#error "DAC offsets must be lane-local: DAC0/DAC1 on I2S0, DAC2 on I2S1"
#endif

#endif /* BOARD_CONFIG_H */
