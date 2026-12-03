/*
 * TONE bring-up mode (target only): six sines at CONFIG_XOVER_BRINGUP_MAX_DBFS on
 * both I2S lanes (AGENTS S3). No DSP engine, no protection. The mute pin stays low
 * unless CONFIG_XOVER_BRINGUP_TONE_UNMUTE=y.
 */
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"

#include "bringup_tone2.h"
#include "board_config.h"
#include "pcm5122_boot.h"
#include "tdmout.h"

static const char *TAG = "tone2";

#define TONE2_TASK_STACK_BYTES 4096U
#define TONE2_TASK_PRIO 20U
#define TONE2_TASK_CORE 1
#define TONE2_WRITE_TIMEOUT_MS 20U
#define TONE2_UNMUTE_DELAY_MS 100U
#define TONE2_LOG_PERIOD_MS 10000U
#define TONE2_IDLE_MS 1000U
#define TONE2_LANE0_ID 0U
#define TONE2_LANE1_ID 1U
#define TONE2_LANE0_BCK 128U
#define TONE2_LANE1_BCK 64U

static bringup_tone2_block_t s_block;
static _Atomic uint32_t s_blocks;
static _Atomic uint32_t s_write_err;
static esp_err_t s_boot_rc = ESP_FAIL;

static void tone2_idle(void)
{
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(TONE2_IDLE_MS));
    }
}

static void tone2_task(void *arg)
{
    (void)arg;
    const float level = (float)CONFIG_XOVER_BRINGUP_MAX_DBFS;
    uint32_t frame = 0U;

    for (;;) {
        if (bringup_tone2_block(&s_block, level, level, frame) != 0) {
            (void)atomic_fetch_add(&s_write_err, 1U);
        } else {
            if (tdmout_write(TONE2_LANE0_ID, s_block.lane0, sizeof s_block.lane0, NULL,
                             TONE2_WRITE_TIMEOUT_MS) != ESP_OK) {
                (void)atomic_fetch_add(&s_write_err, 1U);
            }
            if (tdmout_write(TONE2_LANE1_ID, s_block.lane1, sizeof s_block.lane1, NULL,
                             TONE2_WRITE_TIMEOUT_MS) != ESP_OK) {
                (void)atomic_fetch_add(&s_write_err, 1U);
            }
            (void)atomic_fetch_add(&s_blocks, 1U);
        }
        frame += BRINGUP_TONE2_FRAMES;
    }
}

void bringup_tone2_run(void)
{
    esp_err_t rc = tdmout_init();
    if (rc == ESP_OK) {
        rc = tdmout_start();
    }
    if (rc != ESP_OK) {
        ESP_LOGE(TAG, "TONE start failed: %s", esp_err_to_name(rc));
        tone2_idle();
    }

    const pcm5122_boot_cfg_t cfg = {
        .sda_gpio = XOVER_PIN_I2C_SDA,
        .scl_gpio = XOVER_PIN_I2C_SCL,
        .i2c_hz = XOVER_I2C_FREQ_HZ,
        .addr = {XOVER_DAC0_I2C_ADDR, XOVER_DAC1_I2C_ADDR, XOVER_DAC2_I2C_ADDR},
        .tdm_offset_bck = {XOVER_DAC0_TDM_OFFSET_BCK, XOVER_DAC1_TDM_OFFSET_BCK},
        .lane_bck = {TONE2_LANE0_BCK, TONE2_LANE0_BCK, TONE2_LANE1_BCK},
        .init_dac2 = false,
    };
    s_boot_rc = pcm5122_boot_init(&cfg);
    if (s_boot_rc != ESP_OK) {
        ESP_LOGE(TAG, "TONE DAC init failed: %s (tone continues)", esp_err_to_name(s_boot_rc));
    }

    if (xTaskCreatePinnedToCore(tone2_task, "tone2", TONE2_TASK_STACK_BYTES, NULL, TONE2_TASK_PRIO,
                                NULL, TONE2_TASK_CORE) != pdPASS) {
        ESP_LOGE(TAG, "TONE task create failed");
        tone2_idle();
    }

#if defined(CONFIG_XOVER_BRINGUP_TONE_UNMUTE)
    const char *const muted_str = "no";
    vTaskDelay(pdMS_TO_TICKS(TONE2_UNMUTE_DELAY_MS));
    ESP_ERROR_CHECK(gpio_set_level((gpio_num_t)XOVER_PIN_DAC_MUTE_N, 1));
    ESP_LOGW(TAG, "TONE unmuted (S3: speakers and amps disconnected)");
#else
    const char *const muted_str = "yes";
#endif
    const char *const dac_boot_str = (s_boot_rc == ESP_OK) ? "ok" : "fail";

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(TONE2_LOG_PERIOD_MS));
        ESP_LOGI(TAG, "TONE level_dbfs=%d blocks=%lu write_err=%lu dac_boot=%s muted=%s",
                 (int)CONFIG_XOVER_BRINGUP_MAX_DBFS,
                 (unsigned long)atomic_load(&s_blocks),
                 (unsigned long)atomic_load(&s_write_err),
                 dac_boot_str, muted_str);
    }
}
