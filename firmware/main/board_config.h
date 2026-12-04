/*
 * board_config.h - board facts for the xover-esp32 bring-up hardware.
 *
 * Board: ESP32-S3-WROOM-1-N16R8 dev board with 3 x Adafruit PCM5122 I2S DAC
 * breakouts on two I2S lanes (ADR 0018). Lane 0 is a 4-slot TDM bus for DAC0 and
 * DAC1. Lane 1 is a 2-slot I2S bus for DAC2. The wiring table and the sources
 * are in docs/hw-pinmap.md.
 *
 * Header split (ADR 0035, maintainer 2026-12-04): lane 0, I2C and MUTE are on the
 * left header (one bundle, GPIO4-7 then 15-17); lane 1 and the ADC data are on
 * the right header (GPIO1, 2, 42, 41, 40), so DAC0/DAC1 sit left of the ESP32
 * and DAC2/PCM1808 right of it.
 *
 * Status: PROPOSED from datasheets, UNVERIFIED until a human records the
 * wiring check in docs/bringup-log.md. This file is a CODEOWNERS path.
 */
#ifndef BOARD_CONFIG_H
#define BOARD_CONFIG_H

/* Lane 0 I2S / TDM bus, shared by DAC0 and DAC1 (GPIO numbers). */
#define XOVER_PIN_I2S_MCLK 4
#define XOVER_PIN_I2S_BCLK 5
#define XOVER_PIN_I2S_WS 6
#define XOVER_PIN_I2S_DOUT 7

/* Lane 1 I2S master (ADR 0018, L1-B), on the right header (ADR 0035, maintainer 2026-12-04).
 * DOUT is "DOUT2" in ADR 0018. The ADC data pin is XOVER_PIN_PCM1808_DOUT (T42).
 * GPIO40-42 are the default pad-JTAG pins; this board debugs over USB-JTAG (GPIO19/20). */
#define XOVER_PIN_I2S1_MCLK 1
#define XOVER_PIN_I2S1_BCLK 2
#define XOVER_PIN_I2S1_WS 42
#define XOVER_PIN_I2S1_DOUT 41

/* PCM1808 aux ADC data out, into ESP32 I2S1 RX (T42, GPIO number). The ADC is
 * an I2S slave on the lane 1 BCLK/WS/MCLK. PROPOSED, UNVERIFIED. */
#define XOVER_PIN_PCM1808_DOUT 40

/* I2C control bus for the DAC registers. The DAC boards carry the pull-ups.
 * Left header, right after lane 0 (ADR 0035). */
#define XOVER_PIN_I2C_SDA 15
#define XOVER_PIN_I2C_SCL 16
#define XOVER_I2C_FREQ_HZ 100000 /* bring-up value; try 400000 after a scope check */

/* DAC mute, active low (low = muted). Needs the external pull-down (ADR 0035: left header). */
#define XOVER_PIN_DAC_MUTE_N 17

/* Admin window (ADR 0014 P3). The BOOT key is read only after boot has finished. */
#define XOVER_PIN_ADMIN_BUTTON 0
#define XOVER_PIN_ADMIN_LED 21

/* Lane 0 TDM frame: 48 kHz, 4 slots x 32 bit = 128 BCK = 6.144 MHz. All 4 slots carry audio. */
#define XOVER_SAMPLE_RATE_HZ 48000
#define XOVER_TDM_SLOT_BITS 32
#define XOVER_TDM_SLOTS_PER_FRAME 4
#define XOVER_TDM_SLOT_MASK 0x0F

/* Lane 1 frame: plain I2S, 2 slots x 32 bit = 64 BCK = 3.072 MHz (ADR 0018, L1-B). */
#define XOVER_I2S1_SLOT_BITS 32
#define XOVER_I2S1_SLOTS_PER_FRAME 2

/* DAC boards: 7-bit I2C address. DAC0 and DAC1 sit on lane 0 with a TDM data
 * offset in BCK from the frame start. DAC2 is on lane 1 (plain I2S, no offset). */
#define XOVER_DAC_COUNT 3
#define XOVER_DAC0_I2C_ADDR 0x4C /* A1 low,  A2 low  */
#define XOVER_DAC1_I2C_ADDR 0x4D /* A1 high, A2 low  */
#define XOVER_DAC2_I2C_ADDR 0x4E /* A1 low,  A2 high */
#define XOVER_DAC0_TDM_OFFSET_BCK 0
#define XOVER_DAC1_TDM_OFFSET_BCK 64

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
#ifndef XOVER_PIN_I2S_DOUT
#error "XOVER_PIN_I2S_DOUT is not set; see docs/hw-pinmap.md"
#endif
#ifndef XOVER_PIN_I2S1_MCLK
#error "XOVER_PIN_I2S1_MCLK is not set; see docs/hw-pinmap.md"
#endif
#ifndef XOVER_PIN_I2S1_BCLK
#error "XOVER_PIN_I2S1_BCLK is not set; see docs/hw-pinmap.md"
#endif
#ifndef XOVER_PIN_I2S1_WS
#error "XOVER_PIN_I2S1_WS is not set; see docs/hw-pinmap.md"
#endif
#ifndef XOVER_PIN_I2S1_DOUT
#error "XOVER_PIN_I2S1_DOUT is not set; see docs/hw-pinmap.md"
#endif
#ifndef XOVER_PIN_PCM1808_DOUT
#error "XOVER_PIN_PCM1808_DOUT is not set; see docs/hw-pinmap.md"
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
    XOVER_PIN_BAD_FOR_SIGNAL(XOVER_PIN_I2S_WS) || XOVER_PIN_BAD_FOR_SIGNAL(XOVER_PIN_I2S_DOUT) || \
    XOVER_PIN_BAD_FOR_SIGNAL(XOVER_PIN_I2S1_MCLK) || XOVER_PIN_BAD_FOR_SIGNAL(XOVER_PIN_I2S1_BCLK) || \
    XOVER_PIN_BAD_FOR_SIGNAL(XOVER_PIN_I2S1_WS) || XOVER_PIN_BAD_FOR_SIGNAL(XOVER_PIN_I2S1_DOUT) || \
    XOVER_PIN_BAD_FOR_SIGNAL(XOVER_PIN_PCM1808_DOUT) || \
    XOVER_PIN_BAD_FOR_SIGNAL(XOVER_PIN_I2C_SDA) || XOVER_PIN_BAD_FOR_SIGNAL(XOVER_PIN_I2C_SCL) || \
    XOVER_PIN_BAD_FOR_SIGNAL(XOVER_PIN_DAC_MUTE_N) || XOVER_PIN_BAD_FOR_SIGNAL(XOVER_PIN_ADMIN_LED)
#error "a signal pin is a strapping, flash, PSRAM, USB or console pin; see docs/hw-pinmap.md"
#endif
#if XOVER_PIN_UNUSABLE(XOVER_PIN_ADMIN_BUTTON)
#error "the admin button pin is not usable on this module; see docs/hw-pinmap.md"
#endif

/* Every pin must be different: with distinct bits, the sum equals the OR. */
#define XOVER_PIN_BIT(p) (1ULL << (p))
#if (XOVER_PIN_BIT(XOVER_PIN_I2S_MCLK) + XOVER_PIN_BIT(XOVER_PIN_I2S_BCLK) + XOVER_PIN_BIT(XOVER_PIN_I2S_WS) + \
     XOVER_PIN_BIT(XOVER_PIN_I2S_DOUT) + XOVER_PIN_BIT(XOVER_PIN_I2S1_MCLK) + XOVER_PIN_BIT(XOVER_PIN_I2S1_BCLK) + \
     XOVER_PIN_BIT(XOVER_PIN_I2S1_WS) + XOVER_PIN_BIT(XOVER_PIN_I2S1_DOUT) + XOVER_PIN_BIT(XOVER_PIN_PCM1808_DOUT) + \
     XOVER_PIN_BIT(XOVER_PIN_I2C_SDA) + \
     XOVER_PIN_BIT(XOVER_PIN_I2C_SCL) + XOVER_PIN_BIT(XOVER_PIN_DAC_MUTE_N) + XOVER_PIN_BIT(XOVER_PIN_ADMIN_BUTTON) + \
     XOVER_PIN_BIT(XOVER_PIN_ADMIN_LED)) != \
    (XOVER_PIN_BIT(XOVER_PIN_I2S_MCLK) | XOVER_PIN_BIT(XOVER_PIN_I2S_BCLK) | XOVER_PIN_BIT(XOVER_PIN_I2S_WS) | \
     XOVER_PIN_BIT(XOVER_PIN_I2S_DOUT) | XOVER_PIN_BIT(XOVER_PIN_I2S1_MCLK) | XOVER_PIN_BIT(XOVER_PIN_I2S1_BCLK) | \
     XOVER_PIN_BIT(XOVER_PIN_I2S1_WS) | XOVER_PIN_BIT(XOVER_PIN_I2S1_DOUT) | XOVER_PIN_BIT(XOVER_PIN_PCM1808_DOUT) | \
     XOVER_PIN_BIT(XOVER_PIN_I2C_SDA) | \
     XOVER_PIN_BIT(XOVER_PIN_I2C_SCL) | XOVER_PIN_BIT(XOVER_PIN_DAC_MUTE_N) | XOVER_PIN_BIT(XOVER_PIN_ADMIN_BUTTON) | \
     XOVER_PIN_BIT(XOVER_PIN_ADMIN_LED))
#error "two signals share one GPIO; see docs/hw-pinmap.md"
#endif

/* Lane 0 frame is 128 BCK per sample: 4 slots x 32 bit (ADR 0018). 8 slots (256 BCK) is not supported. */
#if (XOVER_TDM_SLOT_BITS * XOVER_TDM_SLOTS_PER_FRAME) != 128
#error "lane 0 TDM frame must be 128 BCK per sample (4 slots x 32 bit); see ADR 0018"
#endif
/* Lane 1 frame is 64 BCK per sample: 2 slots x 32 bit plain I2S (ADR 0018, L1-B). */
#if (XOVER_I2S1_SLOT_BITS * XOVER_I2S1_SLOTS_PER_FRAME) != 64
#error "lane 1 I2S frame must be 64 BCK per sample (2 slots x 32 bit); see ADR 0018"
#endif
#if XOVER_DAC1_TDM_OFFSET_BCK != (2 * XOVER_TDM_SLOT_BITS)
#error "DAC1 TDM offset must follow two slots for DAC0"
#endif
#if XOVER_DAC1_TDM_OFFSET_BCK >= (XOVER_TDM_SLOT_BITS * XOVER_TDM_SLOTS_PER_FRAME)
#error "DAC1 TDM offset must be inside the lane 0 frame"
#endif

#endif /* BOARD_CONFIG_H */
