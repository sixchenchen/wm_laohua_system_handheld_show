#include "bsp/bsp.h"

#include "esp_check.h"
#include "esp_log.h"

static const char *TAG = "bsp";

esp_err_t bsp_init(void)
{
    ESP_LOGI(TAG, "bsp_init begin (ESP32-S3, 16MB flash)");

    /* 板级外设依次初始化，任何一步失败都向上返回，避免带病运行 */
    ESP_RETURN_ON_ERROR(bsp_key_init(), TAG, "bsp_key_init failed");
    ESP_RETURN_ON_ERROR(i2c_bus_init(), TAG, "i2c_bus_init failed");

    ESP_LOGI(TAG, "bsp_init done");
    return ESP_OK;
}
