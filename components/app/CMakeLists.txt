set(app_srcs
    "src/app_logic/app_logic.c"
    "src/state_machine/state_machine.c"
    "src/net_orchestrator/net_orchestrator.c"
)

idf_component_register(
    SRCS ${app_srcs}
    INCLUDE_DIRS "include"   # 永远只暴露 include 目录
    # 业务层向下依赖 services；按键等板级输入通过 BSP 统一入口获取
    PRIV_REQUIRES
        services
        bsp
        freertos
)
