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

/* Initialize I2S0 master and I2S1 slave, each with four 32-bit slots (128 BCK). */
esp_err_t tdmout_init(void);
/* Enable I2S1 first, then I2S0 so the slave is ready for shared clocks. */
esp_err_t tdmout_start(void);
esp_err_t tdmout_stop(void);
esp_err_t tdmout_deinit(void);
/* Write one matching four-slot frame stream to each lane; size_bytes is a multiple of 16. */
esp_err_t tdmout_write(const void *lane0_src, const void *lane1_src, size_t size_bytes,
                       size_t *lane0_bytes_written, size_t *lane1_bytes_written, uint32_t timeout_ms);

#ifdef __cplusplus
}
#endif
#endif
