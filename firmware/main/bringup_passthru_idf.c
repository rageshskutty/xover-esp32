/*
 * PASSTHRU bring-up mode (target only): the stereo AUX input (PCM1808 via audiosrc, ADR 0020) is
 * played on all three DACs, L on slots 0/2/4 and R on slots 1/3/5, at no more than
 * CONFIG_XOVER_BRINGUP_MAX_DBFS (never above -30 dBFS, AGENTS S3). No DSP engine, no protection.
 * The mute pin stays low unless CONFIG_XOVER_BRINGUP_PASSTHRU_UNMUTE=y.
 */
#include <math.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"

#include "audiosrc.h"
#include "bringup_passthru.h"
#include "board_config.h"
#include "pcm5122_boot.h"
#include "tdmout.h"

static const char *TAG = "passthru";

#define PASSTHRU_TASK_STACK_BYTES 4096U
#define PASSTHRU_TASK_PRIO 20U
#define PASSTHRU_TASK_CORE 1
#define PASSTHRU_WRITE_TIMEOUT_MS 20U
#define PASSTHRU_UNMUTE_DELAY_MS 100U
#define PASSTHRU_LOG_PERIOD_MS 10000U
#define PASSTHRU_IDLE_MS 1000U
#define PASSTHRU_LANE0_ID 0U
#define PASSTHRU_LANE1_ID 1U
#define PASSTHRU_LANE0_BCK 128U
#define PASSTHRU_LANE1_BCK 64U
#define PASSTHRU_S24_FULL_SCALE 8388608.0f
#define PASSTHRU_DB_FLOOR (-120.0f)
#define PASSTHRU_DB_SCALE 20.0f

static bringup_passthru_state_t s_state;
static bringup_passthru_block_t s_block;
static audiosrc_frame_t s_in[BRINGUP_PASSTHRU_FRAMES];
static _Atomic uint32_t s_frames;
static _Atomic uint32_t s_underruns;
static _Atomic uint32_t s_write_err;
static _Atomic uint32_t s_peak; /* max |sample| since the last log, 24-bit magnitude */
static esp_err_t s_boot_rc = ESP_FAIL;

static void passthru_idle(void)
{
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(PASSTHRU_IDLE_MS));
    }
}

static uint32_t passthru_abs24(int32_t x)
{
    return (x < 0) ? (uint32_t)(-(int64_t)x) : (uint32_t)x;
}

static void passthru_task(void *arg)
{
    (void)arg;

    for (;;) {
        const size_t got = audiosrc_read(s_in, BRINGUP_PASSTHRU_FRAMES);
        uint32_t block_peak = 0U;
        for (size_t i = 0U; i < got; i++) {
            const uint32_t a = passthru_abs24(s_in[i].left);
            const uint32_t b = passthru_abs24(s_in[i].right);
            const uint32_t m = (a > b) ? a : b;
            if (m > block_peak) {
                block_peak = m;
            }
        }
        uint32_t cur = atomic_load(&s_peak);
        while (block_peak > cur && !atomic_compare_exchange_weak(&s_peak, &cur, block_peak)) {
        }

        if (bringup_passthru_block(&s_state, &s_block, s_in, BRINGUP_PASSTHRU_FRAMES, got) != 0) {
            (void)atomic_fetch_add(&s_write_err, 1U);
            continue;
        }
        if (got < BRINGUP_PASSTHRU_FRAMES) {
            atomic_store(&s_underruns, s_state.underruns);
        }
        if (tdmout_write(PASSTHRU_LANE0_ID, s_block.lane0, sizeof s_block.lane0, NULL,
                         PASSTHRU_WRITE_TIMEOUT_MS) != ESP_OK) {
            (void)atomic_fetch_add(&s_write_err, 1U);
        }
        if (tdmout_write(PASSTHRU_LANE1_ID, s_block.lane1, sizeof s_block.lane1, NULL,
                         PASSTHRU_WRITE_TIMEOUT_MS) != ESP_OK) {
            (void)atomic_fetch_add(&s_write_err, 1U);
        }
        (void)atomic_fetch_add(&s_frames, (uint32_t)BRINGUP_PASSTHRU_FRAMES);
    }
}

void bringup_passthru_run(void)
{
    if (bringup_passthru_init(&s_state, (float)CONFIG_XOVER_BRINGUP_MAX_DBFS) != 0) {
        ESP_LOGE(TAG, "PASSTHRU gain init failed");
        passthru_idle();
    }

    /* Lifecycle order of audiosrc.h: tdmout_init, audiosrc_init, tdmout_start, audiosrc_start. */
    esp_err_t rc = tdmout_init();
    if (rc == ESP_OK) {
        rc = audiosrc_init();
    }
    if (rc == ESP_OK) {
        rc = tdmout_start();
    }
    if (rc == ESP_OK) {
        rc = audiosrc_start();
    }
    if (rc != ESP_OK) {
        ESP_LOGE(TAG, "PASSTHRU start failed: %s", esp_err_to_name(rc));
        passthru_idle();
    }

    const pcm5122_boot_cfg_t cfg = {
        .sda_gpio = XOVER_PIN_I2C_SDA,
        .scl_gpio = XOVER_PIN_I2C_SCL,
        .i2c_hz = XOVER_I2C_FREQ_HZ,
        .addr = {XOVER_DAC0_I2C_ADDR, XOVER_DAC1_I2C_ADDR, XOVER_DAC2_I2C_ADDR},
        .tdm_offset_bck = {XOVER_DAC0_TDM_OFFSET_BCK, XOVER_DAC1_TDM_OFFSET_BCK},
        .lane_bck = {PASSTHRU_LANE0_BCK, PASSTHRU_LANE0_BCK, PASSTHRU_LANE1_BCK},
        .init_dac2 = false,
    };
    s_boot_rc = pcm5122_boot_init(&cfg);
    if (s_boot_rc != ESP_OK) {
        ESP_LOGE(TAG, "PASSTHRU DAC init failed: %s (passthru continues)", esp_err_to_name(s_boot_rc));
    }

    if (xTaskCreatePinnedToCore(passthru_task, "passthru", PASSTHRU_TASK_STACK_BYTES, NULL,
                                PASSTHRU_TASK_PRIO, NULL, PASSTHRU_TASK_CORE) != pdPASS) {
        ESP_LOGE(TAG, "PASSTHRU task create failed");
        passthru_idle();
    }

#if defined(CONFIG_XOVER_BRINGUP_PASSTHRU_UNMUTE)
    const char *const muted_str = "no";
    vTaskDelay(pdMS_TO_TICKS(PASSTHRU_UNMUTE_DELAY_MS));
    ESP_ERROR_CHECK(gpio_set_level((gpio_num_t)XOVER_PIN_DAC_MUTE_N, 1));
    ESP_LOGW(TAG, "PASSTHRU unmuted (S3: speakers and amps disconnected)");
#else
    const char *const muted_str = "yes";
#endif

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(PASSTHRU_LOG_PERIOD_MS));
        const uint32_t peak = atomic_exchange(&s_peak, 0U);
        float peak_dbfs = PASSTHRU_DB_FLOOR;
        if (peak != 0U) {
            peak_dbfs = PASSTHRU_DB_SCALE * log10f((float)peak / PASSTHRU_S24_FULL_SCALE);
        }
        ESP_LOGI(TAG, "PASSTHRU frames=%lu underruns=%lu dropped=%lu in_peak_dbfs=%d write_err=%lu muted=%s",
                 (unsigned long)atomic_load(&s_frames),
                 (unsigned long)atomic_load(&s_underruns),
                 (unsigned long)audiosrc_dropped_frames(),
                 (int)lrintf(peak_dbfs),
                 (unsigned long)atomic_load(&s_write_err),
                 muted_str);
    }
}
