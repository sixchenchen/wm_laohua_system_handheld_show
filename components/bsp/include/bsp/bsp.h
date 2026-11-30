#pragma once

/**
 * @brief BSP 伞形头文件（唯一对外入口）
 *
 * 上层只需 #include "bsp/bsp.h"，即可获得：
 *   - 全部板级引脚语义宏（bsp_pins.h）
 *   - 全部板级外设能力（key / i2c_bus）
 *   - 唯一的板级初始化接口 bsp_init()
 */

#include "esp_err.h"

#include "bsp/bsp_pins.h"
#include "bsp/key/key.h"
#include "bsp/i2c_bus/i2c_bus.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 初始化板级所有外设（KEY / I2C 等）
 *
 * @return ESP_OK 成功，其他失败
 */
esp_err_t bsp_init(void);

#ifdef __cplusplus
}
#endif
