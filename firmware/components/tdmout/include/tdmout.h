#ifndef TDMOUT_H
#define TDMOUT_H

#include <stddef.h>
#include <stdint.h>

#if defined(ESP_PLATFORM)
#include "esp_err.h"
#else
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_NOT_SUPPORTED 0x106
#define ESP_ERR_TIMEOUT 0x107
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* Number of I2S lanes driven by this component. */
#define TDMOUT_LANE_COUNT 2U

/* Bytes per frame on lane 0: 4 slots x 32 bit = 16 bytes. */
#define TDMOUT_LANE0_FRAME_BYTES 16U

/* Bytes per frame on lane 1: 2 slots x 32 bit = 8 bytes. */
#define TDMOUT_LANE1_FRAME_BYTES 8U

/*
 * Initialize both I2S master TX lanes and the I2S1 RX channel.
 *
 * Lane 0 (I2S0): 4-slot TDM, 4 x 32 bit = 128 BCK per frame, MCLK 18.432 MHz
 * (384 x fS, UNVERIFIED), BCLK 6.144 MHz (UNVERIFIED). Carries DAC0 + DAC1.
 * Lane 1 (I2S1): plain I2S (Philips), 2 slots x 32 bit = 64 BCK per frame,
 * MCLK 18.432 MHz (384 x fS, UNVERIFIED), BCLK 3.072 MHz (UNVERIFIED).
 * Carries DAC2. The I2S1 RX channel is allocated as a TX+RX pair with lane 1
 * TX and initialised with the same clock and slot configuration; its data in
 * pin is XOVER_PIN_PCM1808_DOUT (T42, PCM1808 aux ADC as I2S slave). Full
 * duplex master RX+TX on I2S1 at 64 BCK is UNVERIFIED (ADR 0018, ADR 0020).
 *
 * Both lanes must be started (see tdmout_start) before writing.
 * May be called from any task; only one caller may hold the module.
 * Returns ESP_OK on success, ESP_ERR_INVALID_STATE if already initialized,
 * or the underlying ESP-IDF error. On failure all allocated resources are
 * released.
 */
esp_err_t tdmout_init(void);

/*
 * Start both I2S TX channels, then the I2S1 RX channel.
 *
 * Preloads both TX DMA rings with silence, then enables lane 0 (I2S0) and
 * immediately lane 1 (I2S1) with nothing in between. Only after both TX
 * channels run is the I2S1 RX channel enabled, so the ADC sees live clocks.
 * Must be called from the single DSP task on core 1; the caller must have the
 * output ramped to zero before the call (AGENTS S7). This function does not
 * ramp and does not check the calling core or task.
 * Returns ESP_OK when all channels are running, ESP_ERR_INVALID_STATE if not
 * initialized or already running, or the first ESP-IDF error encountered (a
 * failed RX enable disables both TX channels again).
 */
esp_err_t tdmout_start(void);

/*
 * Stop the I2S1 RX channel, then both I2S TX channels (lane 0 then lane 1;
 * all are attempted).
 *
 * The caller must have the output ramped to zero before the call (AGENTS S7);
 * this function does not ramp. Must be called from the single DSP task on
 * core 1. Stop the audiosrc producer first (audiosrc_stop).
 * Returns ESP_OK when all channels stopped, ESP_ERR_INVALID_STATE if not
 * initialized or not running, or the first ESP-IDF error (in which case the
 * module remains in the running state so the caller may retry).
 */
esp_err_t tdmout_stop(void);

/*
 * Stop (if running) and release every I2S channel handle (TX0, TX1, RX1).
 *
 * May be called from any task after the DSP task has stopped producing audio.
 * Returns ESP_OK on success, ESP_ERR_INVALID_STATE if not initialized, or the
 * first ESP-IDF delete error.
 */
esp_err_t tdmout_deinit(void);

/*
 * Write interleaved 32-bit frames to one lane's TX DMA ring.
 *
 * lane 0 expects frames of 4 x int32 (16 bytes); lane 1 expects frames of
 * 2 x int32 (8 bytes). size_bytes must be a non-zero multiple of the lane's
 * frame size. Blocking call; timeout_ms is milliseconds or UINT32_MAX for
 * portMAX_DELAY. bytes_written is optional. No heap use.
 * May be called from the single DSP task on core 1 while both lanes run.
 * Returns ESP_OK on success, ESP_ERR_INVALID_STATE if not initialized or not
 * running, ESP_ERR_INVALID_ARG on bad lane/src/size, or ESP_ERR_TIMEOUT.
 */
esp_err_t tdmout_write(uint32_t lane, const void *src, size_t size_bytes, size_t *bytes_written,
                       uint32_t timeout_ms);

/*
 * Read raw 32-bit I2S slots from the I2S1 RX channel (T42, PCM1808).
 *
 * Each slot holds 24-bit signed PCM in bits 31:8 and padding in bits 7:0;
 * slots alternate left, right. Convert with pcm1808_slot_to_s32() (audiosrc).
 * The I2S handle stays private to this component.
 *
 * dst must be 4-byte aligned and max_bytes a non-zero multiple of 4. The call
 * blocks up to timeout_ms milliseconds (passed to the driver as is; do not
 * pass UINT32_MAX). On ESP_ERR_TIMEOUT *bytes_read may still be non-zero: that
 * data is valid and the caller must use it. *bytes_read is set to 0 on entry.
 * Intended for the audiosrc producer task on core 0; it must not run on the
 * DSP task. No heap use.
 *
 * Returns ESP_OK, ESP_ERR_INVALID_ARG (NULL pointer, bad size or alignment),
 * ESP_ERR_INVALID_STATE (not initialized or not running), ESP_ERR_TIMEOUT, or
 * an I2S driver error.
 */
esp_err_t tdmout_lane1_rx_read(void *dst, size_t max_bytes, size_t *bytes_read, uint32_t timeout_ms);

/*
 * Read raw 32-bit I2S slots from the lane 0 RX channel (ADR 0024, loopback
 * self-tests only). Same contract and argument checks as
 * tdmout_lane1_rx_read. In a build without CONFIG_XOVER_BRINGUP_MODE_LOOPBACK,
 * CONFIG_XOVER_BRINGUP_MODE_LOOPBACK_DSP or CONFIG_XOVER_BRINGUP_MODE_LOOPBACK_USB it returns
 * ESP_ERR_NOT_SUPPORTED after the argument checks.
 */
esp_err_t tdmout_lane0_rx_read(void *dst, size_t max_bytes, size_t *bytes_read, uint32_t timeout_ms);

#ifdef __cplusplus
}
#endif

#endif /* TDMOUT_H */
