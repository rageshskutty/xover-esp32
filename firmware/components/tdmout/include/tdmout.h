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
#define ESP_ERR_TIMEOUT 0x107
#endif

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Initialize the ADR 0015 dual-lane TDM transmitter:
 * I2S0 master -> DAC0/DAC1, I2S1 slave -> DAC2. Both use four 32-bit
 * slots (128 BCK) at 48 kHz; I2S0 supplies shared BCLK/WS and 384 x fS MCLK.
 */
esp_err_t tdmout_init(void);

/* Enable I2S1 first, then I2S0 so the slave is ready for the master frame clock. */
esp_err_t tdmout_start(void);

/* Disable the master and slave transmitters. */
esp_err_t tdmout_stop(void);

/* Disable and release both I2S transmit channels. */
esp_err_t tdmout_deinit(void);

/*
 * Write matching four-slot frames to both lanes. Each buffer contains
 * size_bytes bytes; size_bytes must be a non-zero multiple of 16.
 * lane0_bytes_written and lane1_bytes_written are optional output pointers.
 */
esp_err_t tdmout_write(const void *lane0_src, const void *lane1_src, size_t size_bytes,
                       size_t *lane0_bytes_written, size_t *lane1_bytes_written, uint32_t timeout_ms);

#ifdef __cplusplus
}
#endif

#endif /* TDMOUT_H */
