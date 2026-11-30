#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define HTTP_SERVER_TOKEN_LEN   32

typedef enum {
    HTTP_SERVER_MODE_ADMIN = 0,        /* 已配网：只开放状态 / OTA 等管理接口 */
    HTTP_SERVER_MODE_PROVISIONING,     /* 配网：开放 SSID / 密码 / 扫描 */
} http_server_mode_t;

esp_err_t http_server_start(http_server_mode_t mode);
esp_err_t http_server_stop(void);
esp_err_t http_server_set_mode(http_server_mode_t mode);

/**
 * @brief 复制管理员 token
 *
 * 首次启动生成 16 字节随机 token 并写入 NVS（key: http_admin_token），
 * 同时打印一次串口；之后每次启动从 NVS 读取，不再打印。
 */
esp_err_t http_server_get_token(char out[HTTP_SERVER_TOKEN_LEN + 1]);

#ifdef __cplusplus
}
#endif
