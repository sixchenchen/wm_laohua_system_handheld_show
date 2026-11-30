#pragma once

#include <stdbool.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 板载按键逻辑编号
 *
 * 物理引脚由 bsp_pins.h 提供（BSP_KEY_BOOT / BSP_KEY_USER 等），本层不出现裸引脚号。
 */
typedef enum {
    BSP_KEY_BOOT_ID = 0,
    BSP_KEY_USER_ID,
    BSP_KEY_NUM,
} bsp_key_id_t;

/**
 * @brief 按键事件类型
 */
typedef enum {
    KEY_EVENT_PRESSED = 0,   /**< 按下（消抖后） */
    KEY_EVENT_RELEASED,      /**< 松开 */
    KEY_EVENT_LONG_PRESSED,  /**< 长按（达到 BSP_KEY_LONG_PRESS_MS） */
} key_event_t;

/**
 * @brief 按键事件回调
 *
 * 回调在 BSP 扫描任务上下文执行，务必保持简短，禁止阻塞或长时间耗时操作；
 * 需要复杂处理时请投递到业务任务/队列中。
 *
 * @param key      触发事件的按键编号
 * @param event    事件类型
 * @param user_ctx 注册时传入的上下文指针
 */
typedef void (*bsp_key_cb_t)(bsp_key_id_t key, key_event_t event, void *user_ctx);

/* ---------------- 消抖与扫描参数（可按需调整） ---------------- */
#define BSP_KEY_SCAN_PERIOD_MS  10   /**< 扫描周期 */
#define BSP_KEY_DEBOUNCE_MS     20   /**< 消抖时间（连续稳定多久才认可） */
#define BSP_KEY_LONG_PRESS_MS   2000 /**< 长按判定时间（进入 AP 配网） */

/**
 * @brief 初始化按键：配置 GPIO 输入（低电平有效，内部上拉）并创建扫描任务
 *
 * 重复调用安全，直接返回 ESP_OK。
 */
esp_err_t bsp_key_init(void);

/**
 * @brief 注册指定按键的事件回调
 *
 * @param key      按键编号
 * @param cb       回调函数（不可为 NULL）
 * @param user_ctx 用户上下文，原样回传到回调
 *
 * @return ESP_OK 成功；ESP_ERR_INVALID_ARG 参数非法；ESP_ERR_NOT_SUPPORTED 该按键未接入
 */
esp_err_t bsp_key_register_callback(bsp_key_id_t key, bsp_key_cb_t cb, void *user_ctx);

/**
 * @brief 查询按键当前消抖后的状态
 *
 * @return true 表示按下
 */
bool bsp_key_is_pressed(bsp_key_id_t key);

#ifdef __cplusplus
}
#endif
