/* V1-31 LOOPBACK-DSP: meter and ramp envelope (pure C). */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "loopback_dsp_meter.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

#define FRAMES 48000U
#define AMP 1073741824.0
#define PI 3.14159265358979323846
#define WIN 48U
#define RAMP_FRAMES 1000U
#define STEADY 1000000
#define N_WIN 60U
#define QUIET_WIN 5U

static int32_t g_l0[FRAMES * 4U];
static int32_t g_l1[FRAMES * 2U];
static lbdsp_meter_t g_m;

static int32_t sine(uint32_t i, double amp)
{
    return (int32_t)lrint(amp * sin(2.0 * PI * (double)((i * 1000U) % 48000U) / 48000.0));
}

static int test_levels(void)
{
    lbdsp_meter_reset(&g_m);
    CHECK(lbdsp_meter_level_db(&g_m, 0U) == -200.0);
    memset(g_l0, 0, sizeof(g_l0));
    lbdsp_meter_add(&g_m, 0U, g_l0, FRAMES);
    CHECK(lbdsp_meter_level_db(&g_m, 1U) == -200.0);

    lbdsp_meter_reset(&g_m);
    for (uint32_t i = 0U; i < FRAMES; i++) {
        g_l0[(i * 4U) + 1U] = sine(i, AMP);
    }
    lbdsp_meter_add(&g_m, 0U, g_l0, FRAMES);
    CHECK(fabs(lbdsp_meter_level_db(&g_m, 1U) - (-6.0206)) < 0.01);
    CHECK(lbdsp_meter_level_db(&g_m, 0U) == -200.0);
    CHECK(g_m.peak[1] >= 1073741823 && g_m.peak[1] <= 1073741824);
    CHECK(lbdsp_meter_level_db(&g_m, 6U) == -200.0);

    lbdsp_meter_reset(&g_m);
    for (uint32_t i = 0U; i < FRAMES; i++) {
        g_l1[(i * 2U) + 0U] = sine(i, AMP);
        g_l1[(i * 2U) + 1U] = -sine(i, AMP / 2.0);
    }
    lbdsp_meter_add(&g_m, 1U, g_l1, FRAMES);
    CHECK(fabs(lbdsp_meter_level_db(&g_m, 4U) - (-6.0206)) < 0.01);
    CHECK(fabs(lbdsp_meter_level_db(&g_m, 5U) - (-12.0412)) < 0.01);
    CHECK(lbdsp_meter_level_db(&g_m, 0U) == -200.0);
    return 0;
}

static int test_ramp(void)
{
    int32_t up[N_WIN];
    int32_t down[N_WIN];
    for (uint32_t w = 0U; w < N_WIN; w++) {
        up[w] = 0;
        down[w] = STEADY;
        if (w >= QUIET_WIN) {
            const uint32_t start_frame = (w - QUIET_WIN) * WIN;
            const uint32_t end_frame = start_frame + WIN;
            up[w] = (end_frame >= RAMP_FRAMES) ? STEADY : (int32_t)((uint64_t)STEADY * end_frame / RAMP_FRAMES);
            down[w] = (start_frame >= RAMP_FRAMES)
                          ? 0
                          : (int32_t)((uint64_t)STEADY * (RAMP_FRAMES - start_frame) / RAMP_FRAMES);
        }
    }
    const int32_t u = lbdsp_ramp_ms(up, N_WIN, STEADY, true);
    CHECK(u == 20 || u == 21);
    const int32_t d = lbdsp_ramp_ms(down, N_WIN, STEADY, false);
    CHECK(d == 20 || d == 21);

    int32_t flat[N_WIN];
    for (uint32_t w = 0U; w < N_WIN; w++) {
        flat[w] = STEADY;
    }
    CHECK(lbdsp_ramp_ms(flat, N_WIN, STEADY, true) == -1);
    CHECK(lbdsp_ramp_ms(flat, N_WIN, STEADY, false) == -1);
    CHECK(lbdsp_ramp_ms(NULL, N_WIN, STEADY, true) == -1);
    return 0;
}

int main(void)
{
    if (test_levels() != 0 || test_ramp() != 0) {
        return 1;
    }
    printf("PASS: test_loopback_dsp_meter\n");
    return 0;
}
