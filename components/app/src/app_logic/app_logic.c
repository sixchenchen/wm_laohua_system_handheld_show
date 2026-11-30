#include "app/app_logic/app_logic.h"

#include "app/net_orchestrator/net_orchestrator.h"
#include "app/state_machine/state_machine.h"
#include "bsp/key/key.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "services/http_server/http_server.h"
#include "services/ota/ota.h"
#include "services/storage/storage.h"
#include "services/wifi_mgr/wifi_mgr.h"

static const char *TAG = "app";

#define APP_TASK_STACK_SIZE 4096
#define APP_TASK_PRIORITY 5
#define APP_TASK_PERIOD_MS 100

#define APP_KEY_TASK_STACK 4096
#define APP_KEY_TASK_PRIORITY 5
#define APP_KEY_QUEUE_LEN 8

typedef struct
{
    bsp_key_id_t key;
    key_event_t event;
} app_key_msg_t;

static TaskHandle_t s_app_task = NULL;
static TaskHandle_t s_key_task = NULL;
static QueueHandle_t s_key_queue = NULL;

/* 回调运行在 BSP 扫描任务上下文：只做轻量投递，耗时逻辑交给 app_key_task */
static void app_on_key_event(bsp_key_id_t key, key_event_t event, void *user_ctx)
{
    (void)user_ctx;

    app_key_msg_t msg = {.key = key, .event = event};
    if (xQueueSend(s_key_queue, &msg, 0) != pdTRUE)
    {
        ESP_LOGW(TAG, "key queue full, event %d dropped", (int)event);
    }
}

/* 运行在 wifi_mgr 事件分发任务：只做模式切换，禁止阻塞 */
static void app_on_wifi_event(const wifi_mgr_event_msg_t *msg, void *user_ctx)
{
    (void)user_ctx;

    switch (msg->id)
    {
    case WIFI_MGR_EVENT_AP_CONFIG_MODE_ENTERED:
    case WIFI_MGR_EVENT_FACTORY_RESET_DONE:
        (void)http_server_set_mode(HTTP_SERVER_MODE_PROVISIONING);
        break;
    case WIFI_MGR_EVENT_CONNECTED:
        (void)http_server_set_mode(HTTP_SERVER_MODE_ADMIN);
        break;
    default:
        break;
    }
}

/* 按键业务分发任务：在这里执行业务逻辑 */
static void app_key_task(void *arg)
{
    (void)arg;

    app_key_msg_t msg;
    while (1)
    {
        if (xQueueReceive(s_key_queue, &msg, portMAX_DELAY) == pdTRUE)
        {
            switch (msg.event)
            {
            case KEY_EVENT_PRESSED:
                ESP_LOGI(TAG, "key %d pressed", (int)msg.key);
                break;
            case KEY_EVENT_RELEASED:
                ESP_LOGI(TAG, "key %d released", (int)msg.key);
                break;
            case KEY_EVENT_LONG_PRESSED:
            {
                ESP_LOGW(TAG, "key %d long pressed: enter provisioning (policy=%s)",
                         (int)msg.key, wifi_mgr_ap_policy_str());
                /* 已在配网模式时不再重复切换：重复切 APSTA 会短暂踢掉已接入的配网页面 */
                if (wifi_mgr_get_state() != WIFI_MGR_STATE_AP_CONFIG)
                {
                    esp_err_t err = wifi_mgr_request_ap_config(WIFI_MGR_AP_TRIGGER_LONG_PRESS);
                    if (err != ESP_OK)
                    {
                        ESP_LOGE(TAG, "request ap config failed: %s", esp_err_to_name(err));
                    }
                }
                else
                {
                    ESP_LOGI(TAG, "already in provisioning mode, request ignored");
                }
                break;
            }
            default:
                break;
            }
        }
    }
}

static void app_task(void *arg)
{
    (void)arg;
    while (1)
    {
        app_state_machine_step();
        vTaskDelay(pdMS_TO_TICKS(APP_TASK_PERIOD_MS));
    }
}

esp_err_t app_init(void)
{
    ESP_LOGI(TAG, "app_init");

    /* 业务层只依赖 services 层 */
    ESP_RETURN_ON_ERROR(storage_init(), TAG, "storage_init failed");
    ESP_RETURN_ON_ERROR(wifi_mgr_init(), TAG, "wifi_mgr_init failed");
    ESP_RETURN_ON_ERROR(ota_init(), TAG, "ota_init failed");

    /* WiFi → MQTT 编排：MQTT 尚未接入时 mqtt = NULL，退化为仅延迟切 STA */
    const net_orchestrator_cfg_t orch_cfg = {
        .mqtt = NULL,
        .uplink_ready_timeout_ms = 10000,
    };
    ESP_RETURN_ON_ERROR(net_orchestrator_init(&orch_cfg), TAG, "net_orchestrator_init failed");

    /* HTTP 模式跟随 WiFi 状态在 app 层切换，services 互不反向依赖 */
    ESP_RETURN_ON_ERROR(wifi_mgr_register_listener(app_on_wifi_event, NULL), TAG,
                        "register wifi listener failed");

    /* 按键事件：BSP 只负责采集与回调，业务分发在 app 层完成 */
    s_key_queue = xQueueCreate(APP_KEY_QUEUE_LEN, sizeof(app_key_msg_t));
    if (s_key_queue == NULL)
    {
        ESP_LOGE(TAG, "create key queue failed");
        return ESP_ERR_NO_MEM;
    }

    /* bsp_init() 中已调用过，重复调用是幂等的 */
    ESP_RETURN_ON_ERROR(bsp_key_init(), TAG, "bsp_key_init failed");
    ESP_RETURN_ON_ERROR(bsp_key_register_callback(BSP_KEY_BOOT_ID, app_on_key_event, NULL),
                        TAG, "register key callback failed");

    if (xTaskCreate(app_key_task, "app_key", APP_KEY_TASK_STACK, NULL,
                    APP_KEY_TASK_PRIORITY, &s_key_task) != pdPASS)
    {
        s_key_task = NULL;
        ESP_LOGE(TAG, "create key task failed");
        return ESP_ERR_NO_MEM;
    }

    app_state_machine_init();
    return ESP_OK;
}

esp_err_t app_start(void)
{
    if (s_app_task != NULL)
    {
        return ESP_ERR_INVALID_STATE;
    }

    /* 先起 HTTP，保证无凭据进入配网时页面立即可达 */
    esp_err_t err = http_server_start(HTTP_SERVER_MODE_ADMIN);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE)
    {
        ESP_LOGE(TAG, "http_server_start failed: %s", esp_err_to_name(err));
        return err;
    }

    ESP_RETURN_ON_ERROR(net_orchestrator_start(), TAG, "net_orchestrator_start failed");

    /* NULL/NULL：从 NVS 加载；无配置则自动进入 AP 配网 */
    ESP_RETURN_ON_ERROR(wifi_mgr_start(NULL, NULL), TAG, "wifi_mgr_start failed");

    BaseType_t ret = xTaskCreate(app_task, "app_task", APP_TASK_STACK_SIZE, NULL,
                                 APP_TASK_PRIORITY, &s_app_task);
    if (ret != pdPASS)
    {
        s_app_task = NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
