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
#include "driver/i2s_tdm.h"
#include "driver/i2s_std.h"
#include "hal/i2s_ll.h"

#include "board_config.h"
#include "tdm_pack.h"

_Static_assert(XOVER_SAMPLE_RATE_HZ == 48000, "sample rate must be 48 kHz");

_Static_assert(XOVER_TDM_SLOT_BITS == 32, "lane 0 slot bits must be 32");
_Static_assert(XOVER_TDM_SLOTS_PER_FRAME == 4, "lane 0 slots per frame must be 4");
_Static_assert(XOVER_TDM_SLOT_MASK == 0x0F, "lane 0 slot mask must be 0x0F");
_Static_assert((XOVER_TDM_SLOT_BITS * XOVER_TDM_SLOTS_PER_FRAME) <= I2S_LL_SLOT_FRAME_BIT_MAX,
               "TDM frame exceeds the ESP32-S3 I2S frame limit (I2S_LL_SLOT_FRAME_BIT_MAX); see ADR 0015");

_Static_assert(XOVER_I2S1_SLOT_BITS == 32, "lane 1 slot bits must be 32");
_Static_assert(XOVER_I2S1_SLOTS_PER_FRAME == 2, "lane 1 slots per frame must be 2");
_Static_assert((XOVER_I2S1_SLOT_BITS * XOVER_I2S1_SLOTS_PER_FRAME) <= I2S_LL_SLOT_FRAME_BIT_MAX,
               "lane 1 frame exceeds the ESP32-S3 I2S frame limit (I2S_LL_SLOT_FRAME_BIT_MAX); see ADR 0018");

_Static_assert(TDM_PACK_LANE0_SLOTS == XOVER_TDM_SLOTS_PER_FRAME, "tdm_pack lane 0 slot count mismatch");
_Static_assert(TDM_PACK_LANE1_SLOTS == XOVER_I2S1_SLOTS_PER_FRAME, "tdm_pack lane 1 slot count mismatch");

_Static_assert(TDMOUT_LANE_COUNT == 2U, "lane count must be 2");
_Static_assert(TDMOUT_LANE0_FRAME_BYTES == (XOVER_TDM_SLOTS_PER_FRAME * sizeof(int32_t)),
               "lane 0 frame bytes mismatch");
_Static_assert(TDMOUT_LANE1_FRAME_BYTES == (XOVER_I2S1_SLOTS_PER_FRAME * sizeof(int32_t)),
               "lane 1 frame bytes mismatch");
_Static_assert(TDMOUT_LANE1_FRAME_BYTES <= TDMOUT_LANE0_FRAME_BYTES,
               "shared silence buffer is sized for the larger (lane 0) frame");

#define TDMOUT_LANE0 0U
#define TDMOUT_LANE1 1U

#define TDMOUT_DMA_DESC_NUM 6U
#define TDMOUT_DMA_FRAME_NUM 240U
#define TDMOUT_INTR_PRIORITY 0

_Static_assert(TDMOUT_DMA_DESC_NUM > 0U, "DMA descriptor count must be positive");
_Static_assert(TDMOUT_DMA_FRAME_NUM > 0U, "DMA frame count must be positive");

/* Derived clock facts, UNVERIFIED. Driver default bclk dividers from PLL_160M
 * and MCLK 384 x fS (18.432 MHz, UNVERIFIED): lane 0 bclk_div 3 (6.144 MHz,
 * UNVERIFIED), lane 1 bclk_div 6 (3.072 MHz, UNVERIFIED). Do not configure
 * bclk_div here; the driver computes it. */

#define TDMOUT_LANE0_WORDS_PER_FRAME (TDMOUT_LANE0_FRAME_BYTES / sizeof(int32_t))
#define TDMOUT_SILENCE_WORDS (TDMOUT_DMA_FRAME_NUM * TDMOUT_LANE0_WORDS_PER_FRAME)

static i2s_chan_handle_t s_tx_chan[TDMOUT_LANE_COUNT] = {NULL, NULL};
static i2s_chan_handle_t s_rx_chan1 = NULL;
#if defined(CONFIG_XOVER_BRINGUP_MODE_LOOPBACK)
static i2s_chan_handle_t s_rx_chan0 = NULL;
#endif
static bool s_initialized = false;
static bool s_running = false;

/* One DMA ring's worth of silence for the largest lane. Used for both lanes'
 * preload; lane 1 is smaller, so the tail of the buffer is simply not read. */
static const int32_t s_silence[TDMOUT_SILENCE_WORDS] = {0};

static size_t tdmout_frame_bytes(uint32_t lane)
{
    return (lane == TDMOUT_LANE0) ? (size_t)TDMOUT_LANE0_FRAME_BYTES : (size_t)TDMOUT_LANE1_FRAME_BYTES;
}

static void tdmout_release_handles(void)
{
    for (uint32_t i = 0U; i < TDMOUT_LANE_COUNT; ++i) {
        if (s_tx_chan[i] != NULL) {
            (void)i2s_del_channel(s_tx_chan[i]);
            s_tx_chan[i] = NULL;
        }
    }
    if (s_rx_chan1 != NULL) {
        (void)i2s_del_channel(s_rx_chan1);
        s_rx_chan1 = NULL;
    }
#if defined(CONFIG_XOVER_BRINGUP_MODE_LOOPBACK)
    if (s_rx_chan0 != NULL) {
        (void)i2s_del_channel(s_rx_chan0);
        s_rx_chan0 = NULL;
    }
#endif
}

static i2s_chan_config_t tdmout_make_chan_cfg(i2s_port_t id)
{
    return (i2s_chan_config_t){
        .id = id,
        .role = I2S_ROLE_MASTER,
        .dma_desc_num = TDMOUT_DMA_DESC_NUM,
        .dma_frame_num = TDMOUT_DMA_FRAME_NUM,
        .auto_clear_after_cb = true,
        .auto_clear_before_cb = false,
        .allow_pd = false,
        .intr_priority = TDMOUT_INTR_PRIORITY,
    };
}

static esp_err_t tdmout_preload_lane(uint32_t lane)
{
    const size_t chunk_bytes = (size_t)TDMOUT_DMA_FRAME_NUM * tdmout_frame_bytes(lane);
    for (uint32_t i = 0U; i < TDMOUT_DMA_DESC_NUM; ++i) {
        size_t loaded = 0U;
        esp_err_t ret = i2s_channel_preload_data(s_tx_chan[lane], s_silence, chunk_bytes, &loaded);
        if (ret != ESP_OK) {
            return ret;
        }
        if (loaded < chunk_bytes) {
            break;
        }
    }
    return ESP_OK;
}

esp_err_t tdmout_init(void)
{
    if (s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    i2s_chan_config_t chan_cfg0 = tdmout_make_chan_cfg(I2S_NUM_0);
#if defined(CONFIG_XOVER_BRINGUP_MODE_LOOPBACK)
    /* ADR 0024: lane 0 is a TX + RX pair so its data out can be read back. */
    esp_err_t ret = i2s_new_channel(&chan_cfg0, &s_tx_chan[TDMOUT_LANE0], &s_rx_chan0);
#else
    esp_err_t ret = i2s_new_channel(&chan_cfg0, &s_tx_chan[TDMOUT_LANE0], NULL);
#endif
    if (ret != ESP_OK) {
        s_tx_chan[TDMOUT_LANE0] = NULL;
#if defined(CONFIG_XOVER_BRINGUP_MODE_LOOPBACK)
        s_rx_chan0 = NULL;
#endif
        return ret;
    }

    /* Lane 1 is allocated as a TX + RX pair in one call: T42's PCM1808 RX
     * channel must share BCLK1/WS1 with this TX channel and ESP-IDF requires
     * both to be allocated together. The RX channel is initialised below,
     * after the lane 1 TX channel. */
    i2s_chan_config_t chan_cfg1 = tdmout_make_chan_cfg(I2S_NUM_1);
    ret = i2s_new_channel(&chan_cfg1, &s_tx_chan[TDMOUT_LANE1], &s_rx_chan1);
    if (ret != ESP_OK) {
        s_tx_chan[TDMOUT_LANE1] = NULL;
        s_rx_chan1 = NULL;
        tdmout_release_handles();
        return ret;
    }

    i2s_tdm_config_t tdm_cfg = {
        .clk_cfg = I2S_TDM_CLK_DEFAULT_CONFIG(XOVER_SAMPLE_RATE_HZ),
        .slot_cfg = I2S_TDM_PCM_SHORT_SLOT_DEFAULT_CONFIG(
            I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO, (i2s_tdm_slot_mask_t)XOVER_TDM_SLOT_MASK),
        .gpio_cfg = {
            .mclk = (gpio_num_t)XOVER_PIN_I2S_MCLK,
            .bclk = (gpio_num_t)XOVER_PIN_I2S_BCLK,
            .ws = (gpio_num_t)XOVER_PIN_I2S_WS,
            .dout = (gpio_num_t)XOVER_PIN_I2S_DOUT,
#if defined(CONFIG_XOVER_BRINGUP_MODE_LOOPBACK)
            .din = (gpio_num_t)XOVER_PIN_I2S_DOUT,
#else
            .din = I2S_GPIO_UNUSED,
#endif
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv = false,
            },
        },
    };
    tdm_cfg.slot_cfg.total_slot = (uint32_t)XOVER_TDM_SLOTS_PER_FRAME;
    tdm_cfg.clk_cfg.clk_src = I2S_CLK_SRC_PLL_160M;
    tdm_cfg.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_384;

    ret = i2s_channel_init_tdm_mode(s_tx_chan[TDMOUT_LANE0], &tdm_cfg);
    if (ret != ESP_OK) {
        tdmout_release_handles();
        return ret;
    }
#if defined(CONFIG_XOVER_BRINGUP_MODE_LOOPBACK)
    ret = i2s_channel_init_tdm_mode(s_rx_chan0, &tdm_cfg);
    if (ret != ESP_OK) {
        tdmout_release_handles();
        return ret;
    }
#endif

    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(XOVER_SAMPLE_RATE_HZ),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = (gpio_num_t)XOVER_PIN_I2S1_MCLK,
            .bclk = (gpio_num_t)XOVER_PIN_I2S1_BCLK,
            .ws = (gpio_num_t)XOVER_PIN_I2S1_WS,
            .dout = (gpio_num_t)XOVER_PIN_I2S1_DOUT,
#if defined(CONFIG_XOVER_BRINGUP_MODE_LOOPBACK)
            .din = (gpio_num_t)XOVER_PIN_I2S1_DOUT,
#else
            .din = I2S_GPIO_UNUSED,
#endif
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv = false,
            },
        },
    };
    std_cfg.clk_cfg.clk_src = I2S_CLK_SRC_PLL_160M;
    std_cfg.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_384;

    ret = i2s_channel_init_std_mode(s_tx_chan[TDMOUT_LANE1], &std_cfg);
    if (ret != ESP_OK) {
        tdmout_release_handles();
        return ret;
    }

    /* T42: initialise the I2S1 RX half of the full-duplex pair with the same
     * clock and slot configuration as lane 1 TX, so both share one
     * BCLK/WS/MCLK domain. Only the data pins differ: the PCM1808 data out
     * is the RX data in, and the TX data out is not used by RX.
     *
     * Full-duplex master RX+TX on I2S1 at 64 BCK is UNVERIFIED (ADR 0018,
     * ADR 0020). If the driver rejects this configuration, init fails
     * cleanly; do not bypass the driver. */
    i2s_std_config_t rx_cfg = std_cfg;
#if !defined(CONFIG_XOVER_BRINGUP_MODE_LOOPBACK)
    /* LOOPBACK (ADR 0024): din equals dout, so RX reads TX and no PCM1808 is used. */
    rx_cfg.gpio_cfg.din = (gpio_num_t)XOVER_PIN_PCM1808_DOUT;
    rx_cfg.gpio_cfg.dout = I2S_GPIO_UNUSED;
#endif

    ret = i2s_channel_init_std_mode(s_rx_chan1, &rx_cfg);
    if (ret != ESP_OK) {
        tdmout_release_handles();
        return ret;
    }

    s_initialized = true;
    s_running = false;
    return ESP_OK;
}

esp_err_t tdmout_start(void)
{
    if (!s_initialized || s_running) {
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t ret = tdmout_preload_lane(TDMOUT_LANE0);
    if (ret != ESP_OK) {
        return ret;
    }
    ret = tdmout_preload_lane(TDMOUT_LANE1);
    if (ret != ESP_OK) {
        return ret;
    }

    ret = i2s_channel_enable(s_tx_chan[TDMOUT_LANE0]);
    if (ret != ESP_OK) {
        return ret;
    }
    /* Nothing between the two enables: no logging, no delay, no blocking call,
     * no critical section. The driver takes a mutex inside i2s_channel_enable,
     * so a critical section here would deadlock. */
    ret = i2s_channel_enable(s_tx_chan[TDMOUT_LANE1]);
    if (ret != ESP_OK) {
        (void)i2s_channel_disable(s_tx_chan[TDMOUT_LANE0]); /* best-effort rollback */
        return ret;
    }

    /* T42: enable RX only after both TX channels generate clocks, so the
     * PCM1808 (I2S slave) sees live BCLK/WS/MCLK from the start. */
    ret = i2s_channel_enable(s_rx_chan1);
    if (ret != ESP_OK) {
        (void)i2s_channel_disable(s_tx_chan[TDMOUT_LANE1]); /* best-effort rollback */
        (void)i2s_channel_disable(s_tx_chan[TDMOUT_LANE0]);
        return ret;
    }
#if defined(CONFIG_XOVER_BRINGUP_MODE_LOOPBACK)
    ret = i2s_channel_enable(s_rx_chan0);
    if (ret != ESP_OK) {
        (void)i2s_channel_disable(s_rx_chan1); /* best-effort rollback */
        (void)i2s_channel_disable(s_tx_chan[TDMOUT_LANE1]);
        (void)i2s_channel_disable(s_tx_chan[TDMOUT_LANE0]);
        return ret;
    }
#endif

    s_running = true;
    return ESP_OK;
}

esp_err_t tdmout_stop(void)
{
    if (!s_initialized || !s_running) {
        return ESP_ERR_INVALID_STATE;
    }

    /* RX first, so the ADC stops being read before its clocks go away. */
    esp_err_t first_err = i2s_channel_disable(s_rx_chan1);
#if defined(CONFIG_XOVER_BRINGUP_MODE_LOOPBACK)
    const esp_err_t rx0_err = i2s_channel_disable(s_rx_chan0);
    if (first_err == ESP_OK) {
        first_err = rx0_err;
    }
#endif
    esp_err_t lane0_err = i2s_channel_disable(s_tx_chan[TDMOUT_LANE0]);
    if (first_err == ESP_OK) {
        first_err = lane0_err;
    }
    esp_err_t lane1_err = i2s_channel_disable(s_tx_chan[TDMOUT_LANE1]);
    if (first_err == ESP_OK) {
        first_err = lane1_err;
    }

    if (first_err != ESP_OK) {
        /* Leave s_running true so the caller can retry. */
        return first_err;
    }

    s_running = false;
    return ESP_OK;
}

esp_err_t tdmout_deinit(void)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_running) {
        (void)tdmout_stop();
    }

    esp_err_t first_err = ESP_OK;
    for (uint32_t i = 0U; i < TDMOUT_LANE_COUNT; ++i) {
        if (s_tx_chan[i] != NULL) {
            esp_err_t ret = i2s_del_channel(s_tx_chan[i]);
            if (first_err == ESP_OK) {
                first_err = ret;
            }
            s_tx_chan[i] = NULL;
        }
    }
    if (s_rx_chan1 != NULL) {
        esp_err_t ret = i2s_del_channel(s_rx_chan1);
        if (first_err == ESP_OK) {
            first_err = ret;
        }
        s_rx_chan1 = NULL;
    }
#if defined(CONFIG_XOVER_BRINGUP_MODE_LOOPBACK)
    if (s_rx_chan0 != NULL) {
        esp_err_t ret = i2s_del_channel(s_rx_chan0);
        if (first_err == ESP_OK) {
            first_err = ret;
        }
        s_rx_chan0 = NULL;
    }
#endif

    s_initialized = false;
    s_running = false;
    return first_err;
}

esp_err_t tdmout_write(uint32_t lane, const void *src, size_t size_bytes, size_t *bytes_written,
                       uint32_t timeout_ms)
{
    if (!s_initialized || !s_running) {
        return ESP_ERR_INVALID_STATE;
    }
    if (lane >= TDMOUT_LANE_COUNT) {
        return ESP_ERR_INVALID_ARG;
    }
    if (src == NULL || size_bytes == 0U || (size_bytes % tdmout_frame_bytes(lane)) != 0U) {
        return ESP_ERR_INVALID_ARG;
    }

    /* Preserved from the old driver per T29b: pre-convert to ticks before
     * passing. NOTE: ESP-IDF v5.5 i2s_channel_write expects milliseconds and
     * converts to ticks internally, so this is a double conversion and the
     * actual wait is shorter than requested. Do not fix in this card; see
     * PR note. */
    const TickType_t ticks = (timeout_ms == UINT32_MAX) ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);
    return i2s_channel_write(s_tx_chan[lane], src, size_bytes, bytes_written, ticks);
}

esp_err_t tdmout_lane1_rx_read(void *dst, size_t max_bytes, size_t *bytes_read, uint32_t timeout_ms)
{
    if (bytes_read != NULL) {
        *bytes_read = 0U;
    }
    if (dst == NULL || bytes_read == NULL || max_bytes == 0U || (max_bytes % sizeof(int32_t)) != 0U ||
        (((uintptr_t)dst) % sizeof(int32_t)) != 0U) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_initialized || !s_running) {
        return ESP_ERR_INVALID_STATE;
    }

    /* ESP-IDF v5.5 i2s_channel_read takes milliseconds and converts to ticks
     * itself, so timeout_ms is passed as is (unlike tdmout_write above). */
    return i2s_channel_read(s_rx_chan1, dst, max_bytes, bytes_read, timeout_ms);
}

esp_err_t tdmout_lane0_rx_read(void *dst, size_t max_bytes, size_t *bytes_read, uint32_t timeout_ms)
{
    if (bytes_read != NULL) {
        *bytes_read = 0U;
    }
    if (dst == NULL || bytes_read == NULL || max_bytes == 0U || (max_bytes % sizeof(int32_t)) != 0U ||
        (((uintptr_t)dst) % sizeof(int32_t)) != 0U) {
        return ESP_ERR_INVALID_ARG;
    }
#if defined(CONFIG_XOVER_BRINGUP_MODE_LOOPBACK)
    if (!s_initialized || !s_running) {
        return ESP_ERR_INVALID_STATE;
    }
    /* Milliseconds, as for tdmout_lane1_rx_read. */
    return i2s_channel_read(s_rx_chan0, dst, max_bytes, bytes_read, timeout_ms);
#else
    (void)timeout_ms;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}
