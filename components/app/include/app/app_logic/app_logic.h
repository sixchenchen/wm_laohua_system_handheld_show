#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 应用层入口：初始化业务资源（不包含硬件初始化）
 */
esp_err_t app_init(void);

/**
 * @brief 启动业务主循环
 */
esp_err_t app_start(void);

#ifdef __cplusplus
}
#endif
