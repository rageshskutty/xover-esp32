#include "pcm5122_boot.h"

#include <stddef.h>

#include "driver/i2c_master.h"
#include "esp_log.h"
#include "pcm5122_ctl.h"

#define DAC_COUNT 3U
#define TDM_DAC_COUNT 2U
#define DAC2_INDEX 2U  /* lane 1, plain I2S (ADR 0018 L1-B) */
#define I2C_XFER_TIMEOUT_MS 50
#define I2C_GLITCH_IGNORE_CNT 7U
#define I2C_WRITE_LEN 2U

static const char *TAG = "pcm5122_boot";

static struct {
    i2c_master_bus_handle_t bus;
    i2c_master_dev_handle_t dev[DAC_COUNT];
    pcm5122_boot_cfg_t cfg;
    pcm5122_bus_t ctl_bus;
    bool ready;
} s_boot;

static i2c_master_dev_handle_t dev_for(uint8_t addr7)
{
    for (uint8_t i = 0U; i < DAC_COUNT; i++) {
        if (s_boot.cfg.addr[i] == addr7) {
            return s_boot.dev[i];
        }
    }
    return NULL;
}

static int bus_write(void *ctx, uint8_t addr7, uint8_t reg, uint8_t val)
{
    (void)ctx;
    i2c_master_dev_handle_t dev = dev_for(addr7);
    if (dev == NULL) {
        return -1;
    }
    const uint8_t buf[I2C_WRITE_LEN] = { reg, val };
    return (i2c_master_transmit(dev, buf, I2C_WRITE_LEN, I2C_XFER_TIMEOUT_MS) == ESP_OK) ? 0 : -1;
}

static int bus_read(void *ctx, uint8_t addr7, uint8_t reg, uint8_t *val)
{
    (void)ctx;
    i2c_master_dev_handle_t dev = dev_for(addr7);
    if (dev == NULL) {
        return -1;
    }
    return (i2c_master_transmit_receive(dev, &reg, 1U, val, 1U, I2C_XFER_TIMEOUT_MS) == ESP_OK) ? 0 : -1;
}

esp_err_t pcm5122_boot_init(const pcm5122_boot_cfg_t *cfg)
{
    if (cfg == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_boot.ready) {
        return ESP_ERR_INVALID_STATE;
    }
    s_boot.cfg = *cfg;

    const i2c_master_bus_config_t bus_cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = (gpio_num_t)cfg->sda_gpio,
        .scl_io_num = (gpio_num_t)cfg->scl_gpio,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = I2C_GLITCH_IGNORE_CNT,
        .intr_priority = 0,
        .trans_queue_depth = 0,
        .flags = { .enable_internal_pullup = false },
    };
    esp_err_t err = i2c_new_master_bus(&bus_cfg, &s_boot.bus);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2c bus create failed: %s", esp_err_to_name(err));
        return err;
    }

    for (uint8_t i = 0U; i < DAC_COUNT; i++) {
        const i2c_device_config_t dev_cfg = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address = cfg->addr[i],
            .scl_speed_hz = cfg->i2c_hz,
        };
        err = i2c_master_bus_add_device(s_boot.bus, &dev_cfg, &s_boot.dev[i]);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "i2c add device %u failed: %s", (unsigned)i, esp_err_to_name(err));
            return err;
        }
    }

    s_boot.ctl_bus.write = bus_write;
    s_boot.ctl_bus.read = bus_read;
    s_boot.ctl_bus.ctx = NULL;

    for (uint8_t i = 0U; i < TDM_DAC_COUNT; i++) {
        if (pcm5122_ctl_init_tdm(&s_boot.ctl_bus, cfg->addr[i], cfg->tdm_offset_bck[i]) != 0) {
            ESP_LOGE(TAG, "DAC%u init failed", (unsigned)i);
            return ESP_FAIL;
        }
        ESP_LOGI(TAG, "DAC%u init done", (unsigned)i);
    }
    if (cfg->init_dac2) {
        if (pcm5122_ctl_init_i2s(&s_boot.ctl_bus, cfg->addr[DAC2_INDEX]) != 0) {
            ESP_LOGE(TAG, "DAC2 init failed");
            return ESP_FAIL;
        }
        ESP_LOGI(TAG, "DAC2 init done (I2S, 32 bit)");
    } else {
        ESP_LOGW(TAG, "DAC2 init skipped");
    }

    s_boot.ready = true;
    return ESP_OK;
}

esp_err_t pcm5122_boot_running(uint8_t i, bool *running)
{
    if (running == NULL || i >= DAC_COUNT) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_boot.ready) {
        return ESP_ERR_INVALID_STATE;
    }
    pcm5122_status_t st;
    if (pcm5122_ctl_read_status(&s_boot.ctl_bus, s_boot.cfg.addr[i], &st) != 0) {
        return ESP_FAIL;
    }
    *running = (pcm5122_status_is_running_48k_tdm(&st, s_boot.cfg.lane_bck[i]) != 0);
    return ESP_OK;
}
