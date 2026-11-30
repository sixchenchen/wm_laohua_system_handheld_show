#pragma once

#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 显示屏器件驱动（对外只暴露屏能力，不暴露 SPI/I2C 细节）
 *
 * 具体总线与引脚来源于 bsp 层，驱动本身不出现任何裸引脚编号。
 */

typedef struct {
    uint16_t width;
    uint16_t height;
} display_info_t;

/**
 * @brief 初始化显示屏
 */
esp_err_t display_init(void);

/**
 * @brief 获取屏幕分辨率
 */
esp_err_t display_get_info(display_info_t *info);

/**
 * @brief 清屏
 */
esp_err_t display_clear(void);

/**
 * @brief 提交一帧画面
 */
esp_err_t display_flush(void);

#ifdef __cplusplus
}
#endif
