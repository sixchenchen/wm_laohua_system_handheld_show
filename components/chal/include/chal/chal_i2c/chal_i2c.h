#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 芯片级 I2C 抽象（总线级别，不涉及具体器件协议）
 */

typedef struct {
    int scl_pin;      /**< SCL 引脚编号 */
    int sda_pin;      /**< SDA 引脚编号 */
    uint32_t freq_hz; /**< 总线频率 */
} chal_i2c_config_t;

/**
 * @brief 初始化 I2C 主机总线
 *
 * @param port 总线编号（0 起始）
 * @param cfg  总线参数
 */
esp_err_t chal_i2c_init(int port, const chal_i2c_config_t *cfg);

/**
 * @brief 向指定从机地址写数据
 */
esp_err_t chal_i2c_write(int port, uint8_t dev_addr, const uint8_t *data, size_t len);

/**
 * @brief 从指定从机地址读数据
 */
esp_err_t chal_i2c_read(int port, uint8_t dev_addr, uint8_t *data, size_t len);

#ifdef __cplusplus
}
#endif
