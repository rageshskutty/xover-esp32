/* HW-pinmap-split (ADR 0035): the header split of board_config.h. Lane 0, I2C and MUTE are on the
 * left dev-board header, lane 1 and the ADC data on the right one (header order from
 * docs/hardware/header-pin-availability.md section 1). The pin guards still reject strapping, flash,
 * PSRAM, USB and console pins (S6). */
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#include "board_config.h"

static int g_fail;

#define CHECK(cond) do { if (!(cond)) { g_fail++; \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

#define NO_GPIO (-1)

/* Header positions 1..22 read from the 3V3 end; NO_GPIO marks power, reset and UART labels. */
static const int k_left[] = {NO_GPIO, NO_GPIO, NO_GPIO, 4, 5, 6, 7, 15, 16, 17, 18, 8, 3, 46, 9, 10, 11, 12,
                             13, 14, NO_GPIO, NO_GPIO};
static const int k_right[] = {NO_GPIO, NO_GPIO, NO_GPIO, 1, 2, 42, 41, 40, 39, 38, 37, 36, 35, 0, 45, 48, 47,
                              21, 20, 19, NO_GPIO, NO_GPIO};

#define HEADER_PINS (sizeof k_left / sizeof k_left[0])

/* 1-based header position of a GPIO, 0 if it is not on that header. */
static size_t pos(const int *hdr, int gpio)
{
    for (size_t i = 0U; i < HEADER_PINS; i++) {
        if (hdr[i] == gpio) {
            return i + 1U;
        }
    }
    return 0U;
}

static void test_left_side(void)
{
    const int left[] = {XOVER_PIN_I2S_MCLK, XOVER_PIN_I2S_BCLK, XOVER_PIN_I2S_WS, XOVER_PIN_I2S_DOUT,
                        XOVER_PIN_I2C_SDA, XOVER_PIN_I2C_SCL, XOVER_PIN_DAC_MUTE_N};
    for (size_t i = 0U; i < sizeof left / sizeof left[0]; i++) {
        CHECK(pos(k_left, left[i]) != 0U);
        CHECK(pos(k_right, left[i]) == 0U);
        /* one bundle: consecutive header positions, lane 0 first */
        CHECK(pos(k_left, left[i]) == pos(k_left, XOVER_PIN_I2S_MCLK) + i);
    }
}

static void test_right_side(void)
{
    const int right[] = {XOVER_PIN_I2S1_MCLK, XOVER_PIN_I2S1_BCLK, XOVER_PIN_I2S1_WS, XOVER_PIN_I2S1_DOUT,
                         XOVER_PIN_PCM1808_DOUT};
    for (size_t i = 0U; i < sizeof right / sizeof right[0]; i++) {
        CHECK(pos(k_right, right[i]) != 0U);
        CHECK(pos(k_left, right[i]) == 0U);
        CHECK(pos(k_right, right[i]) == pos(k_right, XOVER_PIN_I2S1_MCLK) + i);
    }
    CHECK(pos(k_right, XOVER_PIN_ADMIN_LED) != 0U);
}

static void test_guards_reject(void)
{
    const int bad[] = {0, 3, 45, 46, 19, 20, 26, 32, 35, 36, 37, 43, 44};
    for (size_t i = 0U; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK(XOVER_PIN_BAD_FOR_SIGNAL(bad[i]));
    }
    const int good[] = {1, 2, 4, 5, 6, 7, 15, 16, 17, 21, 40, 41, 42};
    for (size_t i = 0U; i < sizeof good / sizeof good[0]; i++) {
        CHECK(!XOVER_PIN_BAD_FOR_SIGNAL(good[i]));
    }
}

int main(void)
{
    test_left_side();
    test_right_side();
    test_guards_reject();
    if (g_fail != 0) {
        printf("test_board_pins: %d failure(s)\n", g_fail);
        return 1;
    }
    printf("test_board_pins: all passed\n");
    return 0;
}
