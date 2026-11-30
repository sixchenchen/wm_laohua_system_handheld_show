#include "wifi_mode.h"

#include <string.h>

#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"

static const char *TAG = "wifi_mode";

#define WIFI_MODE_AP_SSID "WM-Laohua-Config"

static esp_netif_t *s_netif_sta;
static esp_netif_t *s_netif_ap;
static bool s_inited;

esp_err_t wifi_mode_set_ap_config(void)
{
    wifi_config_t cfg = {0};
    size_t len = strlen(WIFI_MODE_AP_SSID);

    memcpy(cfg.ap.ssid, WIFI_MODE_AP_SSID, len);
    cfg.ap.ssid_len = (uint8_t)len;
    cfg.ap.channel = 1;
    cfg.ap.max_connection = 4;
    cfg.ap.authmode = WIFI_AUTH_OPEN; /* 配网页需要手机可直接接入 */

    return esp_wifi_set_config(WIFI_IF_AP, &cfg);
}

esp_err_t wifi_mode_init(void)
{
    if (s_inited)
    {
        return ESP_OK;
    }

    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "esp_netif_init failed");

    esp_err_t err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE)
    {
        return err;
    }

    wifi_init_config_t init_cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&init_cfg), TAG, "esp_wifi_init failed");
    /* 凭据由 wifi_config 统一管理，WiFi 驱动自身不落 NVS */
    ESP_RETURN_ON_ERROR(esp_wifi_set_storage(WIFI_STORAGE_RAM), TAG, "esp_wifi_set_storage failed");

    s_netif_sta = esp_netif_create_default_wifi_sta();
    s_netif_ap = esp_netif_create_default_wifi_ap();
    if (s_netif_sta == NULL || s_netif_ap == NULL)
    {
        return ESP_ERR_NO_MEM;
    }

    ESP_RETURN_ON_ERROR(wifi_mode_set_ap_config(), TAG, "set ap config failed");
    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), TAG, "set sta mode failed");
    ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "esp_wifi_start failed");

    s_inited = true;
    ESP_LOGI(TAG, "wifi stack started, ap ssid=%s", WIFI_MODE_AP_SSID);
    return ESP_OK;
}

esp_err_t wifi_mode_set_mode(wifi_mode_t mode)
{
    return esp_wifi_set_mode(mode);
}

esp_err_t wifi_mode_sta_set_credentials(const char *ssid, size_t ssid_len,
                                        const char *password, size_t pwd_len)
{
    if (ssid == NULL || ssid_len == 0 || ssid_len > 32 ||
        pwd_len > 64 || (pwd_len > 0 && password == NULL))
    {
        return ESP_ERR_INVALID_ARG;
    }

    wifi_config_t cfg = {0};
    memcpy(cfg.sta.ssid, ssid, ssid_len); /* 32 字节 SSID 无 '\0'，合法 */
    if (pwd_len > 0)
    {
        memcpy(cfg.sta.password, password, pwd_len);
    }

    /* 不再硬编码 WPA2：以 OPEN 作为阈值下限，允许 WPA3-Only / SAE 路由器 */
    cfg.sta.threshold.authmode = WIFI_AUTH_OPEN;
    cfg.sta.pmf_cfg.capable = true;
    cfg.sta.pmf_cfg.required = false;
    cfg.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    cfg.sta.failure_retry_cnt = 0; /* 重连节奏由 wifi_mgr 的退避统一控制 */

    return esp_wifi_set_config(WIFI_IF_STA, &cfg);
}

bool wifi_mode_is_inited(void)
{
    return s_inited;
}
