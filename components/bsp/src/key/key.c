#include "bsp/key/key.h"

#include "bsp/bsp_pins.h"
#include "chal/chal_gpio/chal_gpio.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "bsp_key";

#define BSP_KEY_TASK_NAME "bsp_key"
#define BSP_KEY_TASK_STACK 3072
#define BSP_KEY_TASK_PRIO 4

/* 逻辑编号 -> 物理引脚，全部来自 bsp_pins.h；BSP_KEY_NC 表示该按键未接入 */
static const int s_key_pins[BSP_KEY_NUM] = {
    [BSP_KEY_BOOT_ID] = BSP_KEY_BOOT,
    [BSP_KEY_USER_ID] = BSP_KEY_USER,
};

/* 每个按键的消抖与事件状态 */
typedef struct
{
    bsp_key_cb_t cb;      /* 事件回调 */
    void *user_ctx;       /* 用户上下文 */
    bool raw_last;        /* 上一次原始电平 */
    bool pressed;         /* 消抖后的稳定状态 */
    uint32_t debounce_ms; /* 当前原始电平已持续的时间 */
    uint32_t held_ms;     /* 按下已持续时间 */
    bool long_reported;   /* 长按事件是否已上报，避免重复触发 */
} key_ctx_t;

static key_ctx_t s_keys[BSP_KEY_NUM];
static TaskHandle_t s_scan_task = NULL;
static bool s_inited = false;

/* 保护回调指针与用户上下文的成对读写（扫描任务 vs 注册方可能在不同核心） */
static portMUX_TYPE s_key_mux = portMUX_INITIALIZER_UNLOCKED;

static inline bool key_valid(int key)
{
    return (key >= 0) && (key < BSP_KEY_NUM);
}

static inline bool key_ready(int key)
{
    return key_valid(key) && (s_key_pins[key] != BSP_KEY_NC);
}

/**
 * @brief 在扫描任务上下文中分发事件
 *
 * 回调指针的读取放在临界区内完成“快照”，调用回调本身在临界区之外执行，
 * 避免用户代码在临界区内阻塞或触发二次中断风暴。
 */
static void key_emit(bsp_key_id_t key, key_event_t event)
{
    bsp_key_cb_t cb;
    void *user_ctx;

    taskENTER_CRITICAL(&s_key_mux);
    cb = s_keys[key].cb;
    user_ctx = s_keys[key].user_ctx;
    taskEXIT_CRITICAL(&s_key_mux);

    if (cb != NULL)
    {
        cb(key, event, user_ctx);
    }
}

/**
 * @brief 单个按键的状态机推进（每个扫描周期调用一次，非阻塞）
 */
static void key_poll(bsp_key_id_t key)
{
    key_ctx_t *ctx = &s_keys[key];
    bool raw = (chal_gpio_read(s_key_pins[key]) == BSP_KEY_ACTIVE_LEVEL);

    /* 原始电平变化：重新计时，等待消抖 */
    if (raw != ctx->raw_last)
    {
        ctx->raw_last = raw;
        ctx->debounce_ms = 0;
        return;
    }

    /* 原始电平稳定，累计稳定时间 */
    if (ctx->debounce_ms < BSP_KEY_DEBOUNCE_MS)
    {
        ctx->debounce_ms += BSP_KEY_SCAN_PERIOD_MS;
    }

    /* 稳定状态发生变化：上报按下 / 松开 */
    if ((ctx->debounce_ms >= BSP_KEY_DEBOUNCE_MS) && (raw != ctx->pressed))
    {
        ctx->pressed = raw;
        if (raw)
        {
            ctx->held_ms = 0;
            ctx->long_reported = false;
            key_emit(key, KEY_EVENT_PRESSED);
        }
        else
        {
            ctx->held_ms = 0;
            key_emit(key, KEY_EVENT_RELEASED);
        }
        return;
    }

    /* 持续按下：累计按住时长，到阈值只上报一次长按 */
    if (ctx->pressed && !ctx->long_reported)
    {
        if (ctx->held_ms < BSP_KEY_LONG_PRESS_MS)
        {
            ctx->held_ms += BSP_KEY_SCAN_PERIOD_MS;
        }
        if (ctx->held_ms >= BSP_KEY_LONG_PRESS_MS)
        {
            ctx->long_reported = true;
            key_emit(key, KEY_EVENT_LONG_PRESSED);
        }
    }
}

static void key_scan_task(void *arg)
{
    (void)arg;

    /* 绝对延时，避免逐周期累积漂移 */
    TickType_t last_wake = xTaskGetTickCount();
    const TickType_t period = pdMS_TO_TICKS(BSP_KEY_SCAN_PERIOD_MS);

    while (1)
    {
        for (int i = 0; i < BSP_KEY_NUM; i++)
        {
            if (key_ready(i))
            {
                key_poll((bsp_key_id_t)i);
            }
        }
        vTaskDelayUntil(&last_wake, period);
    }
}

esp_err_t bsp_key_init(void)
{
    if (s_inited)
    {
        return ESP_OK;
    }

    /* 低电平有效按键使用内部上拉，高电平有效按键使用内部下拉 */
    chal_gpio_pull_t pull = (BSP_KEY_ACTIVE_LEVEL == 0) ? CHAL_GPIO_PULL_UP : CHAL_GPIO_PULL_DOWN;

    for (int i = 0; i < BSP_KEY_NUM; i++)
    {
        if (!key_ready(i))
        {
            ESP_LOGW(TAG, "key %d not connected (BSP_KEY_NC), skipped", i);
            continue;
        }
        ESP_RETURN_ON_ERROR(chal_gpio_config(s_key_pins[i], CHAL_GPIO_MODE_INPUT, pull), TAG, "key %d gpio config failed", i);
    }

    BaseType_t ret = xTaskCreate(key_scan_task, BSP_KEY_TASK_NAME, BSP_KEY_TASK_STACK, NULL, BSP_KEY_TASK_PRIO, &s_scan_task);
    if (ret != pdPASS)
    {
        s_scan_task = NULL;
        ESP_LOGE(TAG, "create key scan task failed: %d", (int)ret);
        return ESP_ERR_NO_MEM;
    }

    s_inited = true;
    ESP_LOGI(TAG, "key init done (scan %dms, debounce %dms, long press %dms)",
             BSP_KEY_SCAN_PERIOD_MS, BSP_KEY_DEBOUNCE_MS, BSP_KEY_LONG_PRESS_MS);
    return ESP_OK;
}

esp_err_t bsp_key_register_callback(bsp_key_id_t key, bsp_key_cb_t cb, void *user_ctx)
{
    if (!key_valid(key) || (cb == NULL))
    {
        ESP_LOGE(TAG, "invalid arg: key=%d cb=%p", (int)key, (void *)cb);
        return ESP_ERR_INVALID_ARG;
    }
    if (!key_ready(key))
    {
        ESP_LOGW(TAG, "key %d not connected, register ignored", (int)key);
        return ESP_ERR_NOT_SUPPORTED;
    }

    taskENTER_CRITICAL(&s_key_mux);
    s_keys[key].user_ctx = user_ctx;
    s_keys[key].cb = cb;
    taskEXIT_CRITICAL(&s_key_mux);

    return ESP_OK;
}

bool bsp_key_is_pressed(bsp_key_id_t key)
{
    if (!key_ready(key))
    {
        return false;
    }
    return s_keys[key].pressed;
}
