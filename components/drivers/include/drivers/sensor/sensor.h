#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 传感器器件驱动（温湿度示例）
 *
 * 器件挂在 bsp 提供的 I2C 总线上，本层只描述器件协议。
 */

typedef struct {
    float temperature_c;
    float humidity_rh;
} sensor_sample_t;

/**
 * @brief 初始化传感器
 */
esp_err_t sensor_init(void);

/**
 * @brief 读取一次传感器数据
 */
esp_err_t sensor_read(sensor_sample_t *sample);

#ifdef __cplusplus
}
#endif
