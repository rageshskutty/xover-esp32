#ifndef PCM5122_REGS_H
#define PCM5122_REGS_H

#include <stdint.h>

#define PCM5122_REG_PAGE_SELECT 0x00U
#define PCM5122_REG_AUDIO_FORMAT 0x28U
#define PCM5122_REG_AUDIO_OFFSET 0x29U

/* Page 0 / Register 40 (0x28): AFMT bits 5:4 (00 I2S, 01 TDM/DSP, 10 RTJ, 11 LTJ), ALEN bits 1:0
 * (00 16, 01 20, 10 24, 11 32 bits); reset 0x02 (I2S, 24 bits). TI SLAS763C, Table 83, p. 82.
 * Page 0 / Register 41 (0x29): AOFS, offset in BCK from the frame start; reset 0. Table 84, p. 83. */
#define PCM5122_AFMT_I2S 0x00U
#define PCM5122_AFMT_TDM_DSP 0x01U
#define PCM5122_ALEN_32BIT 0x03U
#define PCM5122_AFMT_SHIFT 4U
#define PCM5122_AOFS_NONE 0x00U

#define PCM5122_AUDIO_FORMAT_TDM_32 \
    ((PCM5122_AFMT_TDM_DSP << PCM5122_AFMT_SHIFT) | PCM5122_ALEN_32BIT)
/* DAC2 on lane 1 (ADR 0018 L1-B): plain I2S, 2 x 32-bit slots, 64 BCK per frame. */
#define PCM5122_AUDIO_FORMAT_I2S_32 \
    ((PCM5122_AFMT_I2S << PCM5122_AFMT_SHIFT) | PCM5122_ALEN_32BIT)

#define PCM5122_TDM_WRITE_COUNT 3U
#define PCM5122_TDM_OFFSET_MAX 255U
#define PCM5122_I2S_WRITE_COUNT 3U

typedef struct {
    uint8_t reg;
    uint8_t val;
} pcm5122_reg_write_t;

int pcm5122_tdm_writes(
    uint32_t offset_bck,
    pcm5122_reg_write_t out[PCM5122_TDM_WRITE_COUNT]
);

/* Page select 0, Reg 0x28 = I2S 32 bit, Reg 0x29 = 0. -1 if out is NULL. */
int pcm5122_i2s_writes(pcm5122_reg_write_t out[PCM5122_I2S_WRITE_COUNT]);

#endif /* PCM5122_REGS_H */
