#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 计算 CRC8（多项式 0x07，初始值 0x00）
 */
uint8_t utils_crc8(const uint8_t *data, size_t len);

/**
 * @brief 计算 CRC16/MODBUS（多项式 0xA001，初始值 0xFFFF）
 */
uint16_t utils_crc16_modbus(const uint8_t *data, size_t len);

#ifdef __cplusplus
}
#endif
