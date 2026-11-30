#include "services/ota/ota.h"

#include "esp_log.h"

static const char *TAG = "svc_ota";

esp_err_t ota_init(void)
{
    ESP_LOGI(TAG, "ota_init (TODO: 初始化 esp_https_ota)");
    return ESP_OK;
}

esp_err_t ota_start(const char *url)
{
    (void)url;
    /* TODO: esp_https_ota 升级流程 + 回滚保护 */
    return ESP_ERR_NOT_SUPPORTED;
}
