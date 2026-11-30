#include "chal/chal_i2c/chal_i2c.h"

esp_err_t chal_i2c_init(int port, const chal_i2c_config_t *cfg)
{
    // TODO: 基于 esp_driver_i2c 新驱动实现（i2c_new_master_bus）
    (void)port;
    (void)cfg;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t chal_i2c_write(int port, uint8_t dev_addr, const uint8_t *data, size_t len)
{
    // TODO: 实现 I2C 写事务
    (void)port;
    (void)dev_addr;
    (void)data;
    (void)len;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t chal_i2c_read(int port, uint8_t dev_addr, uint8_t *data, size_t len)
{
    // TODO: 实现 I2C 读事务
    (void)port;
    (void)dev_addr;
    (void)data;
    (void)len;
    return ESP_ERR_NOT_SUPPORTED;
}
