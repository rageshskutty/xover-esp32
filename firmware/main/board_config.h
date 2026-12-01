/*
 * board_config.h - board facts for the xover-esp32 bring-up hardware.
 *
 * Board: ESP32-S3-WROOM-1-N16R8 dev board with 3 x Adafruit PCM5122 I2S DAC
 * breakouts. I2S0 drives the shared BCLK/WS and DAC0/DAC1 data lane; I2S1
 * is a slave on those same clock pads and drives the DAC2 data lane.
 *
 * Status: PROPOSED from datasheets, UNVERIFIED until a human records the
 * wiring check in docs/bringup-log.md. This file is a CODEOWNERS path.
 */
#ifndef BOARD_CONFIG_H
#define BOARD_CONFIG_H

/* Shared clock pins; I2S0 drives them and I2S1 reads them. */
#define XOVER_PIN_I2S_MCLK 4
#define XOVER_PIN_I2S_BCLK 5
#define XOVER_PIN_I2S_WS 6
#define XOVER_PIN_I2S_DOUT0 7
#define XOVER_PIN_I2S_DOUT2 15
/* Compatibility name for the I2S0 data lane. */
#define XOVER_PIN_I2S_DOUT XOVER_PIN_I2S_DOUT0

/* I2C control bus for the DAC registers. The DAC boards carry the pull-ups. */
#define XOVER_PIN_I2C_SDA 8
#define XOVER_PIN_I2C_SCL 9
#define XOVER_I2C_FREQ_HZ 100000 /* bring-up value; try 400000 after a scope check */

/* DAC mute, active low (low = muted). Needs the external pull-down. */
#define XOVER_PIN_DAC_MUTE_N 10

/* Admin window (ADR 0014 P3). The BOOT key is read only after boot has finished. */
#define XOVER_PIN_ADMIN_BUTTON 0
#define XOVER_PIN_ADMIN_LED 21

/* Each I2S lane carries one 4 x 32-bit / 128-BCK frame at 48 kHz. */
#define XOVER_SAMPLE_RATE_HZ 48000
#define XOVER_TDM_SLOT_BITS 32
#define XOVER_TDM_SLOTS_PER_FRAME 4
#define XOVER_TDM_SLOT_MASK 0x0F

/* DAC boards: 7-bit I2C address and lane-local TDM data offset in BCK. */
#define XOVER_DAC_COUNT 3
#define XOVER_DAC0_I2C_ADDR 0x4C /* A1 low,  A2 low  */
#define XOVER_DAC1_I2C_ADDR 0x4D /* A1 high, A2 low  */
#define XOVER_DAC2_I2C_ADDR 0x4E /* A1 low,  A2 high */
#define XOVER_DAC0_TDM_OFFSET_BCK 0
#define XOVER_DAC1_TDM_OFFSET_BCK 64
#define XOVER_DAC2_TDM_OFFSET_BCK 0 /* separate I2S1 lane */

/* ---- Compile-time checks. A missing value or a bad pin fails the build. ---- */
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
#ifndef XOVER_PIN_I2S_DOUT2
#error "XOVER_PIN_I2S_DOUT2 is not set; see docs/hw-pinmap.md"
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

/* Pins the N16R8 module cannot give to the application: flash and octal PSRAM
 * (GPIO26-37), native USB (19, 20) and the UART0 console (43, 44). */
#define XOVER_PIN_UNUSABLE(p) \
    (((p) >= 26 && (p) <= 37) || (p) == 19 || (p) == 20 || (p) == 43 || (p) == 44)
/* Strapping pins (0, 3, 45, 46) are sampled at reset. Only the admin button may sit on one. */
#define XOVER_PIN_STRAPPING(p) ((p) == 0 || (p) == 3 || (p) == 45 || (p) == 46)
#define XOVER_PIN_BAD_FOR_SIGNAL(p) (XOVER_PIN_UNUSABLE(p) || XOVER_PIN_STRAPPING(p))

#if XOVER_PIN_BAD_FOR_SIGNAL(XOVER_PIN_I2S_MCLK) || XOVER_PIN_BAD_FOR_SIGNAL(XOVER_PIN_I2S_BCLK) || \
    XOVER_PIN_BAD_FOR_SIGNAL(XOVER_PIN_I2S_WS) || XOVER_PIN_BAD_FOR_SIGNAL(XOVER_PIN_I2S_DOUT0) || \
    XOVER_PIN_BAD_FOR_SIGNAL(XOVER_PIN_I2S_DOUT2) || XOVER_PIN_BAD_FOR_SIGNAL(XOVER_PIN_I2C_SDA) || \
    XOVER_PIN_BAD_FOR_SIGNAL(XOVER_PIN_I2C_SCL) || XOVER_PIN_BAD_FOR_SIGNAL(XOVER_PIN_DAC_MUTE_N) || \
    XOVER_PIN_BAD_FOR_SIGNAL(XOVER_PIN_ADMIN_LED)
#error "a signal pin is a strapping, flash, PSRAM, USB or console pin; see docs/hw-pinmap.md"
#endif
#if XOVER_PIN_UNUSABLE(XOVER_PIN_ADMIN_BUTTON)
#error "the admin button pin is not usable on this module; see docs/hw-pinmap.md"
#endif

/* Every pin must be different: with distinct bits, the sum equals the OR. */
#define XOVER_PIN_BIT(p) (1ULL << (p))
#if (XOVER_PIN_BIT(XOVER_PIN_I2S_MCLK) + XOVER_PIN_BIT(XOVER_PIN_I2S_BCLK) + XOVER_PIN_BIT(XOVER_PIN_I2S_WS) + \
     XOVER_PIN_BIT(XOVER_PIN_I2S_DOUT0) + XOVER_PIN_BIT(XOVER_PIN_I2S_DOUT2) + \
     XOVER_PIN_BIT(XOVER_PIN_I2C_SDA) + XOVER_PIN_BIT(XOVER_PIN_I2C_SCL) + \
     XOVER_PIN_BIT(XOVER_PIN_DAC_MUTE_N) + XOVER_PIN_BIT(XOVER_PIN_ADMIN_BUTTON) + XOVER_PIN_BIT(XOVER_PIN_ADMIN_LED)) != \
    (XOVER_PIN_BIT(XOVER_PIN_I2S_MCLK) | XOVER_PIN_BIT(XOVER_PIN_I2S_BCLK) | XOVER_PIN_BIT(XOVER_PIN_I2S_WS) | \
     XOVER_PIN_BIT(XOVER_PIN_I2S_DOUT0) | XOVER_PIN_BIT(XOVER_PIN_I2S_DOUT2) | \
     XOVER_PIN_BIT(XOVER_PIN_I2C_SDA) | XOVER_PIN_BIT(XOVER_PIN_I2C_SCL) | \
     XOVER_PIN_BIT(XOVER_PIN_DAC_MUTE_N) | XOVER_PIN_BIT(XOVER_PIN_ADMIN_BUTTON) | XOVER_PIN_BIT(XOVER_PIN_ADMIN_LED))
#error "two signals share one GPIO; see docs/hw-pinmap.md"
#endif

/* PCM5122 TDM supports 128 BCK at 48 kHz; each independent lane is 4 x 32 bit. */
#if (XOVER_TDM_SLOT_BITS * XOVER_TDM_SLOTS_PER_FRAME) != 128
#error "each ESP32-S3 TDM lane must be exactly 128 BCK (ADR 0015)"
#endif
#if XOVER_DAC1_TDM_OFFSET_BCK != (2 * XOVER_TDM_SLOT_BITS) || XOVER_DAC2_TDM_OFFSET_BCK != 0
#error "DAC offsets must be lane-local: DAC0/DAC1 on I2S0, DAC2 on I2S1"
#endif

#endif /* BOARD_CONFIG_H */
