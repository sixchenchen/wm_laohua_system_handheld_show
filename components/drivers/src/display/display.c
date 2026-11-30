#include "drivers/display/display.h"

#include "bsp/bsp.h"
#include "esp_log.h"

static const char *TAG = "drv_display";

esp_err_t display_init(void)
{
    ESP_LOGI(TAG, "display_init (TODO: 接入 LCD 驱动)");
    /* TODO: 使用 bsp 提供的能力完成 SPI/I2C 与面板初始化 */
    return ESP_OK;
}

esp_err_t display_get_info(display_info_t *info)
{
    if (info == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    /* TODO: 返回真实面板分辨率 */
    info->width = 0;
    info->height = 0;
    return ESP_OK;
}

esp_err_t display_clear(void)
{
    /* TODO: 清屏实现 */
    return ESP_OK;
}

esp_err_t display_flush(void)
{
    /* TODO: 帧提交实现 */
    return ESP_OK;
}
