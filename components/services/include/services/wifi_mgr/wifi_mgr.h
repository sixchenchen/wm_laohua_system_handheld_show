#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 802.11 SSID 上限 32 字节（不含 '\0'），缓冲区必须 +1 */
#define WIFI_MGR_SSID_MAX_LEN       32
#define WIFI_MGR_PASSWORD_MAX_LEN   64
#define WIFI_MGR_MAX_LISTENERS      8

typedef enum {
    WIFI_MGR_STATE_IDLE = 0,
    WIFI_MGR_STATE_CONNECTING,
    WIFI_MGR_STATE_CONNECTED,
    WIFI_MGR_STATE_AP_CONFIG,
} wifi_mgr_state_t;

/**
 * @brief 进入 AP 配网的触发源
 *
 * 决定是否清除 NVS 中的 WiFi 凭据：
 *  - LONG_PRESS    ：按编译期策略（Kconfig KEEP/CLEAR）决定
 *  - AUTH_FAIL     ：凭据失败/重连窗口到期自动进入，始终保留凭据
 *  - FACTORY_RESET ：HTTP 工厂重置，始终清除凭据
 */
typedef enum {
    WIFI_MGR_AP_TRIGGER_NONE = 0,
    WIFI_MGR_AP_TRIGGER_LONG_PRESS,
    WIFI_MGR_AP_TRIGGER_AUTH_FAIL,
    WIFI_MGR_AP_TRIGGER_FACTORY_RESET,
} wifi_mgr_ap_trigger_t;

typedef enum {
    WIFI_MGR_EVENT_CONNECTED = 0,              /* 已连上并拿到 IP */
    WIFI_MGR_EVENT_DISCONNECTED,               /* 断连，附带 reason */
    WIFI_MGR_EVENT_AP_CONFIG_MODE_ENTERED,     /* 进入配网模式 */
    WIFI_MGR_EVENT_FACTORY_RESET_DONE,         /* 配置已清空并重新进入配网 */
} wifi_mgr_event_t;

typedef struct {
    wifi_mgr_event_t id;
    union {
        struct { uint8_t reason; } disconnected;   /* 取值同 wifi_err_reason_t */
    } data;
} wifi_mgr_event_msg_t;

/**
 * @brief 事件回调，运行在 wifi_mgr 事件分发任务上下文
 *
 * @note 禁止阻塞（vTaskDelay / 等待信号量 / 大块 malloc）。
 *       wifi_mgr 不会持内部锁回调，但会串行回调所有监听者。
 */
typedef void (*wifi_mgr_event_cb_t)(const wifi_mgr_event_msg_t *msg, void *user_ctx);

typedef struct {
    bool             connected;
    wifi_mgr_state_t state;
    char             ssid[WIFI_MGR_SSID_MAX_LEN + 1];
    char             ip[16];
    int8_t           rssi;              /* 未连接时为 0 */
    uint8_t          last_reason;       /* 最近一次真实断连原因，0 表示无 */
    uint8_t          auth_fail_count;   /* 连续凭据类失败次数 */
    uint8_t          last_ap_enter_reason; /* 最近一次进入 AP 的触发源 */
    bool             nvs_has_config;    /* NVS 中当前是否有 WiFi 凭据 */
    uint32_t         attempt;           /* 连接尝试序号，每次提交连接递增 */
} wifi_mgr_status_t;

/* ---------- 生命周期 / 连接：任意任务可调用，线程安全 ---------- */
esp_err_t        wifi_mgr_init(void);

/**
 * @brief 启动连接
 * @param ssid     非 NULL 时立即用该凭据连接
 * @param password 允许为 NULL（开放网络）
 * @param ssid 与 password 均为 NULL 时从 NVS 加载；无配置则进入 AP 配网
 * @note  从 NVS 自动连接失败走退避重连；已连接过后的掉线若在
 *        重连窗口（默认 60s）内仍未恢复，会自动进入 AP 配网。
 */
esp_err_t        wifi_mgr_start(const char *ssid, const char *password);

/**
 * @brief 配网提交：保存凭据并连接；连接后保持 APSTA 直到延迟切 STA
 *
 * @note  属于"验证新凭据"：首次关联失败（密码错误/找不到 AP/加密不匹配）
 *        立即回到 AP 配网，不做退避重试，便于用户在几秒内看到结果。
 */
esp_err_t        wifi_mgr_connect(const char *ssid, const char *password);

/** 断开并进入 AP 配网模式（保留 NVS 凭据） */
esp_err_t        wifi_mgr_enter_ap_config(void);

/* ---------- 配网策略（编译期 Kconfig：KEEP / CLEAR） ---------- */
/** @return true 表示当前编译期策略为 CLEAR（长按会清 NVS） */
bool             wifi_mgr_ap_policy_is_clear(void);
/** @return "keep" 或 "clear"，供日志与 /wifi_status 使用 */
const char      *wifi_mgr_ap_policy_str(void);

/**
 * @brief 请求进入 AP 配网
 *
 * @param trigger 触发源，决定是否清除 NVS（见 wifi_mgr_ap_trigger_t）
 * @note  仅入队，实际清 NVS / 切 APSTA 由 worker 串行执行
 */
esp_err_t        wifi_mgr_request_ap_config(wifi_mgr_ap_trigger_t trigger);

/**
 * @brief 工厂重置：仅入队，立即返回
 * @note  实际清 NVS + 重新配网由内部 worker 执行；HTTP 可先回包
 */
esp_err_t        wifi_mgr_factory_reset(void);

/* ---------- 查询（getter，任意任务可调用） ---------- */
bool             wifi_mgr_is_connected(void);
wifi_mgr_state_t wifi_mgr_get_state(void);
esp_err_t        wifi_mgr_get_status(wifi_mgr_status_t *out);
esp_err_t        wifi_mgr_get_rssi(int8_t *rssi);

/* ---------- 事件订阅 ---------- */
/*
 * 后续 WebSocket / MQTT / 云服务等依赖 WiFi 的模块，统一通过本订阅接口感知
 * 连接、断连与配网切换，并用 wifi_mgr_is_connected() 判断当前上行是否可用；
 * 需要"连上后再拉起业务"时由 app 层的 net_orchestrator 统一编排。
 * 上层模块禁止直接调用 esp_wifi_* 或修改 WiFi 模式，避免与状态机互相踩踏。
 */
esp_err_t        wifi_mgr_register_listener(wifi_mgr_event_cb_t cb, void *user_ctx);
esp_err_t        wifi_mgr_unregister_listener(wifi_mgr_event_cb_t cb);

/* ---------- 上行编排：WiFi 层不感知 MQTT，只等待"上行就绪" ---------- */
/**
 * @brief 配网连接后开始计时，超时强制切纯 STA
 * @note  由 net_orchestrator 在收到 CONNECTED 后调用
 */
esp_err_t        wifi_mgr_request_deferred_sta_switch(uint32_t timeout_ms);

/**
 * @brief 上层确认上行就绪（原 wifi_manager_set_mqtt_ready），提前切纯 STA
 */
esp_err_t        wifi_mgr_notify_uplink_ready(void);

/** 立即关闭 AP 并切到纯 STA（延迟切换无法建立时的兜底路径） */
esp_err_t        wifi_mgr_switch_to_sta(void);

/* ---------- 旧 API 兼容薄封装 ---------- */
static inline esp_err_t wifi_manager_set_mqtt_ready(void)
{
    return wifi_mgr_notify_uplink_ready();
}

#ifdef __cplusplus
}
#endif
