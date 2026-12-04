#ifndef PCM5122_CTL_H
#define PCM5122_CTL_H

#include <stdint.h>

typedef int (*pcm5122_write_fn)(void *ctx, uint8_t addr7, uint8_t reg, uint8_t val);
typedef int (*pcm5122_read_fn)(void *ctx, uint8_t addr7, uint8_t reg, uint8_t *val);
typedef struct { pcm5122_write_fn write; pcm5122_read_fn read; void *ctx; } pcm5122_bus_t;
typedef struct {
    uint8_t fs_class; uint8_t sck_ratio_code; uint16_t bck_per_frame;
    uint8_t clock_error; uint8_t power_state; uint8_t xsmt_level;
} pcm5122_status_t;

int pcm5122_ctl_init_tdm(const pcm5122_bus_t *bus, uint8_t addr7, uint32_t offset_bck);
/* V1-18b: DAC2 on lane 1, plain I2S 32 bit, no offset (pcm5122_i2s_writes). 0 or -1; stops at the
 * first failed write. */
int pcm5122_ctl_init_i2s(const pcm5122_bus_t *bus, uint8_t addr7);
int pcm5122_ctl_read_status(const pcm5122_bus_t *bus, uint8_t addr7, pcm5122_status_t *out);
/* 1 when the DAC reports 48 kHz, SCK = 384 fS, no clock error, run state, and
 * lane_bck_per_frame BCK per frame. The caller derives lane_bck_per_frame from the
 * lane constants in board_config.h: 128 for lane 0 (TDM), 64 for lane 1 (I2S). */
int pcm5122_status_is_running_48k_tdm(const pcm5122_status_t *st, uint16_t lane_bck_per_frame);

#endif /* PCM5122_CTL_H */
