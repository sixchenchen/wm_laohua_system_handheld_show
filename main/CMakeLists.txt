idf_component_register(
    SRCS "main.c"
    INCLUDE_DIRS ""           # main 不对外提供公共头文件
    PRIV_REQUIRES
        app
        bsp
)
