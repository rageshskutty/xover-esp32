#include "audiosrc_tone.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>

#define TONE_FS_HZ 48000U
#define TONE_MAX_FREQ_HZ 20000U
#define TONE_MIN_DBFS (-120.0F)
#define TONE_FULL_SCALE_24 8388607.0F
#define TONE_DB_PER_DECADE 20.0F
#define TONE_TWO_PI 6.28318530717958647692F

int audiosrc_tone_fill(audiosrc_frame_t *f, size_t n, uint32_t freq_hz, float level_dbfs, uint32_t start)
{
    if ((f == NULL && n > 0U) || freq_hz > TONE_MAX_FREQ_HZ || !isfinite(level_dbfs) ||
        level_dbfs > AUDIOSRC_TONE_MAX_DBFS || level_dbfs < TONE_MIN_DBFS) {
        return -1;
    }
    if (freq_hz == 0U) {
        for (size_t i = 0U; i < n; i++) {
            f[i].left = 0;
            f[i].right = 0;
        }
        return 0;
    }
    const float amp = powf(10.0F, level_dbfs / TONE_DB_PER_DECADE) * TONE_FULL_SCALE_24;
    for (size_t i = 0U; i < n; i++) {
        const uint64_t k = (uint64_t)start + (uint64_t)i;
        const uint32_t phase = (uint32_t)((k * (uint64_t)freq_hz) % (uint64_t)TONE_FS_HZ);
        const float s = sinf(TONE_TWO_PI * (float)phase / (float)TONE_FS_HZ);
        const int32_t v = (int32_t)lrintf(amp * s);
        f[i].left = v;
        f[i].right = v;
    }
    return 0;
}
