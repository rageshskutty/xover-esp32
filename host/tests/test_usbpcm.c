/* V2-10a USB speaker sample helpers (ADR 0031): S24_3LE unpack, start-up gate, host volume ramp.
 * Analytic checks: sign extension at the 24-bit limits, the gate's drop and re-prime, the ramp
 * meets S7 (>= 5 ms down, >= 20 ms up at 48 kHz) and never raises the level (attenuation only). */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "usbpcm.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

#define FS_HZ          48000U
#define S7_DOWN_FRAMES (FS_HZ * 5U / 1000U)
#define S7_UP_FRAMES   (FS_HZ * 20U / 1000U)
#define LEVEL          294U
#define CHUNK          64U
#define S24_MAX        8388607
#define S24_MIN        (-8388608)
#define RUN_FRAMES     2000U

static int test_unpack(void)
{
    /* L = +max, R = min; L = -1, R = +1; L = 0x123456, R = -0x123456 */
    static const uint8_t src[] = {
        0xFF, 0xFF, 0x7F, 0x00, 0x00, 0x80,
        0xFF, 0xFF, 0xFF, 0x01, 0x00, 0x00,
        0x56, 0x34, 0x12, 0xAA, 0xCB, 0xED,
    };
    int32_t lr[6];
    CHECK(usbpcm_unpack_s24le(src, 3U, lr) == 3U);
    CHECK(lr[0] == S24_MAX && lr[1] == S24_MIN);
    CHECK(lr[2] == -1 && lr[3] == 1);
    CHECK(lr[4] == 0x123456 && lr[5] == -0x123456);
    CHECK(usbpcm_unpack_s24le(NULL, 3U, lr) == 0U);
    CHECK(usbpcm_unpack_s24le(src, 3U, NULL) == 0U);
    CHECK(USBPCM_BYTES_PER_FRAME == 6U);
    return 0;
}

static int test_gate(void)
{
    usbpcm_gate_t g;
    size_t drop = 99U;
    usbpcm_gate_reset(&g);
    /* below the level: silence, nothing dropped */
    CHECK(usbpcm_gate_plan(&g, LEVEL - 1U, CHUNK, LEVEL, &drop) == 0U && drop == 0U && !g.primed);
    /* at a full FIFO: drop down to the level once, then read */
    CHECK(usbpcm_gate_plan(&g, 3U * LEVEL, CHUNK, LEVEL, &drop) == CHUNK && drop == 2U * LEVEL && g.primed);
    /* primed: read what is wanted, no drop */
    CHECK(usbpcm_gate_plan(&g, LEVEL, CHUNK, LEVEL, &drop) == CHUNK && drop == 0U);
    /* underrun: play what is left, close the gate */
    CHECK(usbpcm_gate_plan(&g, 10U, CHUNK, LEVEL, &drop) == 10U && !g.primed);
    /* closed again: waits for the level */
    CHECK(usbpcm_gate_plan(&g, 100U, CHUNK, LEVEL, &drop) == 0U);
    /* parameters */
    CHECK(usbpcm_gate_plan(NULL, LEVEL, CHUNK, LEVEL, &drop) == 0U);
    CHECK(usbpcm_gate_plan(&g, LEVEL, CHUNK, LEVEL, NULL) == 0U);
    CHECK(usbpcm_gate_plan(&g, LEVEL, CHUNK, 0U, &drop) == 0U);
    return 0;
}

/* Runs n frames of constant dc through the gain; returns the frames until left first equals
 * `to` (+1, the gain moves on the first frame), 0 if never. Checks monotonic, no jump. */
static size_t ramp(usbpcm_gain_t *g, int32_t dc, int32_t to, int *bad)
{
    static int32_t lr[2U * RUN_FRAMES];
    for (size_t i = 0U; i < RUN_FRAMES; ++i) {
        lr[2U * i] = dc;
        lr[(2U * i) + 1U] = dc;
    }
    usbpcm_gain_apply(g, lr, RUN_FRAMES);
    size_t at = 0U;
    for (size_t i = 1U; i < RUN_FRAMES; ++i) {
        const int32_t d = lr[2U * i] - lr[2U * (i - 1U)];
        if (labs((long)d) > (long)(dc / (int32_t)S7_DOWN_FRAMES) || lr[2U * i] != lr[(2U * i) + 1U]) {
            *bad = 1;
        }
    }
    for (size_t i = 0U; i < RUN_FRAMES; ++i) {
        if (lr[2U * i] == to) {
            at = i + 1U;
            break;
        }
    }
    return at;
}

static int test_gain(void)
{
    usbpcm_gain_t g;
    int bad = 0;
    usbpcm_gain_init(&g);
    CHECK(g.cur == 1.0f && g.target == 1.0f);
    /* unity passes the signal unchanged */
    int32_t one[2] = { S24_MAX, S24_MIN };
    usbpcm_gain_apply(&g, one, 1U);
    CHECK(one[0] == S24_MAX && one[1] == S24_MIN);

    /* mute: ramp down over USBPCM_RAMP_FRAMES (>= 5 ms) to exactly 0 */
    usbpcm_gain_set(&g, 0.0f);
    const size_t down = ramp(&g, 4000000, 0, &bad);
    printf("usb volume ramp down %zu frames (S7 needs >= %u)\n", down, S7_DOWN_FRAMES);
    CHECK(!bad && down >= S7_DOWN_FRAMES && down == USBPCM_RAMP_FRAMES);
    /* unmute: ramp up (>= 20 ms) */
    usbpcm_gain_set(&g, 1.0f);
    const size_t up = ramp(&g, 4000000, 4000000, &bad);
    printf("usb volume ramp up %zu frames (S7 needs >= %u)\n", up, S7_UP_FRAMES);
    CHECK(!bad && up >= S7_UP_FRAMES && up == USBPCM_RAMP_FRAMES);

    /* attenuation only: targets above 1, negative or NaN are clamped */
    usbpcm_gain_set(&g, 4.0f);
    CHECK(g.target == 1.0f);
    usbpcm_gain_set(&g, -1.0f);
    CHECK(g.target == 0.0f);
    usbpcm_gain_set(&g, NAN);
    CHECK(g.target == 0.0f);
    usbpcm_gain_apply(NULL, one, 1U);
    usbpcm_gain_apply(&g, NULL, 1U);
    return 0;
}

static int test_volume(void)
{
    CHECK(usbpcm_vol_clamp(0) == 0);
    CHECK(usbpcm_vol_clamp(10 * 256) == 0);                  /* never above 0 dB */
    CHECK(usbpcm_vol_clamp(-90 * 256) == -60 * 256);         /* floor -60 dB */
    CHECK(usbpcm_vol_clamp(-6 * 256) == -6 * 256);
    CHECK(usbpcm_vol_clamp(-6 * 256 - 100) == -6 * 256);     /* -6.39 dB -> -6 dB */
    CHECK(usbpcm_vol_clamp(-6 * 256 - 200) == -7 * 256);     /* -6.78 dB -> -7 dB */
    CHECK(usbpcm_vol_clamp(INT16_MIN) == -60 * 256);
    CHECK(usbpcm_vol_clamp(INT16_MAX) == 0);
    CHECK(fabsf(usbpcm_vol_lin(0, false) - 1.0f) <= 1e-6f);
    CHECK(fabsf(usbpcm_vol_lin(-20 * 256, false) - 0.1f) <= 1e-6f);
    CHECK(fabsf(usbpcm_vol_lin(-60 * 256, false) - 0.001f) <= 1e-7f);
    CHECK(usbpcm_vol_lin(0, true) == 0.0f);
    CHECK(usbpcm_vol_lin(INT16_MAX, false) <= 1.0f);
    return 0;
}

int main(void)
{
    if (test_unpack() || test_gate() || test_gain() || test_volume()) {
        return 1;
    }
    printf("test_usbpcm: PASS\n");
    return 0;
}
