#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief MQTT 能力端口。
 *
 * 当前 MQTT 尚未实现时传 NULL，编排层退化为"仅做延迟切 STA"。
 * 未来由 app_init() 注入 services/mqtt 的实现，WiFi 层永不感知 MQTT。
 */
typedef struct {
    /** 拉起 MQTT；use_default_broker=true 表示配置加载失败后的回退路径 */
    esp_err_t (*start)(bool use_default_broker);
    /** 同步停止并释放（返回即代表资源已回收，禁止内部异步延迟释放） */
    esp_err_t (*stop)(void);
} net_mqtt_ops_t;

typedef struct {
    const net_mqtt_ops_t *mqtt;               /* 可为 NULL */
    uint32_t uplink_ready_timeout_ms;         /* 0 表示使用默认 10000ms */
} net_orchestrator_cfg_t;

/**
 * @brief 注册 WiFi 事件订阅并创建编排任务（不发起连接）
 */
esp_err_t net_orchestrator_init(const net_orchestrator_cfg_t *cfg);

/**
 * @brief 允许编排层在 WiFi 连上后拉起 MQTT
 */
esp_err_t net_orchestrator_start(void);

/**
 * @brief 停止编排：同步停止 MQTT
 */
esp_err_t net_orchestrator_stop(void);

#ifdef __cplusplus
}
#endif
