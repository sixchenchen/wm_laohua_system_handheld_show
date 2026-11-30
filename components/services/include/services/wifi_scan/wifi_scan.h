#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define WIFI_SCAN_SSID_MAX_LEN   32
#define WIFI_SCAN_MAX_RESULTS    20

/**
 * @brief 扫描结果使用自有 POD，避免在公共头暴露 esp_wifi 类型
 */
typedef struct {
    char    ssid[WIFI_SCAN_SSID_MAX_LEN + 1];
    int8_t  rssi;
    uint8_t channel;
    uint8_t authmode;          /* 取值同 wifi_auth_mode_t */
    uint8_t bssid[6];
} wifi_scan_ap_t;

/**
 * @brief 异步扫描完成回调
 * @note  运行在 WiFi 事件任务上下文，禁止阻塞（vTaskDelay / 等信号量 / 大块 malloc）。
 */
typedef void (*wifi_scan_done_cb_t)(esp_err_t result, size_t count, void *ctx);

/**
 * @brief 初始化扫描模块（需在 wifi_mode_init 之后调用）
 */
esp_err_t wifi_scan_init(void);

/**
 * @brief 同步扫描，阻塞直到扫描完成或超时
 * @warning 禁止在 httpd handler / WiFi 事件回调 / esp_timer 回调中调用。
 *
 * @param out        结果缓冲区
 * @param cap        缓冲区容量（AP 个数）
 * @param out_count  实际结果个数
 * @param timeout_ms 等待上限，0 表示使用默认值 15000ms
 */
esp_err_t wifi_scan_start(wifi_scan_ap_t *out, size_t cap,
                          size_t *out_count, uint32_t timeout_ms);

/**
 * @brief 异步扫描，立即返回；结果通过 WIFI_EVENT_SCAN_DONE 通知
 * @retval ESP_ERR_INVALID_STATE 已有扫描在进行
 */
esp_err_t wifi_scan_start_async(wifi_scan_done_cb_t cb, void *ctx);

/**
 * @brief 取最近一次扫描结果快照（任意任务可调用，线程安全）
 * @retval ESP_ERR_INVALID_STATE 尚无结果或仍在扫描
 */
esp_err_t wifi_scan_get_results(wifi_scan_ap_t *out, size_t cap, size_t *out_count);

#ifdef __cplusplus
}
#endif
