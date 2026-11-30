#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 初始化板载 I2C 总线
 *
 * 引脚与频率参数统一来自 bsp_pins.h，上层不感知具体总线实现。
 */
esp_err_t i2c_bus_init(void);

#ifdef __cplusplus
}
#endif
