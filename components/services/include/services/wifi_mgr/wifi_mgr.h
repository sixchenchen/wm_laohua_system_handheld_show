#pragma once

#include <stdbool.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    WIFI_MGR_STATE_IDLE = 0,
    WIFI_MGR_STATE_CONNECTING,
    WIFI_MGR_STATE_CONNECTED,
} wifi_mgr_state_t;

/**
 * @brief 初始化 WiFi 管理服务（仅初始化资源，不发起连接）
 */
esp_err_t wifi_mgr_init(void);

/**
 * @brief 发起 STA 连接
 */
esp_err_t wifi_mgr_start(const char *ssid, const char *password);

/**
 * @brief 查询当前是否已连接
 */
bool wifi_mgr_is_connected(void);

/**
 * @brief 获取当前状态
 */
wifi_mgr_state_t wifi_mgr_get_state(void);

#ifdef __cplusplus
}
#endif
