#include "services/wifi_mgr/wifi_mgr.h"

#include <inttypes.h>
#include <string.h>

#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include "services/wifi_scan/wifi_scan.h"
#include "wifi_config.h"
#include "wifi_mode.h"

static const char *TAG = "wifi_mgr";

#define WIFI_MGR_CMD_QUEUE_LEN 8
#define WIFI_MGR_EVT_QUEUE_LEN 8
#define WIFI_MGR_TASK_STACK 4096
#define WIFI_MGR_TASK_PRIO 5
#define WIFI_MGR_EVT_TASK_STACK 4096
#define WIFI_MGR_EVT_TASK_PRIO 4
#define WIFI_MGR_DEFER_TASK_STACK 3072
#define WIFI_MGR_DEFER_TASK_PRIO 4

/* 凭据类失败（密码错误/加密不匹配）连续多少次后转入配网，避免用错密码无限重连 */
#define WIFI_MGR_CRED_FAIL_LIMIT 3

/* 已成功连接过之后的掉线重连窗口：超过该时长仍未恢复则转 AP 配网 */
#define WIFI_MGR_RETRY_WINDOW_MS 60000

/* 长按进入 AP 时的 NVS 策略：编译期可选（components/services/Kconfig） */
#ifdef CONFIG_WIFI_AP_POLICY_CLEAR
#define WIFI_AP_POLICY_CLEAR 1
#else
#define WIFI_AP_POLICY_CLEAR 0
#endif

#define DEFER_BIT_READY BIT0
#define DEFER_BIT_CANCEL BIT1
#define DEFER_BIT_DONE BIT2

typedef enum
{
    CMD_CONNECT = 0,
    CMD_DISCONNECTED,
    CMD_GOT_IP,
    CMD_RECONNECT,
    CMD_SWITCH_STA,
    CMD_ENTER_AP_CONFIG,
    CMD_FACTORY_RESET,
    CMD_RETRY_EXPIRE,
} wifi_mgr_cmd_id_t;

typedef struct
{
    uint8_t id;
    uint8_t reason;
    uint8_t verify; /* 1: 用户新提交的凭据，关联失败立即回配网 */
    uint8_t ssid_len;
    uint8_t pwd_len;
    char ssid[WIFI_MGR_SSID_MAX_LEN + 1];
    char password[WIFI_MGR_PASSWORD_MAX_LEN + 1];
    char ip[16];
} wifi_mgr_cmd_t;

/**
 * @brief 单实例上下文。
 * @note  除 s_ctx 之外的句柄在 init 中一次性创建，之后只读。
 *        s_ctx 的所有字段由 s_ctx.lock 保护；写侧集中在 worker 任务，
 *        读侧（getter/事件分发）一律先取锁做快照。
 */
typedef struct
{
    SemaphoreHandle_t lock;
    wifi_mgr_state_t state;
    bool connected;
    bool stop_reconnect;
    bool stay_apsta; /* 配网流程中保持 APSTA，等待延迟切换 */
    bool defer_running;
    bool verifying;    /* 正在验证用户新提交的凭据（首次关联） */
    bool retry_window; /* 已连接过后的掉线重连窗口计时中 */
    uint8_t retry;
    uint8_t ssid_len;
    uint8_t last_reason;    /* 最近一次真实断连原因 */
    uint8_t cred_fail_cnt;  /* 连续凭据类失败次数 */
    uint8_t last_ap_reason; /* 最近一次进入 AP 的触发源 */
    bool nvs_has_config;    /* NVS 中当前是否有 WiFi 凭据 */
    uint32_t attempt;       /* 连接尝试序号 */
    char ssid[WIFI_MGR_SSID_MAX_LEN + 1];
    char ip[16];
    int8_t rssi;
    wifi_mgr_event_cb_t listeners[WIFI_MGR_MAX_LISTENERS];
    void *listener_ctx[WIFI_MGR_MAX_LISTENERS];
} wifi_mgr_ctx_t;

static wifi_mgr_ctx_t s_ctx;

static QueueHandle_t s_cmd_q;
static QueueHandle_t s_evt_q;
static TaskHandle_t s_mgr_task;
static TaskHandle_t s_evt_task;
static TaskHandle_t s_defer_task;
static EventGroupHandle_t s_defer_eg;
static esp_timer_handle_t s_reconnect_timer;
static esp_timer_handle_t s_retry_win_timer;
static bool s_inited;

static void schedule_reconnect(void);
static void enter_ap_config_now(wifi_mgr_ap_trigger_t trigger);
static void cancel_deferred_switch(void);

/* ---------------- 基础工具 ---------------- */

static uint32_t backoff_delay_ms(uint8_t retry)
{
    static const uint32_t table[] = {1000, 2000, 4000, 8000, 16000, 32000, 60000};
    const size_t n = sizeof table / sizeof table[0];
    uint32_t base = table[retry < n ? retry : n - 1];
    int32_t span = (int32_t)(base / 5); /* ±20% */
    int32_t jitter = (int32_t)(esp_random() % (uint32_t)(2 * span + 1)) - span;
    return (uint32_t)((int32_t)base + jitter);
}

static esp_err_t post_cmd(const wifi_mgr_cmd_t *cmd)
{
    if (xQueueSend(s_cmd_q, cmd, 0) != pdTRUE)
    {
        ESP_LOGW(TAG, "cmd queue full, drop cmd %u", cmd->id);
        return ESP_ERR_TIMEOUT;
    }
    return ESP_OK;
}

static void wifi_mgr_post_event(wifi_mgr_event_t id, uint8_t reason)
{
    wifi_mgr_event_msg_t msg = {.id = id};
    msg.data.disconnected.reason = reason;
    if (xQueueSend(s_evt_q, &msg, 0) != pdTRUE)
    {
        ESP_LOGW(TAG, "event queue full, drop event %d", (int)id);
    }
}

static void arm_reconnect_timer(uint32_t delay_ms)
{
    (void)esp_timer_stop(s_reconnect_timer);
    esp_err_t err = esp_timer_start_once(s_reconnect_timer,
                                         (uint64_t)delay_ms * 1000ULL);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "arm reconnect timer failed: %s", esp_err_to_name(err));
    }
}

/* 掉线重连窗口：只从首次掉线开始计时，后续重试不延长 */
static void retry_window_arm(void)
{
    xSemaphoreTake(s_ctx.lock, portMAX_DELAY);
    if (s_ctx.retry_window)
    {
        xSemaphoreGive(s_ctx.lock);
        return;
    }
    s_ctx.retry_window = true;
    xSemaphoreGive(s_ctx.lock);

    esp_err_t err = esp_timer_start_once(s_retry_win_timer,
                                         (uint64_t)WIFI_MGR_RETRY_WINDOW_MS * 1000ULL);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "arm retry window failed: %s", esp_err_to_name(err));
        xSemaphoreTake(s_ctx.lock, portMAX_DELAY);
        s_ctx.retry_window = false;
        xSemaphoreGive(s_ctx.lock);
    }
}

static void retry_window_cancel(void)
{
    xSemaphoreTake(s_ctx.lock, portMAX_DELAY);
    s_ctx.retry_window = false;
    xSemaphoreGive(s_ctx.lock);
    (void)esp_timer_stop(s_retry_win_timer);
}

/* ---------------- 事件投递 ---------------- */

/* esp_timer 任务上下文：只投递命令，绝不调用 WiFi API */
static void reconnect_timer_cb(void *arg)
{
    (void)arg;
    wifi_mgr_cmd_t cmd = {.id = CMD_RECONNECT};
    (void)xQueueSend(s_cmd_q, &cmd, 0);
}

/* 重连窗口到期：只投递命令，由 worker 决定是否转配网 */
static void retry_win_timer_cb(void *arg)
{
    (void)arg;
    wifi_mgr_cmd_t cmd = {.id = CMD_RETRY_EXPIRE};
    (void)xQueueSend(s_cmd_q, &cmd, 0);
}

/* WiFi/IP 事件任务上下文：只投递命令，不取锁、不调阻塞 API */
static void wifi_mgr_event_handler(void *arg, esp_event_base_t base,
                                   int32_t id, void *event_data)
{
    wifi_mgr_cmd_t cmd = {0};

    if (base == WIFI_EVENT)
    {
        switch (id)
        {
        case WIFI_EVENT_STA_DISCONNECTED:
        {
            const wifi_event_sta_disconnected_t *d = event_data;
            cmd.id = CMD_DISCONNECTED;
            cmd.reason = d->reason;
            break;
        }
        default:
            return;
        }
    }
    else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP)
    {
        const ip_event_got_ip_t *ev = event_data;
        cmd.id = CMD_GOT_IP;
        snprintf(cmd.ip, sizeof cmd.ip, IPSTR, IP2STR(&ev->ip_info.ip));
    }
    else
    {
        return;
    }

    if (xQueueSend(s_cmd_q, &cmd, 0) != pdTRUE)
    {
        ESP_LOGW(TAG, "cmd queue full, drop wifi event %d", (int)id);
    }
}

/* ---------------- 对外事件分发 ---------------- */

static void wifi_mgr_evt_task(void *arg)
{
    (void)arg;
    wifi_mgr_event_msg_t msg;

    for (;;)
    {
        if (xQueueReceive(s_evt_q, &msg, portMAX_DELAY) != pdTRUE)
        {
            continue;
        }

        wifi_mgr_event_cb_t cbs[WIFI_MGR_MAX_LISTENERS];
        void *ctxs[WIFI_MGR_MAX_LISTENERS];

        xSemaphoreTake(s_ctx.lock, portMAX_DELAY);
        memcpy(cbs, s_ctx.listeners, sizeof cbs);
        memcpy(ctxs, s_ctx.listener_ctx, sizeof ctxs);
        xSemaphoreGive(s_ctx.lock); /* 回调前释放锁，避免死锁 */

        for (size_t i = 0; i < WIFI_MGR_MAX_LISTENERS; i++)
        {
            if (cbs[i] != NULL)
            {
                cbs[i](&msg, ctxs[i]);
            }
        }
    }
}

/* ---------------- 延迟切 STA ---------------- */

static void deferred_sta_task(void *arg)
{
    uint32_t timeout_ms = (uint32_t)(uintptr_t)arg;

    EventBits_t bits = xEventGroupWaitBits(s_defer_eg,
                                           DEFER_BIT_READY | DEFER_BIT_CANCEL,
                                           pdTRUE, pdFALSE,
                                           pdMS_TO_TICKS(timeout_ms));
    bool switch_now = ((bits & DEFER_BIT_CANCEL) == 0);
    if (switch_now)
    {
        /* 就绪或超时（bits 为 0）都切到纯 STA，避免长期停在 APSTA */
        wifi_mgr_cmd_t cmd = {.id = CMD_SWITCH_STA};
        (void)xQueueSend(s_cmd_q, &cmd, 0);
    }

    xSemaphoreTake(s_ctx.lock, portMAX_DELAY);
    s_defer_task = NULL;
    s_ctx.defer_running = false;
    xSemaphoreGive(s_ctx.lock);

    xEventGroupSetBits(s_defer_eg, DEFER_BIT_DONE);
    vTaskDelete(NULL); /* 自杀允许，非强杀他人 */
}

/* 仅 worker 任务调用 */
static void cancel_deferred_switch(void)
{
    xSemaphoreTake(s_ctx.lock, portMAX_DELAY);
    TaskHandle_t handle = s_defer_task;
    xSemaphoreGive(s_ctx.lock);

    if (handle == NULL)
    {
        return;
    }
    xEventGroupSetBits(s_defer_eg, DEFER_BIT_CANCEL);
    EventBits_t bits = xEventGroupWaitBits(s_defer_eg, DEFER_BIT_DONE,
                                           pdTRUE, pdFALSE, pdMS_TO_TICKS(1000));
    if ((bits & DEFER_BIT_DONE) == 0)
    {
        ESP_LOGW(TAG, "defer task did not exit in time");
    }
}

/* ---------------- worker 内部动作 ---------------- */

static void schedule_reconnect(void)
{
    bool stopped;
    uint32_t delay_ms = 0;

    xSemaphoreTake(s_ctx.lock, portMAX_DELAY);
    stopped = s_ctx.stop_reconnect || s_ctx.connected;
    if (!stopped)
    {
        delay_ms = backoff_delay_ms(s_ctx.retry);
        if (s_ctx.retry < UINT8_MAX)
        {
            s_ctx.retry++;
        }
        s_ctx.state = WIFI_MGR_STATE_CONNECTING;
    }
    xSemaphoreGive(s_ctx.lock);

    if (stopped)
    {
        return;
    }
    ESP_LOGW(TAG, "reconnect in %" PRIu32 " ms", delay_ms);
    arm_reconnect_timer(delay_ms);
}

const char *wifi_mgr_ap_policy_str(void)
{
    return WIFI_AP_POLICY_CLEAR ? "clear" : "keep";
}

bool wifi_mgr_ap_policy_is_clear(void)
{
    return WIFI_AP_POLICY_CLEAR != 0;
}

static const char *ap_trigger_str(wifi_mgr_ap_trigger_t trigger)
{
    switch (trigger)
    {
    case WIFI_MGR_AP_TRIGGER_LONG_PRESS:
        return "long_press";
    case WIFI_MGR_AP_TRIGGER_AUTH_FAIL:
        return "auth_fail";
    case WIFI_MGR_AP_TRIGGER_FACTORY_RESET:
        return "factory_reset";
    default:
        return "none";
    }
}

/**
 * @brief 进入 AP 配网（worker 内部唯一入口）
 *
 * 是否清 NVS 由触发源决定：工厂重置必清；长按看编译期策略；自动回配网保留。
 */
static void enter_ap_config_now(wifi_mgr_ap_trigger_t trigger)
{
    bool clear_nvs = (trigger == WIFI_MGR_AP_TRIGGER_FACTORY_RESET) ||
                     (trigger == WIFI_MGR_AP_TRIGGER_LONG_PRESS &&
                      WIFI_AP_POLICY_CLEAR);
    bool erased = false;

    (void)esp_timer_stop(s_reconnect_timer);
    retry_window_cancel();
    cancel_deferred_switch();

    xSemaphoreTake(s_ctx.lock, portMAX_DELAY);
    s_ctx.stop_reconnect = true;
    s_ctx.connected = false;
    s_ctx.verifying = false;
    s_ctx.retry = 0;
    s_ctx.stay_apsta = true;
    s_ctx.last_ap_reason = (uint8_t)trigger;
    s_ctx.state = WIFI_MGR_STATE_AP_CONFIG;
    xSemaphoreGive(s_ctx.lock);

    esp_err_t err = esp_wifi_disconnect();
    if (err != ESP_OK && err != ESP_ERR_WIFI_NOT_CONNECT)
    {
        ESP_LOGW(TAG, "disconnect: %s", esp_err_to_name(err));
    }

    if (clear_nvs)
    {
        err = wifi_config_erase();
        erased = (err == ESP_OK);
        if (!erased)
        {
            ESP_LOGE(TAG, "erase credentials failed: %s", esp_err_to_name(err));
        }
        xSemaphoreTake(s_ctx.lock, portMAX_DELAY);
        if (erased)
        {
            s_ctx.nvs_has_config = false;
        }
        xSemaphoreGive(s_ctx.lock);
    }

    err = wifi_mode_set_mode(WIFI_MODE_APSTA);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "enter apsta failed: %s", esp_err_to_name(err));
    }

    /* 可观测性：每次进入 AP 都打印触发源/策略/是否已清 NVS */
    ESP_LOGW(TAG, "enter AP: trigger=%s policy=%s nvs_cleared=%s",
             ap_trigger_str(trigger), wifi_mgr_ap_policy_str(),
             erased ? "true" : "false");

    wifi_mgr_post_event(WIFI_MGR_EVENT_AP_CONFIG_MODE_ENTERED, 0);
}

static void worker_connect(const wifi_mgr_cmd_t *cmd)
{
    bool stay_apsta;

    xSemaphoreTake(s_ctx.lock, portMAX_DELAY);
    stay_apsta = (s_ctx.state == WIFI_MGR_STATE_AP_CONFIG);
    s_ctx.stay_apsta = stay_apsta;
    s_ctx.retry = 0;
    s_ctx.cred_fail_cnt = 0;
    s_ctx.stop_reconnect = false;
    s_ctx.connected = false;
    s_ctx.verifying = (cmd->verify != 0); /* 新凭据验证阶段 */
    s_ctx.last_reason = 0;                /* 新一轮尝试：清空上一轮失败原因 */
    s_ctx.attempt++;                      /* 供配网页判断"这次提交"的结果 */
    s_ctx.ssid_len = cmd->ssid_len;
    memcpy(s_ctx.ssid, cmd->ssid, cmd->ssid_len);
    s_ctx.ssid[cmd->ssid_len] = '\0';
    s_ctx.state = WIFI_MGR_STATE_CONNECTING;
    xSemaphoreGive(s_ctx.lock);

    if (cmd->verify)
    {
        retry_window_cancel(); /* 新凭据交给"立即回配网"策略处理 */
    }
    else
    {
        retry_window_arm(); /* 开机/程序自动连接：从现在开始计时 */
    }

    esp_err_t err = wifi_config_save(cmd->ssid, cmd->ssid_len,
                                     cmd->password, cmd->pwd_len);
    if (err != ESP_OK)
    {
        /* 保存失败不阻断本次连接，但下次上电会丢配置，必须留痕 */
        ESP_LOGE(TAG, "save credentials failed: %s", esp_err_to_name(err));
    }
    else
    {
        xSemaphoreTake(s_ctx.lock, portMAX_DELAY);
        s_ctx.nvs_has_config = true;
        xSemaphoreGive(s_ctx.lock);
    }
    err = wifi_mode_sta_set_credentials(cmd->ssid, cmd->ssid_len,
                                        cmd->password, cmd->pwd_len);
    if (err == ESP_OK)
    {
        err = wifi_mode_set_mode(stay_apsta ? WIFI_MODE_APSTA : WIFI_MODE_STA);
    }
    if (err == ESP_OK)
    {
        ESP_LOGI(TAG, "connecting to '%s' (ssid_len=%u)", cmd->ssid, cmd->ssid_len);
        err = esp_wifi_connect();
    }
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "connect failed: %s", esp_err_to_name(err));
        xSemaphoreTake(s_ctx.lock, portMAX_DELAY);
        /* 同步失败没有真实 reason 码，用 UNSPECIFIED 让上层仍能识别失败 */
        s_ctx.last_reason = WIFI_REASON_UNSPECIFIED;
        xSemaphoreGive(s_ctx.lock);
        /* 无论此前处于 IDLE 还是 AP_CONFIG，都保证回到可配网状态 */
        enter_ap_config_now(WIFI_MGR_AP_TRIGGER_AUTH_FAIL);
    }
}

static void worker_disconnected(uint8_t reason)
{
    /* 凭据类失败：路由器改了密码 / 加密方式不匹配的典型表现 */
    bool cred_fail = (reason == WIFI_REASON_AUTH_FAIL ||
                      reason == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
                      reason == WIFI_REASON_HANDSHAKE_TIMEOUT ||
                      reason == WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD);
    bool stopped;
    bool provisioning;
    bool verifying;
    bool give_up;
    uint8_t fail_cnt = 0;

    xSemaphoreTake(s_ctx.lock, portMAX_DELAY);
    provisioning = (s_ctx.state == WIFI_MGR_STATE_AP_CONFIG);
    stopped = s_ctx.stop_reconnect;
    verifying = s_ctx.verifying;

    /* 验证阶段自己发起的断开（重复提交/切换模式）会带 ASSOC_LEAVE，不能算凭据失败 */
    if (!stopped && verifying && reason == WIFI_REASON_ASSOC_LEAVE)
    {
        xSemaphoreGive(s_ctx.lock);
        ESP_LOGI(TAG, "ignore assoc-leave while verifying new credential");
        return;
    }

    if (!stopped)
    {
        s_ctx.connected = false;
        s_ctx.last_reason = reason;
        if (cred_fail && s_ctx.cred_fail_cnt < UINT8_MAX)
        {
            s_ctx.cred_fail_cnt++;
        }
        fail_cnt = s_ctx.cred_fail_cnt;
    }
    /*
     * 首次配网验证：任何关联失败立即回配网，用户几秒内即可看到结果；
     * 已连接过后的掉线：走退避重连，连续凭据失败达到上限才放弃。
     */
    give_up = !stopped &&
              (verifying || (cred_fail && fail_cnt >= WIFI_MGR_CRED_FAIL_LIMIT));
    if (!stopped)
    {
        s_ctx.state = give_up ? WIFI_MGR_STATE_AP_CONFIG : WIFI_MGR_STATE_CONNECTING;
    }
    xSemaphoreGive(s_ctx.lock);

    wifi_mgr_post_event(WIFI_MGR_EVENT_DISCONNECTED, reason);

    /* 主动断开（进入配网/工厂重置）：保持 AP_CONFIG，绝不能被降级成 IDLE */
    if (stopped || provisioning)
    {
        return;
    }

    if (give_up)
    {
        if (verifying)
        {
            ESP_LOGW(TAG, "new credential rejected (reason=%u), back to provisioning",
                     (unsigned)reason);
        }
        else
        {
            ESP_LOGW(TAG, "credential failed %u times (reason=%u), back to provisioning",
                     (unsigned)fail_cnt, (unsigned)reason);
        }
        enter_ap_config_now(WIFI_MGR_AP_TRIGGER_AUTH_FAIL);
        return;
    }
    if (cred_fail)
    {
        ESP_LOGW(TAG, "auth failure %u/%u (reason=%u), retry with backoff",
                 (unsigned)fail_cnt, (unsigned)WIFI_MGR_CRED_FAIL_LIMIT, (unsigned)reason);
    }
    /* 已连接过后的掉线：开启有限时长重连窗口，到期仍失败则自动转配网 */
    retry_window_arm();
    schedule_reconnect();
}

static void worker_got_ip(const char *ip)
{
    bool stay_apsta;

    xSemaphoreTake(s_ctx.lock, portMAX_DELAY);
    s_ctx.connected = true;
    s_ctx.state = WIFI_MGR_STATE_CONNECTED;
    s_ctx.retry = 0;
    s_ctx.cred_fail_cnt = 0; /* 连上即清零，掉线重新计数 */
    s_ctx.verifying = false; /* 新凭据已被验证通过 */
    s_ctx.last_reason = 0;
    /* 已连接不代表"禁止重连"：后续掉线仍需退避重连 */
    s_ctx.stop_reconnect = false;
    memset(s_ctx.ip, 0, sizeof s_ctx.ip);
    size_t len = strnlen(ip, sizeof s_ctx.ip - 1);
    memcpy(s_ctx.ip, ip, len);
    stay_apsta = s_ctx.stay_apsta;
    xSemaphoreGive(s_ctx.lock);

    (void)esp_timer_stop(s_reconnect_timer);
    retry_window_cancel();

    wifi_ap_record_t ap;
    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK)
    {
        xSemaphoreTake(s_ctx.lock, portMAX_DELAY);
        s_ctx.rssi = ap.rssi;
        xSemaphoreGive(s_ctx.lock);
    }

    ESP_LOGI(TAG, "got ip %s (apsta=%d)", ip, (int)stay_apsta);
    wifi_mgr_post_event(WIFI_MGR_EVENT_CONNECTED, 0);
}

static void worker_switch_sta(void)
{
    /* 延迟切 STA 与"进入配网"可能并发：配网中绝对不能关掉 AP，否则设备失联 */
    bool allow;
    xSemaphoreTake(s_ctx.lock, portMAX_DELAY);
    allow = (s_ctx.state != WIFI_MGR_STATE_AP_CONFIG) && !s_ctx.stop_reconnect;
    xSemaphoreGive(s_ctx.lock);
    if (!allow)
    {
        ESP_LOGI(TAG, "skip sta-only switch (provisioning in progress)");
        return;
    }

    esp_err_t err = wifi_mode_set_mode(WIFI_MODE_STA);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "switch to sta failed: %s", esp_err_to_name(err));
        return;
    }
    xSemaphoreTake(s_ctx.lock, portMAX_DELAY);
    s_ctx.stay_apsta = false;
    xSemaphoreGive(s_ctx.lock);
    ESP_LOGI(TAG, "switched to sta-only mode");
}

static void worker_factory_reset(void)
{
    /* 工厂重置：强制清 NVS 并进入配网，模式切换逻辑统一由 enter_ap_config_now 处理 */
    enter_ap_config_now(WIFI_MGR_AP_TRIGGER_FACTORY_RESET);

    xSemaphoreTake(s_ctx.lock, portMAX_DELAY);
    s_ctx.ssid_len = 0;
    s_ctx.ssid[0] = '\0';
    s_ctx.ip[0] = '\0';
    xSemaphoreGive(s_ctx.lock);

    wifi_mgr_post_event(WIFI_MGR_EVENT_FACTORY_RESET_DONE, 0);
}

static void wifi_mgr_task(void *arg)
{
    (void)arg;
    wifi_mgr_cmd_t cmd;

    for (;;)
    {
        if (xQueueReceive(s_cmd_q, &cmd, portMAX_DELAY) != pdTRUE)
        {
            continue;
        }
        switch (cmd.id)
        {
        case CMD_CONNECT:
            worker_connect(&cmd);
            break;
        case CMD_DISCONNECTED:
            worker_disconnected(cmd.reason);
            break;
        case CMD_GOT_IP:
            worker_got_ip(cmd.ip);
            break;
        case CMD_RECONNECT:
        {
            /* 定时器回调可能早于"进入配网"入队，此处必须二次校验，避免配网中又去连 STA */
            bool stopped;
            xSemaphoreTake(s_ctx.lock, portMAX_DELAY);
            stopped = s_ctx.stop_reconnect || s_ctx.connected;
            xSemaphoreGive(s_ctx.lock);
            if (stopped)
            {
                break;
            }
            if (esp_wifi_connect() != ESP_OK)
            {
                schedule_reconnect();
            }
            break;
        }
        case CMD_RETRY_EXPIRE:
        {
            bool enter = false;
            xSemaphoreTake(s_ctx.lock, portMAX_DELAY);
            if (s_ctx.retry_window)
            {
                s_ctx.retry_window = false;
                enter = !s_ctx.connected && !s_ctx.stop_reconnect && !s_ctx.verifying;
            }
            xSemaphoreGive(s_ctx.lock);
            if (enter)
            {
                ESP_LOGW(TAG, "reconnect window (%d ms) expired, enter provisioning",
                         (int)WIFI_MGR_RETRY_WINDOW_MS);
                enter_ap_config_now(WIFI_MGR_AP_TRIGGER_AUTH_FAIL);
            }
            break;
        }
        case CMD_SWITCH_STA:
            worker_switch_sta();
            break;
        case CMD_ENTER_AP_CONFIG:
            enter_ap_config_now((wifi_mgr_ap_trigger_t)cmd.reason);
            break;
        case CMD_FACTORY_RESET:
            worker_factory_reset();
            break;
        default:
            break;
        }
    }
}

/* ---------------- 初始化 ---------------- */

esp_err_t wifi_mgr_init(void)
{
    if (s_inited)
    {
        return ESP_OK;
    }

    memset(&s_ctx, 0, sizeof s_ctx);
    s_ctx.lock = xSemaphoreCreateMutex();
    s_evt_q = xQueueCreate(WIFI_MGR_EVT_QUEUE_LEN, sizeof(wifi_mgr_event_msg_t));
    s_cmd_q = xQueueCreate(WIFI_MGR_CMD_QUEUE_LEN, sizeof(wifi_mgr_cmd_t));
    s_defer_eg = xEventGroupCreate();
    if (s_ctx.lock == NULL || s_evt_q == NULL || s_cmd_q == NULL || s_defer_eg == NULL)
    {
        return ESP_ERR_NO_MEM;
    }

    ESP_RETURN_ON_ERROR(wifi_config_init(), TAG, "nvs init failed");
    ESP_RETURN_ON_ERROR(wifi_mode_init(), TAG, "wifi mode init failed");
    ESP_RETURN_ON_ERROR(wifi_scan_init(), TAG, "wifi scan init failed");

    const esp_timer_create_args_t timer_args = {
        .callback = reconnect_timer_cb,
        .name = "wifi_reconnect",
    };
    ESP_RETURN_ON_ERROR(esp_timer_create(&timer_args, &s_reconnect_timer),
                        TAG, "create reconnect timer failed");

    const esp_timer_create_args_t win_args = {
        .callback = retry_win_timer_cb,
        .name = "wifi_retry_win",
    };
    ESP_RETURN_ON_ERROR(esp_timer_create(&win_args, &s_retry_win_timer),
                        TAG, "create retry window timer failed");

    ESP_RETURN_ON_ERROR(
        esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                            wifi_mgr_event_handler, NULL, NULL),
        TAG, "register wifi event failed");
    ESP_RETURN_ON_ERROR(
        esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                            wifi_mgr_event_handler, NULL, NULL),
        TAG, "register ip event failed");

    if (xTaskCreate(wifi_mgr_task, "wifi_mgr", WIFI_MGR_TASK_STACK, NULL,
                    WIFI_MGR_TASK_PRIO, &s_mgr_task) != pdPASS)
    {
        return ESP_ERR_NO_MEM;
    }
    if (xTaskCreate(wifi_mgr_evt_task, "wifi_evt", WIFI_MGR_EVT_TASK_STACK, NULL,
                    WIFI_MGR_EVT_TASK_PRIO, &s_evt_task) != pdPASS)
    {
        return ESP_ERR_NO_MEM;
    }

    s_ctx.state = WIFI_MGR_STATE_IDLE;
    s_inited = true;
    return ESP_OK;
}

/* ---------------- 公共 API ---------------- */

esp_err_t wifi_mgr_start(const char *ssid, const char *password)
{
    if (!s_inited)
    {
        return ESP_ERR_INVALID_STATE;
    }

    if (ssid != NULL)
    {
        return wifi_mgr_connect(ssid, password);
    }

    wifi_cred_t cred;
    esp_err_t err = wifi_config_load(&cred);
    xSemaphoreTake(s_ctx.lock, portMAX_DELAY);
    s_ctx.nvs_has_config = (err == ESP_OK);
    xSemaphoreGive(s_ctx.lock);
    if (err == ESP_OK)
    {
        wifi_mgr_cmd_t cmd = {.id = CMD_CONNECT};
        cmd.verify = 0; /* 开机自动连接：失败走退避 + 重连窗口 */
        cmd.ssid_len = cred.ssid_len;
        memcpy(cmd.ssid, cred.ssid, cred.ssid_len);
        cmd.pwd_len = cred.pwd_len;
        memcpy(cmd.password, cred.password, cred.pwd_len);
        return post_cmd(&cmd);
    }

    if (err != ESP_ERR_NVS_NOT_FOUND)
    {
        ESP_LOGW(TAG, "load credentials failed: %s", esp_err_to_name(err));
    }
    ESP_LOGI(TAG, "no credentials, enter provisioning");
    /* 首次上电无配置：不属于任何异常触发，trigger=none */
    wifi_mgr_cmd_t cmd = {.id = CMD_ENTER_AP_CONFIG};
    cmd.reason = (uint8_t)WIFI_MGR_AP_TRIGGER_NONE;
    return post_cmd(&cmd);
}

esp_err_t wifi_mgr_connect(const char *ssid, const char *password)
{
    if (!s_inited)
    {
        return ESP_ERR_INVALID_STATE;
    }
    if (ssid == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    size_t ssid_len = strlen(ssid);
    size_t pwd_len = (password != NULL) ? strlen(password) : 0;
    if (ssid_len == 0 || ssid_len > WIFI_MGR_SSID_MAX_LEN ||
        pwd_len > WIFI_MGR_PASSWORD_MAX_LEN)
    {
        return ESP_ERR_INVALID_ARG;
    }

    /* 只做参数校验与入队：NVS 写入放到 worker，避免在 httpd 任务里落盘 */
    wifi_mgr_cmd_t cmd = {.id = CMD_CONNECT};
    cmd.verify = 1; /* 用户新提交的凭据：关联失败立即回配网，不重试 */
    cmd.ssid_len = (uint8_t)ssid_len;
    memcpy(cmd.ssid, ssid, ssid_len);
    cmd.pwd_len = (uint8_t)pwd_len;
    if (pwd_len > 0)
    {
        memcpy(cmd.password, password, pwd_len);
    }
    return post_cmd(&cmd);
}

esp_err_t wifi_mgr_request_ap_config(wifi_mgr_ap_trigger_t trigger)
{
    if (!s_inited)
    {
        return ESP_ERR_INVALID_STATE;
    }
    if (trigger != WIFI_MGR_AP_TRIGGER_LONG_PRESS &&
        trigger != WIFI_MGR_AP_TRIGGER_AUTH_FAIL &&
        trigger != WIFI_MGR_AP_TRIGGER_FACTORY_RESET &&
        trigger != WIFI_MGR_AP_TRIGGER_NONE)
    {
        return ESP_ERR_INVALID_ARG;
    }
    wifi_mgr_cmd_t cmd = {.id = CMD_ENTER_AP_CONFIG};
    cmd.reason = (uint8_t)trigger;
    return post_cmd(&cmd);
}

esp_err_t wifi_mgr_enter_ap_config(void)
{
    /* 通用入口：保留 NVS 凭据（与自动回配网一致） */
    return wifi_mgr_request_ap_config(WIFI_MGR_AP_TRIGGER_AUTH_FAIL);
}

esp_err_t wifi_mgr_factory_reset(void)
{
    if (!s_inited)
    {
        return ESP_ERR_INVALID_STATE;
    }
    wifi_mgr_cmd_t cmd = {.id = CMD_FACTORY_RESET};
    return post_cmd(&cmd);
}

bool wifi_mgr_is_connected(void)
{
    bool connected = false;
    if (s_inited)
    {
        xSemaphoreTake(s_ctx.lock, portMAX_DELAY);
        connected = s_ctx.connected;
        xSemaphoreGive(s_ctx.lock);
    }
    return connected;
}

wifi_mgr_state_t wifi_mgr_get_state(void)
{
    wifi_mgr_state_t state = WIFI_MGR_STATE_IDLE;
    if (s_inited)
    {
        xSemaphoreTake(s_ctx.lock, portMAX_DELAY);
        state = s_ctx.state;
        xSemaphoreGive(s_ctx.lock);
    }
    return state;
}

esp_err_t wifi_mgr_get_status(wifi_mgr_status_t *out)
{
    if (!s_inited || out == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    xSemaphoreTake(s_ctx.lock, portMAX_DELAY);
    out->connected = s_ctx.connected;
    out->state = s_ctx.state;
    memcpy(out->ssid, s_ctx.ssid, sizeof out->ssid);
    memcpy(out->ip, s_ctx.ip, sizeof out->ip);
    out->rssi = s_ctx.rssi;
    out->last_reason = s_ctx.last_reason;
    out->auth_fail_count = s_ctx.cred_fail_cnt;
    out->last_ap_enter_reason = s_ctx.last_ap_reason;
    out->nvs_has_config = s_ctx.nvs_has_config;
    out->attempt = s_ctx.attempt;
    xSemaphoreGive(s_ctx.lock);

    if (out->connected)
    {
        int8_t rssi = 0;
        if (wifi_mgr_get_rssi(&rssi) == ESP_OK)
        {
            out->rssi = rssi;
        }
    }
    return ESP_OK;
}

esp_err_t wifi_mgr_get_rssi(int8_t *rssi)
{
    if (!s_inited || rssi == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    xSemaphoreTake(s_ctx.lock, portMAX_DELAY);
    bool connected = s_ctx.connected;
    xSemaphoreGive(s_ctx.lock);
    if (!connected)
    {
        return ESP_ERR_INVALID_STATE;
    }

    wifi_ap_record_t ap;
    memset(&ap, 0, sizeof ap);
    esp_err_t err = esp_wifi_sta_get_ap_info(&ap);
    if (err != ESP_OK)
    {
        return err;
    }

    xSemaphoreTake(s_ctx.lock, portMAX_DELAY);
    s_ctx.rssi = ap.rssi;
    xSemaphoreGive(s_ctx.lock);
    *rssi = ap.rssi;
    return ESP_OK;
}

esp_err_t wifi_mgr_register_listener(wifi_mgr_event_cb_t cb, void *user_ctx)
{
    if (!s_inited)
    {
        return ESP_ERR_INVALID_STATE;
    }
    if (cb == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err = ESP_ERR_NO_MEM;
    xSemaphoreTake(s_ctx.lock, portMAX_DELAY);
    for (size_t i = 0; i < WIFI_MGR_MAX_LISTENERS; i++)
    {
        if (s_ctx.listeners[i] == cb)
        {
            s_ctx.listener_ctx[i] = user_ctx;
            err = ESP_OK;
            break;
        }
        if (s_ctx.listeners[i] == NULL)
        {
            s_ctx.listeners[i] = cb;
            s_ctx.listener_ctx[i] = user_ctx;
            err = ESP_OK;
            break;
        }
    }
    xSemaphoreGive(s_ctx.lock);
    return err;
}

esp_err_t wifi_mgr_unregister_listener(wifi_mgr_event_cb_t cb)
{
    if (!s_inited)
    {
        return ESP_ERR_INVALID_STATE;
    }
    if (cb == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err = ESP_ERR_NOT_FOUND;
    xSemaphoreTake(s_ctx.lock, portMAX_DELAY);
    for (size_t i = 0; i < WIFI_MGR_MAX_LISTENERS; i++)
    {
        if (s_ctx.listeners[i] == cb)
        {
            s_ctx.listeners[i] = NULL;
            s_ctx.listener_ctx[i] = NULL;
            err = ESP_OK;
            break;
        }
    }
    xSemaphoreGive(s_ctx.lock);
    return err;
}

esp_err_t wifi_mgr_request_deferred_sta_switch(uint32_t timeout_ms)
{
    if (!s_inited || timeout_ms == 0)
    {
        return ESP_ERR_INVALID_ARG;
    }

    xSemaphoreTake(s_ctx.lock, portMAX_DELAY);
    bool running = s_ctx.defer_running;
    xSemaphoreGive(s_ctx.lock);
    if (running)
    {
        return ESP_ERR_INVALID_STATE;
    }

    xEventGroupClearBits(s_defer_eg, DEFER_BIT_READY | DEFER_BIT_CANCEL | DEFER_BIT_DONE);
    if (xTaskCreate(deferred_sta_task, "wifi_defer", WIFI_MGR_DEFER_TASK_STACK,
                    (void *)(uintptr_t)timeout_ms, WIFI_MGR_DEFER_TASK_PRIO,
                    &s_defer_task) != pdPASS)
    {
        s_defer_task = NULL;
        return ESP_ERR_NO_MEM;
    }

    xSemaphoreTake(s_ctx.lock, portMAX_DELAY);
    s_ctx.defer_running = true;
    xSemaphoreGive(s_ctx.lock);
    return ESP_OK;
}

esp_err_t wifi_mgr_notify_uplink_ready(void)
{
    if (!s_inited)
    {
        return ESP_ERR_INVALID_STATE;
    }

    xSemaphoreTake(s_ctx.lock, portMAX_DELAY);
    bool running = s_ctx.defer_running;
    xSemaphoreGive(s_ctx.lock);
    if (!running)
    {
        return ESP_ERR_INVALID_STATE;
    }

    xEventGroupSetBits(s_defer_eg, DEFER_BIT_READY);
    return ESP_OK;
}

esp_err_t wifi_mgr_switch_to_sta(void)
{
    if (!s_inited)
    {
        return ESP_ERR_INVALID_STATE;
    }
    wifi_mgr_cmd_t cmd = {.id = CMD_SWITCH_STA};
    return post_cmd(&cmd);
}
