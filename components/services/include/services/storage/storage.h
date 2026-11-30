#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 通用持久化存储服务（NVS 之上的一层薄封装）
 */
esp_err_t storage_init(void);

/**
 * @brief 写入二进制数据
 */
esp_err_t storage_set_blob(const char *key, const void *data, size_t len);

/**
 * @brief 读取二进制数据
 *
 * @param inout_len 入参为缓冲区大小，出参为实际读取长度
 */
esp_err_t storage_get_blob(const char *key, void *out, size_t *inout_len);

#ifdef __cplusplus
}
#endif
