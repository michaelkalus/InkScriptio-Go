#include "hal_i2c.h"
#include "esp_log.h"

static const char *TAG = "hal_i2c";
static i2c_master_bus_handle_t s_bus = NULL;

esp_err_t hal_i2c_init(void)
{
    if (s_bus != NULL) {
        return ESP_OK;
    }
    i2c_master_bus_config_t cfg = {
        .clk_source                   = I2C_CLK_SRC_DEFAULT,
        .i2c_port                     = HAL_I2C_PORT,
        .scl_io_num                   = HAL_I2C_PIN_SCL,
        .sda_io_num                   = HAL_I2C_PIN_SDA,
        .glitch_ignore_cnt            = 7,
        .flags.enable_internal_pullup = true,
    };
    esp_err_t err = i2c_new_master_bus(&cfg, &s_bus);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2c_new_master_bus failed: %s", esp_err_to_name(err));
        s_bus = NULL;
        return err;
    }
    ESP_LOGI(TAG, "I2C bus init OK (SDA %d, SCL %d)", HAL_I2C_PIN_SDA, HAL_I2C_PIN_SCL);
    return ESP_OK;
}

i2c_master_bus_handle_t hal_i2c_bus(void)
{
    return s_bus;
}
