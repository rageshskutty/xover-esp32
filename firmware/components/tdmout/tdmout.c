#include "tdmout.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_idf_version.h"
#if ESP_IDF_VERSION_MAJOR != 5 || ESP_IDF_VERSION_MINOR != 5
#error "tdmout requires ESP-IDF v5.5.x"
#endif

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/i2s_tdm.h"
#include "hal/i2s_ll.h"
#include "board_config.h"

_Static_assert(XOVER_SAMPLE_RATE_HZ == 48000, "sample rate must be 48 kHz");
_Static_assert(XOVER_TDM_SLOT_BITS == 32, "slot bits must be 32");
_Static_assert(XOVER_TDM_SLOTS_PER_FRAME == 4, "each lane must have four slots");
_Static_assert(XOVER_TDM_SLOT_MASK == 0x0F, "each lane must enable four slots");
_Static_assert((XOVER_TDM_SLOT_BITS * XOVER_TDM_SLOTS_PER_FRAME) <= I2S_LL_SLOT_FRAME_BIT_MAX,
               "TDM frame exceeds the ESP32-S3 I2S frame limit (I2S_LL_SLOT_FRAME_BIT_MAX); see ADR 0015");

#define TDMOUT_BYTES_PER_SLOT sizeof(int32_t)
#define TDMOUT_FRAME_SIZE_BYTES ((size_t)(XOVER_TDM_SLOTS_PER_FRAME * TDMOUT_BYTES_PER_SLOT))

static i2s_chan_handle_t s_i2s0_tx;
static i2s_chan_handle_t s_i2s1_tx;
static bool s_running;

static i2s_chan_config_t channel_config(i2s_port_t port, i2s_role_t role)
{
    i2s_chan_config_t cfg = I2S_CHANNEL_DEFAULT_CONFIG(port, role);
    cfg.dma_desc_num = 6;
    cfg.dma_frame_num = 240;
    cfg.auto_clear_after_cb = true;
    cfg.auto_clear_before_cb = false;
    cfg.allow_pd = false;
    return cfg;
}

static i2s_tdm_config_t tdm_config(gpio_num_t dout, bool master)
{
    i2s_tdm_config_t cfg = {
        .clk_cfg = I2S_TDM_CLK_DEFAULT_CONFIG(XOVER_SAMPLE_RATE_HZ),
        .slot_cfg = I2S_TDM_PCM_SHORT_SLOT_DEFAULT_CONFIG(
            I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO,
            (i2s_tdm_slot_mask_t)XOVER_TDM_SLOT_MASK),
        .gpio_cfg = {
            .mclk = master ? (gpio_num_t)XOVER_PIN_I2S_MCLK : I2S_GPIO_UNUSED,
            .bclk = (gpio_num_t)XOVER_PIN_I2S_BCLK,
            .ws = (gpio_num_t)XOVER_PIN_I2S_WS,
            .dout = dout,
            .din = I2S_GPIO_UNUSED,
            .invert_flags = {.mclk_inv = false, .bclk_inv = false, .ws_inv = false},
        },
    };
    cfg.clk_cfg.clk_src = I2S_CLK_SRC_PLL_160M;
    cfg.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_384;
    cfg.slot_cfg.total_slot = XOVER_TDM_SLOTS_PER_FRAME;
    return cfg;
}

static void release_channels(void)
{
    if (s_i2s1_tx != NULL) {
        (void)i2s_del_channel(s_i2s1_tx);
        s_i2s1_tx = NULL;
    }
    if (s_i2s0_tx != NULL) {
        (void)i2s_del_channel(s_i2s0_tx);
        s_i2s0_tx = NULL;
    }
    s_running = false;
}

esp_err_t tdmout_init(void)
{
    if (s_i2s0_tx != NULL || s_i2s1_tx != NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    i2s_chan_config_t cfg0 = channel_config(I2S_NUM_0, I2S_ROLE_MASTER);
    esp_err_t ret = i2s_new_channel(&cfg0, &s_i2s0_tx, NULL);
    if (ret != ESP_OK) {
        release_channels();
        return ret;
    }

    i2s_chan_config_t cfg1 = channel_config(I2S_NUM_1, I2S_ROLE_SLAVE);
    ret = i2s_new_channel(&cfg1, &s_i2s1_tx, NULL);
    if (ret != ESP_OK) {
        release_channels();
        return ret;
    }

    i2s_tdm_config_t lane0 = tdm_config((gpio_num_t)XOVER_PIN_I2S_DOUT0, true);
    ret = i2s_channel_init_tdm_mode(s_i2s0_tx, &lane0);
    if (ret != ESP_OK) {
        release_channels();
        return ret;
    }

    i2s_tdm_config_t lane1 = tdm_config((gpio_num_t)XOVER_PIN_I2S_DOUT1, false);
    ret = i2s_channel_init_tdm_mode(s_i2s1_tx, &lane1);
    if (ret != ESP_OK) {
        release_channels();
        return ret;
    }

    /*
     * Slave inputs and master outputs share BCLK/WS pads by GPIO-matrix design.
     * Restore IE+OE after I2S1 init: pad-level dual-direction support still
     * needs the ADR 0015 bench check.
     */
    ret = gpio_set_direction((gpio_num_t)XOVER_PIN_I2S_BCLK, GPIO_MODE_INPUT_OUTPUT);
    if (ret == ESP_OK) {
        ret = gpio_set_direction((gpio_num_t)XOVER_PIN_I2S_WS, GPIO_MODE_INPUT_OUTPUT);
    }
    if (ret != ESP_OK) {
        release_channels();
        return ret;
    }

    s_running = false;
    return ESP_OK;
}

esp_err_t tdmout_start(void)
{
    if (s_i2s0_tx == NULL || s_i2s1_tx == NULL || s_running) {
        return ESP_ERR_INVALID_STATE;
    }

    /* Arm the I2S1 slave before I2S0 starts generating shared BCLK/WS. */
    esp_err_t ret = i2s_channel_enable(s_i2s1_tx);
    if (ret != ESP_OK) {
        return ret;
    }
    ret = i2s_channel_enable(s_i2s0_tx);
    if (ret != ESP_OK) {
        (void)i2s_channel_disable(s_i2s1_tx);
        return ret;
    }
    s_running = true;
    return ESP_OK;
}

esp_err_t tdmout_stop(void)
{
    if (s_i2s0_tx == NULL || s_i2s1_tx == NULL || !s_running) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t ret = i2s_channel_disable(s_i2s0_tx);
    const esp_err_t slave_ret = i2s_channel_disable(s_i2s1_tx);
    if (ret == ESP_OK) {
        ret = slave_ret;
    }
    if (ret == ESP_OK) {
        s_running = false;
    }
    return ret;
}

esp_err_t tdmout_deinit(void)
{
    if (s_i2s0_tx == NULL || s_i2s1_tx == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_running) {
        const esp_err_t stop_ret = tdmout_stop();
        if (stop_ret != ESP_OK) {
            return stop_ret;
        }
    }
    const esp_err_t slave_ret = i2s_del_channel(s_i2s1_tx);
    if (slave_ret != ESP_OK) {
        return slave_ret;
    }
    s_i2s1_tx = NULL;

    const esp_err_t master_ret = i2s_del_channel(s_i2s0_tx);
    if (master_ret == ESP_OK) {
        s_i2s0_tx = NULL;
    }
    return master_ret;
}

esp_err_t tdmout_write(const void *lane0_src, const void *lane1_src, size_t size_bytes,
                       size_t *lane0_bytes_written, size_t *lane1_bytes_written, uint32_t timeout_ms)
{
    if (s_i2s0_tx == NULL || s_i2s1_tx == NULL || !s_running) {
        return ESP_ERR_INVALID_STATE;
    }
    if (lane0_src == NULL || lane1_src == NULL || size_bytes == 0U ||
        (size_bytes % TDMOUT_FRAME_SIZE_BYTES) != 0U) {
        return ESP_ERR_INVALID_ARG;
    }

    const TickType_t ticks = (timeout_ms == UINT32_MAX) ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);
    size_t slave_written = 0U;
    size_t master_written = 0U;

    /* Queue the slave's lane data first, then the clock-generating master lane. */
    esp_err_t ret = i2s_channel_write(s_i2s1_tx, lane1_src, size_bytes, &slave_written, ticks);
    if (ret != ESP_OK) {
        return ret;
    }
    ret = i2s_channel_write(s_i2s0_tx, lane0_src, size_bytes, &master_written, ticks);
    if (lane0_bytes_written != NULL) {
        *lane0_bytes_written = master_written;
    }
    if (lane1_bytes_written != NULL) {
        *lane1_bytes_written = slave_written;
    }
    return ret;
}
