set(drivers_srcs
    "src/display/display.c"
    "src/sensor/sensor.c"
)

idf_component_register(
    SRCS ${drivers_srcs}
    INCLUDE_DIRS "include"   # 永远只暴露 include 目录
    # 器件驱动在 .c 中通过 bsp 获取总线/引脚能力，公共头不暴露 bsp 类型
    PRIV_REQUIRES
        bsp
)
