#include "app/net_orchestrator/net_orchestrator.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "services/wifi_mgr/wifi_mgr.h"

static const char *TAG = "net_orch";

#define NET_ORCH_DEFAULT_TIMEOUT_MS  10000
#define NET_ORCH_EVT_QUEUE_LEN       8
#define NET_ORCH_TASK_STACK          4096
#define NET_ORCH_TASK_PRIO           6

static QueueHandle_t s_evt_q;
static TaskHandle_t  s_task;
static const net_mqtt_ops_t *s_mqtt;
static uint32_t      s_timeout_ms = NET_ORCH_DEFAULT_TIMEOUT_MS;

/* 以下两个字段仅由编排任务读写，不需要额外同步 */
static uint32_t      s_generation;      /* 每次连接/断连递增，丢弃过期异步结果 */
static bool          s_provisioning;    /* 本次上电是否经过配网模式 */
static bool          s_running;

/* 运行在 wifi_mgr 事件分发任务：只入队，禁止阻塞 */
static void orch_on_wifi_event(const wifi_mgr_event_msg_t *msg, void *user_ctx)
{
    (void)user_ctx;
    if (xQueueSend(s_evt_q, msg, 0) != pdTRUE) {
        ESP_LOGW(TAG, "event queue full, drop %d", (int)msg->id);
    }
}

static void orch_handle_connected(uint32_t generation)
{
    if (s_provisioning) {
        esp_err_t err = wifi_mgr_request_deferred_sta_switch(s_timeout_ms);
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
            /* 延迟切换建不起来时立即切纯 STA，避免设备长期停在 APSTA */
            ESP_LOGW(TAG, "defer switch unavailable (%s), switch now",
                     esp_err_to_name(err));
            (void)wifi_mgr_switch_to_sta();
        }
    }

    if (!s_running || s_mqtt == NULL) {
        return;
    }

    esp_err_t err = s_mqtt->start(false);
    if (err != ESP_OK) {
        /* 配置加载/连接失败：同步清理后回退默认 broker，只重试一次 */
        ESP_LOGW(TAG, "mqtt start failed (%s), retry with default broker",
                 esp_err_to_name(err));
        (void)s_mqtt->stop();
        err = s_mqtt->start(true);
    }
    if (generation != s_generation) {
        ESP_LOGW(TAG, "stale generation %u, drop mqtt result", (unsigned)generation);
        (void)s_mqtt->stop();
        return;
    }
    if (err == ESP_OK) {
        s_provisioning = false;
        (void)wifi_mgr_notify_uplink_ready();
    } else {
        ESP_LOGE(TAG, "mqtt unavailable: %s", esp_err_to_name(err));
    }
}

static void orch_task(void *arg)
{
    (void)arg;
    wifi_mgr_event_msg_t msg;

    for (;;) {
        if (xQueueReceive(s_evt_q, &msg, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        switch (msg.id) {
        case WIFI_MGR_EVENT_AP_CONFIG_MODE_ENTERED:
            s_provisioning = true;
            s_generation++;
            if (s_mqtt != NULL) {
                (void)s_mqtt->stop();
            }
            break;
        case WIFI_MGR_EVENT_CONNECTED:
            orch_handle_connected(++s_generation);
            break;
        case WIFI_MGR_EVENT_DISCONNECTED:
            s_generation++;
            if (s_mqtt != NULL) {
                (void)s_mqtt->stop();      /* 同步停止，不用 vTaskDelay 猜清理时机 */
            }
            break;
        case WIFI_MGR_EVENT_FACTORY_RESET_DONE:
            s_provisioning = true;
            break;
        default:
            break;
        }
    }
}

esp_err_t net_orchestrator_init(const net_orchestrator_cfg_t *cfg)
{
    if (cfg == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_task != NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    s_mqtt = cfg->mqtt;
    if (cfg->uplink_ready_timeout_ms != 0) {
        s_timeout_ms = cfg->uplink_ready_timeout_ms;
    }

    s_evt_q = xQueueCreate(NET_ORCH_EVT_QUEUE_LEN, sizeof(wifi_mgr_event_msg_t));
    if (s_evt_q == NULL) {
        return ESP_ERR_NO_MEM;
    }

    esp_err_t err = wifi_mgr_register_listener(orch_on_wifi_event, NULL);
    if (err != ESP_OK) {
        vQueueDelete(s_evt_q);
        s_evt_q = NULL;
        return err;
    }

    if (xTaskCreate(orch_task, "net_orch", NET_ORCH_TASK_STACK, NULL,
                    NET_ORCH_TASK_PRIO, &s_task) != pdPASS) {
        s_task = NULL;
        (void)wifi_mgr_unregister_listener(orch_on_wifi_event);
        vQueueDelete(s_evt_q);
        s_evt_q = NULL;
        return ESP_ERR_NO_MEM;
    }

    return ESP_OK;
}

esp_err_t net_orchestrator_start(void)
{
    if (s_task == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    s_running = true;
    return ESP_OK;
}

esp_err_t net_orchestrator_stop(void)
{
    if (s_task == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    s_running = false;
    if (s_mqtt != NULL) {
        (void)s_mqtt->stop();
    }
    return ESP_OK;
}
