#pragma once

#include <stdbool.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 芯片级 GPIO 抽象（Chip HAL）
 *
 * 说明：
 *   - 本组件命名为 chal 而非 hal，因为 ESP-IDF 自带名为 hal 的组件，
 *     同名会覆盖 IDF 内部头文件（如 hal/misc.h），导致构建失败。
 *   - 本层不感知板级语义，只提供“第几个引脚、什么模式”的能力，
 *     语义化引脚名统一由 bsp/bsp_pins.h 定义。
 */

typedef enum {
    CHAL_GPIO_MODE_INPUT = 0,
    CHAL_GPIO_MODE_OUTPUT,
    CHAL_GPIO_MODE_INPUT_OUTPUT,
} chal_gpio_mode_t;

typedef enum {
    CHAL_GPIO_PULL_NONE = 0,
    CHAL_GPIO_PULL_UP,
    CHAL_GPIO_PULL_DOWN,
} chal_gpio_pull_t;

/**
 * @brief 配置一个 GPIO
 *
 * @param pin  芯片引脚编号
 * @param mode 输入/输出/双向
 * @param pull 上下拉
 */
esp_err_t chal_gpio_config(int pin, chal_gpio_mode_t mode, chal_gpio_pull_t pull);

/**
 * @brief 读取引脚电平（0/1）
 */
int chal_gpio_read(int pin);

/**
 * @brief 设置引脚电平
 */
esp_err_t chal_gpio_write(int pin, bool level);

#ifdef __cplusplus
}
#endif
