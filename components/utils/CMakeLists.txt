set(utils_srcs
    "src/crc/crc.c"
    "src/ringbuf/ringbuf.c"
)

idf_component_register(
    SRCS ${utils_srcs}
    INCLUDE_DIRS "include"   # 永远只暴露 include 目录
    # utils 为纯软件基础层，不依赖任何硬件组件
)
