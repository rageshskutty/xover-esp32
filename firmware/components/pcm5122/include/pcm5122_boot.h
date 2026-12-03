#ifndef PCM5122_BOOT_H
#define PCM5122_BOOT_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

typedef struct {
    int sda_gpio, scl_gpio; uint32_t i2c_hz;
    uint8_t addr[3];             /* DAC0, DAC1, DAC2 */
    uint32_t tdm_offset_bck[2];  /* DAC0, DAC1 */
    uint16_t lane_bck[3];        /* 128, 128, 64 */
    bool init_dac2;              /* false until H-Q14 records the I2S AFMT code */
} pcm5122_boot_cfg_t;

/* Creates the I2C master bus (internal pull-ups off), adds three devices, runs
 * pcm5122_ctl_init_tdm for DAC0 and DAC1. DAC2 is skipped while init_dac2 is false. */
esp_err_t pcm5122_boot_init(const pcm5122_boot_cfg_t *cfg);

/* Reads status of DAC i and returns pcm5122_status_is_running_48k_tdm(st, lane_bck[i]). */
esp_err_t pcm5122_boot_running(uint8_t i, bool *running);

#endif /* PCM5122_BOOT_H */
