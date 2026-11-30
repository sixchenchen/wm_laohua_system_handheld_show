#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 应用业务状态机
 */
typedef enum {
    APP_STATE_INIT = 0,
    APP_STATE_RUNNING,
    APP_STATE_ERROR,
} app_state_t;

/**
 * @brief 复位状态机
 */
void app_state_machine_init(void);

/**
 * @brief 推进一次状态机（由 app 主循环周期调用）
 */
void app_state_machine_step(void);

/**
 * @brief 获取当前状态
 */
app_state_t app_state_machine_get(void);

#ifdef __cplusplus
}
#endif
