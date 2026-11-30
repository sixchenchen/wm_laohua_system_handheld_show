#include "bsp/i2c_bus/i2c_bus.h"

#include "bsp/bsp_pins.h"
#include "chal/chal_i2c/chal_i2c.h"
#include "esp_log.h"

static const char *TAG = "bsp_i2c";

esp_err_t i2c_bus_init(void)
{
    ESP_LOGI(TAG, "i2c bus init: port=%d scl=%d sda=%d freq=%dHz",
             BSP_I2C_PORT, BSP_I2C_SCL, BSP_I2C_SDA, BSP_I2C_FREQ_HZ);

    /* TODO: chal_i2c_init 实现后启用
     * chal_i2c_config_t cfg = {
     *     .scl_pin = BSP_I2C_SCL,
     *     .sda_pin = BSP_I2C_SDA,
     *     .freq_hz = BSP_I2C_FREQ_HZ,
     * };
     * return chal_i2c_init(BSP_I2C_PORT, &cfg);
     */
    return ESP_OK;
}
