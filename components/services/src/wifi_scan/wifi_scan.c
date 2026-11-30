#include "services/wifi_scan/wifi_scan.h"

#include <inttypes.h>
#include <string.h>

#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "wifi_scan";

#define WIFI_SCAN_DEFAULT_TIMEOUT_MS 15000

typedef enum
{
    SCAN_IDLE = 0,
    SCAN_SYNC,
    SCAN_ASYNC,
} scan_mode_t;

/* s_lock 保护以下全部字段：s_mode / 回调 / 结果缓存。
 * 回调与 WiFi API 调用均在锁外执行，避免持锁进入驱动。 */
static SemaphoreHandle_t s_lock;
static SemaphoreHandle_t s_done_sem;
static scan_mode_t s_mode;
static wifi_scan_done_cb_t s_cb;
static void *s_cb_ctx;
static wifi_scan_ap_t s_cache[WIFI_SCAN_MAX_RESULTS];
static size_t s_cache_count;
static bool s_has_result;
static esp_err_t s_last_err;
static esp_event_handler_instance_t s_handler;
static bool s_inited;

/* 需持有 s_lock 调用：把驱动中的扫描结果搬进缓存 */
static esp_err_t collect_locked(void)
{
    uint16_t num = 0;
    s_cache_count = 0;
    s_has_result = false;

    esp_err_t err = esp_wifi_scan_get_ap_num(&num);
    if (err != ESP_OK)
    {
        return err;
    }
    if (num == 0)
    {
        (void)esp_wifi_clear_ap_list(); /* 0 个 AP：显式释放，避免残留 */
        s_has_result = true;
        return ESP_OK;
    }

    size_t count = 0;
    for (uint16_t i = 0; i < num && count < WIFI_SCAN_MAX_RESULTS; i++)
    {
        wifi_ap_record_t rec;
        memset(&rec, 0, sizeof rec);
        err = esp_wifi_scan_get_ap_record(&rec);
        if (err != ESP_OK)
        {
            break;
        }
        wifi_scan_ap_t *ap = &s_cache[count];
        memset(ap, 0, sizeof *ap);
        size_t ssid_len = strnlen((const char *)rec.ssid, WIFI_SCAN_SSID_MAX_LEN);
        memcpy(ap->ssid, rec.ssid, ssid_len);
        ap->rssi = rec.rssi;
        ap->channel = rec.primary;
        ap->authmode = (uint8_t)rec.authmode;
        memcpy(ap->bssid, rec.bssid, sizeof ap->bssid);
        count++;
    }

    if (count < num)
    {
        (void)esp_wifi_clear_ap_list(); /* 超出上限或提前结束时释放剩余记录 */
    }
    s_cache_count = count;
    s_has_result = true;
    /* 仅部分记录成功时仍视为成功，避免配网页因个别异常记录拿不到列表 */
    return ESP_OK;
}

static void scan_event_handler(void *arg, esp_event_base_t base,
                               int32_t id, void *event_data)
{
    if (base != WIFI_EVENT || id != WIFI_EVENT_SCAN_DONE)
    {
        return;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    esp_err_t err = collect_locked();
    s_last_err = err;
    scan_mode_t mode = s_mode;
    wifi_scan_done_cb_t cb = s_cb;
    void *ctx = s_cb_ctx;
    size_t count = s_cache_count;
    s_mode = SCAN_IDLE;
    s_cb = NULL;
    s_cb_ctx = NULL;
    xSemaphoreGive(s_lock);

    if (mode == SCAN_SYNC)
    {
        xSemaphoreGive(s_done_sem);
    }
    else if (mode == SCAN_ASYNC && cb != NULL)
    {
        cb(err, count, ctx); /* 禁止在回调内阻塞 */
    }
}

esp_err_t wifi_scan_init(void)
{
    if (s_inited)
    {
        return ESP_OK;
    }

    s_lock = xSemaphoreCreateMutex();
    s_done_sem = xSemaphoreCreateBinary();
    if (s_lock == NULL || s_done_sem == NULL)
    {
        return ESP_ERR_NO_MEM;
    }

    ESP_RETURN_ON_ERROR(
        esp_event_handler_instance_register(WIFI_EVENT, WIFI_EVENT_SCAN_DONE,
                                            scan_event_handler, NULL, &s_handler),
        TAG, "register scan handler failed");

    s_inited = true;
    return ESP_OK;
}

static esp_err_t scan_kick(void)
{
    wifi_scan_config_t cfg = {
        .ssid = NULL,
        .bssid = NULL,
        .channel = 0,
        .show_hidden = true,
        .scan_type = WIFI_SCAN_TYPE_ACTIVE,
    };
    return esp_wifi_scan_start(&cfg, false); /* 非阻塞：结果走 SCAN_DONE */
}

esp_err_t wifi_scan_start_async(wifi_scan_done_cb_t cb, void *ctx)
{
    if (!s_inited || cb == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_mode != SCAN_IDLE)
    {
        xSemaphoreGive(s_lock);
        return ESP_ERR_INVALID_STATE;
    }
    s_mode = SCAN_ASYNC;
    s_cb = cb;
    s_cb_ctx = ctx;
    s_has_result = false;
    xSemaphoreGive(s_lock);

    esp_err_t err = scan_kick();
    if (err != ESP_OK)
    {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_mode = SCAN_IDLE;
        s_cb = NULL;
        s_cb_ctx = NULL;
        xSemaphoreGive(s_lock);
    }
    return err;
}

esp_err_t wifi_scan_start(wifi_scan_ap_t *out, size_t cap,
                          size_t *out_count, uint32_t timeout_ms)
{
    if (!s_inited || out == NULL || cap == 0 || out_count == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }
    if (timeout_ms == 0)
    {
        timeout_ms = WIFI_SCAN_DEFAULT_TIMEOUT_MS;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_mode != SCAN_IDLE)
    {
        xSemaphoreGive(s_lock);
        return ESP_ERR_INVALID_STATE;
    }
    s_mode = SCAN_SYNC;
    s_cb = NULL;
    s_cb_ctx = NULL;
    s_has_result = false;
    xSemaphoreGive(s_lock);
    (void)xSemaphoreTake(s_done_sem, 0); /* 丢弃可能残留的信号 */

    esp_err_t err = scan_kick();
    if (err != ESP_OK)
    {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_mode = SCAN_IDLE;
        xSemaphoreGive(s_lock);
        return err;
    }

    if (xSemaphoreTake(s_done_sem, pdMS_TO_TICKS(timeout_ms)) != pdTRUE)
    {
        /* 超时：若扫描恰好在超时边界完成，仍以缓存为准 */
        xSemaphoreTake(s_lock, portMAX_DELAY);
        bool done = s_has_result;
        esp_err_t last = s_last_err;
        if (s_mode == SCAN_SYNC)
        {
            s_mode = SCAN_IDLE;
        }
        if (done)
        {
            size_t n = s_cache_count < cap ? s_cache_count : cap;
            memcpy(out, s_cache, n * sizeof out[0]);
            *out_count = n;
        }
        xSemaphoreGive(s_lock);
        if (done)
        {
            return last;
        }
        ESP_LOGW(TAG, "sync scan timeout (%" PRIu32 " ms)", timeout_ms);
        return ESP_ERR_TIMEOUT;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    size_t n = s_cache_count < cap ? s_cache_count : cap;
    memcpy(out, s_cache, n * sizeof out[0]);
    *out_count = n;
    esp_err_t last = s_last_err;
    xSemaphoreGive(s_lock);
    return last;
}

esp_err_t wifi_scan_get_results(wifi_scan_ap_t *out, size_t cap, size_t *out_count)
{
    if (!s_inited || out == NULL || cap == 0 || out_count == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (!s_has_result)
    {
        xSemaphoreGive(s_lock);
        return ESP_ERR_INVALID_STATE;
    }
    size_t n = s_cache_count < cap ? s_cache_count : cap;
    memcpy(out, s_cache, n * sizeof out[0]);
    *out_count = n;
    xSemaphoreGive(s_lock);
    return ESP_OK;
}
