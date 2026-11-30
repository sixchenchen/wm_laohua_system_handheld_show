set(services_srcs
    "src/wifi_mgr/wifi_mgr.c"
    "src/storage/storage.c"
    "src/ota/ota.c"
)

idf_component_register(
    SRCS ${services_srcs}
    INCLUDE_DIRS "include"   # 永远只暴露 include 目录
    # 服务层向下依赖 drivers；公共头不暴露 IDF 网络/NVS 类型
    PRIV_REQUIRES
        drivers
        esp_wifi
        esp_event
        nvs_flash
)
