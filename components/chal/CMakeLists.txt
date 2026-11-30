set(chal_srcs
    "src/chal_gpio/chal_gpio.c"
    "src/chal_i2c/chal_i2c.c"
)

idf_component_register(
    SRCS ${chal_srcs}
    INCLUDE_DIRS "include"   # 永远只暴露 include 目录
    # 公共头只使用 esp_err.h / stdint.h（esp_common 为 IDF 公共依赖）
    # esp_driver_gpio 仅在 .c 中使用，因此放 PRIV_REQUIRES，不向业务层泄漏
    PRIV_REQUIRES
        esp_driver_gpio
)
