#pragma once
/*
 * GATE-SPIKE two-master configuration (ADR 0018, docs/gate-spike-two-master.md).
 * Bench kit only. Not part of the product firmware.
 *
 * Pins are human-only facts (AGENTS S1). Copy spike_pins.example.h to
 * spike_pins.h, check every number against your wiring, and do not commit it.
 */
#include "esp_idf_version.h"

#if ESP_IDF_VERSION_MAJOR != 5 || ESP_IDF_VERSION_MINOR != 5
#error "gate-spike-two-master requires ESP-IDF v5.5.x"
#endif

#if __has_include("spike_pins.h")
#include "spike_pins.h"
#endif

#ifndef SPIKE_PIN_L0_MCLK
#error "SPIKE_PIN_L0_MCLK not set: define it in spike_pins.h (human-only pin fact)"
#endif
#ifndef SPIKE_PIN_L0_BCLK
#error "SPIKE_PIN_L0_BCLK not set: define it in spike_pins.h (human-only pin fact)"
#endif
#ifndef SPIKE_PIN_L0_WS
#error "SPIKE_PIN_L0_WS not set: define it in spike_pins.h (human-only pin fact)"
#endif
#ifndef SPIKE_PIN_L0_DOUT
#error "SPIKE_PIN_L0_DOUT not set: I2S0 data pin, carries DAC0 and DAC1 in the product"
#endif
#ifndef SPIKE_PIN_L1_MCLK
#error "SPIKE_PIN_L1_MCLK not set: define it in spike_pins.h (human-only pin fact)"
#endif
#ifndef SPIKE_PIN_L1_BCLK
#error "SPIKE_PIN_L1_BCLK not set: define it in spike_pins.h (human-only pin fact)"
#endif
#ifndef SPIKE_PIN_L1_WS
#error "SPIKE_PIN_L1_WS not set: define it in spike_pins.h (human-only pin fact)"
#endif
#ifndef SPIKE_PIN_L1_DOUT
#error "SPIKE_PIN_L1_DOUT not set: I2S1 data pin, carries DAC2 in the product (XOVER_PIN_I2S_DOUT2)"
#endif

/* Configuration from ADR 0018: identical on both lanes. */
#define SPIKE_SAMPLE_RATE_HZ 48000
#define SPIKE_SLOT_BITS 32
#define SPIKE_SLOTS 4
#define SPIKE_FRAME_BCK (SPIKE_SLOT_BITS * SPIKE_SLOTS)
#define SPIKE_MCLK_MULTIPLE 384
#define SPIKE_BCLK_HZ (SPIKE_SAMPLE_RATE_HZ * SPIKE_FRAME_BCK)
#define SPIKE_MCLK_HZ (SPIKE_SAMPLE_RATE_HZ * SPIKE_MCLK_MULTIPLE)
/* One sample period in microseconds, as an integer for the log. */
#define SPIKE_SAMPLE_PERIOD_US_X1000 20833

_Static_assert(SPIKE_FRAME_BCK == 128, "frame must be 128 BCK (ADR 0015, ADR 0018)");
_Static_assert(SPIKE_MCLK_MULTIPLE == 384, "mclk_multiple must be 384 (ADR 0018)");
_Static_assert(SPIKE_MCLK_MULTIPLE % SPIKE_FRAME_BCK == 0, "master bclk_div must be an integer");

/* Overridable for the bench. Record whatever you used in docs/bringup-log.md. */
#ifndef SPIKE_SLOT_MASK
#define SPIKE_SLOT_MASK 0x0F
#endif
/* 0: enable lane 0 (I2S0) first. 1: enable lane 1 (I2S1) first.
 * Run both and record the result; the order sets the sign of the phase offset. */
#ifndef SPIKE_START_LANE1_FIRST
#define SPIKE_START_LANE1_FIRST 0
#endif
/* Disable and re-enable both lanes this many times to see the skew spread.
 * Cycle 0 is the cold start and is the one that matters most. */
#ifndef SPIKE_START_CYCLES
#define SPIKE_START_CYCLES 20
#endif
/* Rate-equality window in seconds (ADR 0018 asks for 10 s). */
#ifndef SPIKE_RATE_WINDOW_S
#define SPIKE_RATE_WINDOW_S 10
#endif
