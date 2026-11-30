#include "wifi_config.h"

#include <string.h>

#include "esp_check.h"
#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *TAG = "wifi_config";

#define NVS_NAMESPACE        "wifi_cfg"
#define NVS_KEY_CRED         "cred"
#define NVS_KEY_LEGACY_SSID  "ssid"
#define NVS_KEY_LEGACY_PWD   "pwd"

static void erase_legacy_keys(void)
{
    nvs_handle_t handle;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle) != ESP_OK) {
        return;
    }
    (void)nvs_erase_key(handle, NVS_KEY_LEGACY_SSID);
    (void)nvs_erase_key(handle, NVS_KEY_LEGACY_PWD);
    (void)nvs_commit(handle);
    nvs_close(handle);
}

esp_err_t wifi_config_init(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "nvs init: %s, erase and retry", esp_err_to_name(err));
        ESP_RETURN_ON_ERROR(nvs_flash_erase(), TAG, "nvs erase failed");
        err = nvs_flash_init();
    }
    return err;
}

esp_err_t wifi_config_save(const char *ssid, size_t ssid_len,
                           const char *password, size_t pwd_len)
{
    if (ssid == NULL || ssid_len == 0 || ssid_len > WIFI_CRED_SSID_MAX_LEN) {
        return ESP_ERR_INVALID_ARG;
    }
    if (pwd_len > WIFI_CRED_PASSWORD_MAX_LEN || (pwd_len > 0 && password == NULL)) {
        return ESP_ERR_INVALID_ARG;
    }

    wifi_cred_t cred = { 0 };
    cred.ssid_len = (uint8_t)ssid_len;
    memcpy(cred.ssid, ssid, ssid_len);              /* 32 字节时无 '\0'，合法 */
    cred.pwd_len = (uint8_t)pwd_len;
    if (pwd_len > 0) {
        memcpy(cred.password, password, pwd_len);
    }

    nvs_handle_t handle;
    ESP_RETURN_ON_ERROR(nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle),
                        TAG, "nvs open failed");
    esp_err_t err = nvs_set_blob(handle, NVS_KEY_CRED, &cred, sizeof cred);
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    return err;
}

esp_err_t wifi_config_load(wifi_cred_t *out)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err != ESP_OK) {
        return (err == ESP_ERR_NVS_NOT_FOUND) ? ESP_ERR_NVS_NOT_FOUND : err;
    }

    size_t len = sizeof *out;
    err = nvs_get_blob(handle, NVS_KEY_CRED, out, &len);
    if (err == ESP_OK) {
        if (len != sizeof *out || out->ssid_len == 0 ||
            out->ssid_len > WIFI_CRED_SSID_MAX_LEN ||
            out->pwd_len > WIFI_CRED_PASSWORD_MAX_LEN) {
            nvs_close(handle);
            memset(out, 0, sizeof *out);
            return ESP_ERR_INVALID_SIZE;
        }
        nvs_close(handle);
        return ESP_OK;
    }
    if (err != ESP_ERR_NVS_NOT_FOUND) {
        nvs_close(handle);
        return err;
    }

    /* 兼容旧版以字符串 key 保存的配置，读出后迁移到 blob 格式 */
    char ssid[WIFI_CRED_SSID_MAX_LEN + 1] = { 0 };
    char pwd[WIFI_CRED_PASSWORD_MAX_LEN + 1] = { 0 };
    size_t ssid_len = sizeof ssid;
    size_t pwd_len = sizeof pwd;
    esp_err_t e1 = nvs_get_str(handle, NVS_KEY_LEGACY_SSID, ssid, &ssid_len);
    esp_err_t e2 = nvs_get_str(handle, NVS_KEY_LEGACY_PWD, pwd, &pwd_len);
    nvs_close(handle);

    if (e1 != ESP_OK || e2 != ESP_OK) {
        return ESP_ERR_NVS_NOT_FOUND;
    }

    memset(out, 0, sizeof *out);
    out->ssid_len = (uint8_t)strnlen(ssid, WIFI_CRED_SSID_MAX_LEN);
    memcpy(out->ssid, ssid, out->ssid_len);
    out->pwd_len = (uint8_t)strnlen(pwd, WIFI_CRED_PASSWORD_MAX_LEN);
    memcpy(out->password, pwd, out->pwd_len);

    (void)wifi_config_save(out->ssid, out->ssid_len, out->password, out->pwd_len);
    erase_legacy_keys();
    return ESP_OK;
}

esp_err_t wifi_config_erase(void)
{
    nvs_handle_t handle;
    ESP_RETURN_ON_ERROR(nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle),
                        TAG, "nvs open failed");
    esp_err_t err = nvs_erase_all(handle);
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    return err;
}
