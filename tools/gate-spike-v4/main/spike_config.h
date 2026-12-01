#pragma once
/*
 * GATE-SPIKE v4 configuration (ADR 0018, docs/gate-spike-v4.md).
 * Bench kit only. Not part of the product firmware.
 *
 * Pins are human-only facts (AGENTS S1). Copy spike_pins.example.h to
 * spike_pins.h, check every number against your wiring, and do not commit it.
 */
#include "esp_idf_version.h"
#include "sdkconfig.h"

#if ESP_IDF_VERSION_MAJOR != 5 || ESP_IDF_VERSION_MINOR != 5
#error "gate-spike-v4 requires ESP-IDF v5.5.x"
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
#error "SPIKE_PIN_L0_DOUT not set: I2S0 data pin (human-only pin fact)"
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
#error "SPIKE_PIN_L1_DOUT not set: I2S1 data pin (human-only pin fact)"
#endif

/* 1: each DOUT pad is read back by its own RX through the GPIO matrix.
 * 0: external jumper from DOUTn to DINn, DIN pins from spike_pins.h. */
#ifndef SPIKE4_LOOPBACK_INTERNAL
#define SPIKE4_LOOPBACK_INTERNAL 1
#endif
#if !SPIKE4_LOOPBACK_INTERNAL
#ifndef SPIKE_PIN_L0_DIN
#error "SPIKE_PIN_L0_DIN not set: external loopback needs it in spike_pins.h"
#endif
#ifndef SPIKE_PIN_L1_DIN
#error "SPIKE_PIN_L1_DIN not set: external loopback needs it in spike_pins.h"
#endif
#endif

/* Clock configuration from ADR 0018: identical on both lanes. */
#define SPIKE_SAMPLE_RATE_HZ 48000
#define SPIKE_SLOT_BITS 32
#define SPIKE_SLOTS 4
#define SPIKE_FRAME_BCK (SPIKE_SLOT_BITS * SPIKE_SLOTS)
#define SPIKE_MCLK_MULTIPLE 384
#define SPIKE_SLOT_MASK 0x0F

/* DMA ring. The ring holds exactly one pattern period (SPK_RING_FRAMES). */
#define SPIKE_DMA_DESC_NUM 6U
#define SPIKE_DMA_FRAME_NUM 240U
#define SPIKE_RING_FRAMES (SPIKE_DMA_DESC_NUM * SPIKE_DMA_FRAME_NUM)
#define SPIKE_CHUNK_US ((SPIKE_DMA_FRAME_NUM * 1000000U) / SPIKE_SAMPLE_RATE_HZ)

#define SPIKE_CPU_MHZ ((uint32_t)CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ)

_Static_assert(SPIKE_FRAME_BCK == 128, "frame must be 128 BCK (ADR 0015, ADR 0018)");
_Static_assert(SPIKE_MCLK_MULTIPLE % SPIKE_FRAME_BCK == 0, "master bclk_div must be an integer");
_Static_assert(SPIKE_CHUNK_US == 5000U, "one DMA descriptor is 5 ms at 48 kHz");

/* Start sequence of the baseline mode: 0 enables lane 0 first, 1 lane 1 first. */
#ifndef SPIKE4_START_LANE1_FIRST
#define SPIKE4_START_LANE1_FIRST 0
#endif
/* Which start methods run, in this order. 1 = run it. Run the baseline first: if
 * the gated start hangs the bus, the baseline result is already printed. */
#ifndef SPIKE4_RUN_BASELINE
#define SPIKE4_RUN_BASELINE 1
#endif
#ifndef SPIKE4_RUN_GATED
#define SPIKE4_RUN_GATED 1
#endif
/* Start, soak, stop cycles per mode. Cycle 0 is the cold start. */
#ifndef SPIKE4_CYCLES
#define SPIKE4_CYCLES 10U
#endif
/* Soak time per cycle in ms (at most 8000: cycle-counter deltas must fit 31 bits). */
#ifndef SPIKE4_SOAK_MS
#define SPIKE4_SOAK_MS 2000U
#endif
/* MCPWM capture of both WS rising edges: the lane-to-lane start offset in ns, which the
 * loopback data check cannot see. The capture runs only for the first
 * SPIKE4_WS_WINDOW_MS after the start, because it costs two interrupts per frame. */
#ifndef SPIKE4_WS_CAPTURE
#define SPIKE4_WS_CAPTURE 1
#endif
#define SPIKE4_WS_EDGES 256U
#if SPIKE4_WS_CAPTURE
#define SPIKE4_WS_WINDOW_MS 10U
#else
#define SPIKE4_WS_WINDOW_MS 0U
#endif
#define SPIKE4_TS_MAX 1700U
_Static_assert(SPIKE4_SOAK_MS <= 8000U, "SPIKE4_SOAK_MS too long");
_Static_assert(SPIKE4_SOAK_MS > SPIKE4_WS_WINDOW_MS, "soak must be longer than the WS capture window");
_Static_assert((SPIKE4_SOAK_MS * 1000U) / SPIKE_CHUNK_US + 8U <= SPIKE4_TS_MAX,
               "SPIKE4_TS_MAX too small for SPIKE4_SOAK_MS");

/* Bench thresholds for the PASS/FAIL line. They are NOT product gates and nobody
 * has approved them (AGENTS V3): they only decide what the log calls a pass. */
#ifndef SPIKE4_IVL_JITTER_US
#define SPIKE4_IVL_JITTER_US 200 /* max - min of the 5 ms chunk interval */
#endif
#ifndef SPIKE4_DRIFT_US
#define SPIKE4_DRIFT_US 42 /* lag of last chunk minus lag of first chunk, 2 frames */
#endif
