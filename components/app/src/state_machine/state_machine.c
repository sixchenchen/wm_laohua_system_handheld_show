#include "app/state_machine/state_machine.h"

static app_state_t s_state = APP_STATE_INIT;

void app_state_machine_init(void)
{
    s_state = APP_STATE_INIT;
}

void app_state_machine_step(void)
{
    switch (s_state) {
    case APP_STATE_INIT:
        /* TODO: 业务初始化完成后再进入运行态 */
        s_state = APP_STATE_RUNNING;
        break;

        
    case APP_STATE_RUNNING:
        /* TODO: 周期业务处理 */
        break;

    case APP_STATE_ERROR:
    default:
        s_state = APP_STATE_ERROR;
        break;
    }
}

app_state_t app_state_machine_get(void)
{
    return s_state;
}
