#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"
#include "esp_wifi_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 仅初始化 esp_netif / esp_event / esp_wifi 并启动 WiFi，不做业务连接。
 * @note  必须在 NVS 初始化之后调用。
 */
esp_err_t wifi_mode_init(void);

/**
 * @brief 切换 WiFi 工作模式（STA / AP / APSTA）
 */
esp_err_t wifi_mode_set_mode(wifi_mode_t mode);

/**
 * @brief 写入 STA 连接参数（按字节长度拷贝，支持 32 字节 SSID）
 */
esp_err_t wifi_mode_sta_set_credentials(const char *ssid, size_t ssid_len,
                                        const char *password, size_t pwd_len);

/**
 * @brief 配置配网 AP（SSID/信道/加密方式）
 */
esp_err_t wifi_mode_set_ap_config(void);

bool wifi_mode_is_inited(void);

#ifdef __cplusplus
}
#endif
