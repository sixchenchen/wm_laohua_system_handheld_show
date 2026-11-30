#include "services/storage/storage.h"

#include "esp_log.h"

static const char *TAG = "svc_storage";

esp_err_t storage_init(void)
{
    ESP_LOGI(TAG, "storage_init (TODO: nvs_flash_init)");
    return ESP_OK;
}

esp_err_t storage_set_blob(const char *key, const void *data, size_t len)
{
    (void)key;
    (void)data;
    (void)len;
    /* TODO: nvs_set_blob + nvs_commit */
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t storage_get_blob(const char *key, void *out, size_t *inout_len)
{
    (void)key;
    (void)out;
    (void)inout_len;
    /* TODO: nvs_get_blob */
    return ESP_ERR_NOT_SUPPORTED;
}
