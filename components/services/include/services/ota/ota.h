#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief OTA 升级服务
 */
esp_err_t ota_init(void);

/**
 * @brief 触发一次 OTA 升级
 *
 * @param url 固件地址（http/https）
 */
esp_err_t ota_start(const char *url);

#ifdef __cplusplus
}
#endif
