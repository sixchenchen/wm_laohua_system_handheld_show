#include "services/wifi_mgr/wifi_mgr.h"

#include "esp_log.h"

static const char *TAG = "svc_wifi";

static wifi_mgr_state_t s_state = WIFI_MGR_STATE_IDLE;

esp_err_t wifi_mgr_init(void)
{
    ESP_LOGI(TAG, "wifi_mgr_init (TODO: 初始化 esp_netif / esp_event / esp_wifi)");
    s_state = WIFI_MGR_STATE_IDLE;
    return ESP_OK;
}

esp_err_t wifi_mgr_start(const char *ssid, const char *password)
{
    (void)ssid;
    (void)password;
    /* TODO: 配置 STA 并调用 esp_wifi_start / esp_wifi_connect */
    return ESP_ERR_NOT_SUPPORTED;
}

bool wifi_mgr_is_connected(void)
{
    return s_state == WIFI_MGR_STATE_CONNECTED;
}

wifi_mgr_state_t wifi_mgr_get_state(void)
{
    return s_state;
}
