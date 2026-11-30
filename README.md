# wm_laohua_system_show

基于 **ESP-IDF v6.x** 的 ESP32-S3（16MB Flash）分层工程模板。

## 分层依赖（严格单向，禁止反向 include）

```
main → app → services → drivers → bsp → chal → utils
```

- 上层可以依赖下层，下层严禁包含上层头文件。
- 每层单一职责：`chal` 只做芯片外设抽象，`bsp` 收敛板级差异，`drivers` 描述器件协议，
  `services` 提供系统能力，`app` 承载业务，`main` 只做启动编排。
- **注意**：芯片抽象层组件名为 `chal`（Chip HAL）。ESP-IDF 自带名为 `hal` 的组件，
  若自定义组件也命名为 `hal` 会覆盖 IDF 内部头文件（`hal/misc.h` 等）并导致构建失败。

## 目录结构

```
wm_laohua_system_show/
├── CMakeLists.txt                  # 工程入口，仅 project() 声明
├── partitions.csv                  # 16MB Flash 分区表（双 OTA + storage）
├── sdkconfig.defaults              # 通用默认配置
├── sdkconfig.defaults.esp32s3      # 芯片专属配置
├── .gitignore
│
├── components/
│   ├── utils/                      # L1 纯软件基础层，无硬件依赖
│   │   ├── include/utils/
│   │   │   ├── crc/crc.h
│   │   │   └── ringbuf/ringbuf.h
│   │   ├── src/
│   │   │   ├── crc/crc.c
│   │   │   └── ringbuf/ringbuf.c
│   │   └── CMakeLists.txt
│   │
│   ├── chal/                       # L2 芯片级硬件抽象（不感知具体板子）
│   │   ├── include/chal/
│   │   │   ├── chal_gpio/chal_gpio.h
│   │   │   └── chal_i2c/chal_i2c.h
│   │   ├── src/
│   │   │   ├── chal_gpio/chal_gpio.c
│   │   │   └── chal_i2c/chal_i2c.c
│   │   └── CMakeLists.txt
│   │
│   ├── bsp/                        # L3 板级支持包（硬件差异唯一收敛点）
│   │   ├── include/bsp/
│   │   │   ├── bsp.h               # 伞形头文件 + bsp_init()（顶层，不放进模块目录）
│   │   │   ├── bsp_pins.h          # 引脚/电平/总线参数唯一真源（顶层，不放进模块目录）
│   │   │   ├── key/key.h
│   │   │   └── i2c_bus/i2c_bus.h
│   │   ├── src/
│   │   │   ├── bsp.c               # 与 include/bsp/bsp.h 对应（顶层）
│   │   │   ├── key/key.c
│   │   │   └── i2c_bus/i2c_bus.c
│   │   └── CMakeLists.txt
│   │
│   ├── drivers/                    # L4 器件驱动（屏幕、传感器等）
│   │   ├── include/drivers/
│   │   │   ├── display/display.h
│   │   │   └── sensor/sensor.h
│   │   ├── src/
│   │   │   ├── display/display.c
│   │   │   └── sensor/sensor.c
│   │   └── CMakeLists.txt
│   │
│   ├── services/                   # L5 系统服务（WiFi / 存储 / OTA）
│   │   ├── include/services/
│   │   │   ├── wifi_mgr/wifi_mgr.h
│   │   │   ├── storage/storage.h
│   │   │   └── ota/ota.h
│   │   ├── src/
│   │   │   ├── wifi_mgr/wifi_mgr.c
│   │   │   ├── storage/storage.c
│   │   │   └── ota/ota.c
│   │   └── CMakeLists.txt
│   │
│   └── app/                        # L6 业务应用层
│       ├── include/app/
│       │   ├── app_logic/app_logic.h
│       │   └── state_machine/state_machine.h
│       ├── src/
│       │   ├── app_logic/app_logic.c
│       │   └── state_machine/state_machine.c
│       └── CMakeLists.txt
│
└── main/
    ├── CMakeLists.txt
    ├── idf_component.yml
    └── main.c                      # 仅启动编排，无业务细节
```

## 组件规范

1. 所有组件（main 除外）统一按功能模块分目录：公共头放
   `components/<name>/include/<name>/<模块>/<模块>.h`，源码放
   `components/<name>/src/<模块>/<模块>.c`，目录名与文件名（不含扩展名）保持一致。
   引用时必须带命名空间前缀：`#include "bsp/key/key.h"`。
   例外：`bsp/bsp.h`（伞形入口）与 `bsp/bsp_pins.h`（板级配置唯一真源）保持在
   `include/bsp/` 顶层，上层仍用 `#include "bsp/bsp.h"`。
2. `CMakeLists.txt` 必须使用 `idf_component_register()`，`SRCS` 显式列出每个 `.c` 的完整模块路径，
   禁止 `SRC_DIRS` 自动扫描；`INCLUDE_DIRS` 只暴露 `"include"`。
3. 依赖严格区分：头文件中用到的放 `REQUIRES`，仅 `.c` 中用到的放 `PRIV_REQUIRES`。
4. 应用层严禁出现裸 GPIO 编号，统一使用 `bsp_pins.h` 中的语义化宏（如 `BSP_I2C_SDA`）。

## 构建

```bash
idf.py set-target esp32s3
idf.py build
idf.py -p <PORT> flash monitor
```

默认配置：ESP32-S3、240MHz、16MB Flash、8MB Octal PSRAM、自定义分区表。
