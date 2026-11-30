#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 通用环形缓冲区句柄（不依赖任何硬件，可被上层自由复用）
 */
typedef struct utils_ringbuf utils_ringbuf_t;

/**
 * @brief 创建环形缓冲区
 *
 * @param capacity 容量（字节），实际可用容量为 capacity - 1
 * @return 成功返回句柄，失败返回 NULL
 */
utils_ringbuf_t *utils_ringbuf_create(size_t capacity);

/**
 * @brief 销毁环形缓冲区
 */
void utils_ringbuf_destroy(utils_ringbuf_t *rb);

/**
 * @brief 写入数据
 *
 * @return 实际写入的字节数
 */
size_t utils_ringbuf_write(utils_ringbuf_t *rb, const uint8_t *data, size_t len);

/**
 * @brief 读取数据
 *
 * @return 实际读取的字节数
 */
size_t utils_ringbuf_read(utils_ringbuf_t *rb, uint8_t *out, size_t len);

/**
 * @brief 当前可读字节数
 */
size_t utils_ringbuf_used(const utils_ringbuf_t *rb);

#ifdef __cplusplus
}
#endif
