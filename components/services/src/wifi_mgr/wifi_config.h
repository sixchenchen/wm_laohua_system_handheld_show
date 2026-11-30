#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 802.11 上限：SSID 32 字节、密码 64 字节，均不含 '\0' */
#define WIFI_CRED_SSID_MAX_LEN      32
#define WIFI_CRED_PASSWORD_MAX_LEN  64

/**
 * @brief 凭据用显式长度保存，允许 32 字节 SSID / 64 字节密码没有 '\0'。
 */
typedef struct {
    uint8_t ssid_len;
    uint8_t pwd_len;
    char    ssid[WIFI_CRED_SSID_MAX_LEN];
    char    password[WIFI_CRED_PASSWORD_MAX_LEN];
} wifi_cred_t;

/**
 * @brief 初始化 NVS（WiFi 驱动与凭据存储共用）
 */
esp_err_t wifi_config_init(void);

/**
 * @brief 从 NVS 加载凭据
 *
 * @retval ESP_ERR_NVS_NOT_FOUND 尚未配网
 */
esp_err_t wifi_config_load(wifi_cred_t *out);

/**
 * @brief 保存凭据（长度按字节校验）
 */
esp_err_t wifi_config_save(const char *ssid, size_t ssid_len,
                           const char *password, size_t pwd_len);

/**
 * @brief 清空本模块写入的全部凭据
 */
esp_err_t wifi_config_erase(void);

#ifdef __cplusplus
}
#endif
