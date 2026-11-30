#include "app/app_logic/app_logic.h"
#include "bsp/bsp.h"
#include "esp_err.h"
#include "esp_log.h"

static const char *TAG = "main";

void app_main(void)
{
    ESP_LOGI(TAG, "wm_laohua_system_show boot");

    /* 1. 板级硬件初始化（BSP 是硬件差异的唯一收敛点） */
    ESP_ERROR_CHECK(bsp_init());

    /* 2. 业务层初始化与启动（main 不做任何业务细节） */
    ESP_ERROR_CHECK(app_init());
    ESP_ERROR_CHECK(app_start());

    ESP_LOGI(TAG, "system started");
}
