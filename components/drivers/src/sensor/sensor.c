#include "drivers/sensor/sensor.h"

#include "bsp/bsp.h"
#include "esp_log.h"

static const char *TAG = "drv_sensor";

esp_err_t sensor_init(void)
{
    ESP_LOGI(TAG, "sensor_init (TODO: 接入传感器驱动)");
    /* TODO: 基于 bsp 的 I2C 总线完成器件探测与配置 */
    return ESP_OK;
}

esp_err_t sensor_read(sensor_sample_t *sample)
{
    if (sample == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    /* TODO: 读取真实传感器数据 */
    sample->temperature_c = 0.0f;
    sample->humidity_rh = 0.0f;
    return ESP_OK;
}
