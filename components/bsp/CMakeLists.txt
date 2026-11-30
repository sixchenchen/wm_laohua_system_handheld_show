set(bsp_srcs
    "src/bsp.c"
    "src/key/key.c"
    "src/i2c_bus/i2c_bus.c"
)

idf_component_register(
    SRCS ${bsp_srcs}
    INCLUDE_DIRS "include"   # 永远只暴露 include 目录
    # bsp 的公共头仅使用 esp_err.h 等 IDF 公共依赖，不直接暴露 chal 类型
    # chal 仅在 .c 中调用，因此放 PRIV_REQUIRES，避免向 drivers/app 泄漏
    PRIV_REQUIRES
        chal
)
