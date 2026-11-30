
#pragma once

/**
 * @brief 板级硬件参数唯一真源（Board Support Package Pin Map）
 *
 * 规则：
 *   1. 本文件是引脚编号、电平极性、总线参数的唯一来源。
 *   2. 应用层 / 服务层严禁出现裸 GPIO 编号。
 *   3. 本文件不包含 driver/gpio.h，只使用纯整数常量。
 *   4. 未直连物理 GPIO 的控制信号统一使用 BSP_PIN_NC，
 *      或使用 IO 扩展芯片对应的语义化定义。
 *
 * 目标硬件：ESP32-S3-WROOM-1
 */

/* ==================== 通用定义 ==================== */

#define BSP_PIN_NC                  (-1)

/* ==================== 系统控制 ==================== */

#define BSP_SYS_RESET               BSP_PIN_NC
#define BSP_KEY_BOOT                0
#define BSP_KEY_USER                BSP_KEY_NC
#define BSP_KEY_ACTIVE_LEVEL        0
#define BSP_KEY_NC                  BSP_PIN_NC  /* 按键未接入的占位值 */

/* ==================== I2C 总线 ==================== */

#define BSP_I2C_PORT                0
#define BSP_I2C_SDA                 1
#define BSP_I2C_SCL                 2
#define BSP_I2C_FREQ_HZ             100000

/* I2C 外设地址 */
#define BSP_IOEXP_I2C_ADDR          0x19

/* ==================== IO 扩展芯片 ==================== */

/* PCA9557 输出通道 */
#define BSP_IOEXP_BIT_LCD_CS        0
#define BSP_IOEXP_BIT_PA_EN         1
#define BSP_IOEXP_BIT_DVP_PWDN      2

/* 扩展 IO 控制信号 */
#define BSP_LCD_CS                  BSP_PIN_NC
#define BSP_LCD_CS_EXPANDER_BIT     BSP_IOEXP_BIT_LCD_CS

#define BSP_AUDIO_PA_EN             BSP_PIN_NC
#define BSP_AUDIO_PA_EN_EXPANDER_BIT BSP_IOEXP_BIT_PA_EN

#define BSP_CAM_PWDN                BSP_PIN_NC
#define BSP_CAM_PWDN_EXPANDER_BIT   BSP_IOEXP_BIT_DVP_PWDN

/* ==================== LCD 显示屏 SPI ==================== */

#define BSP_LCD_SPI_MOSI            40
#define BSP_LCD_SPI_CLK             41
#define BSP_LCD_SPI_CS              BSP_PIN_NC
#define BSP_LCD_DC                  39
#define BSP_LCD_RST                 BSP_PIN_NC
#define BSP_LCD_BACKLIGHT           42

/* ==================== 摄像头 DVP ==================== */

/* 摄像头时钟 */
#define BSP_CAM_XCLK                5

/* SCCB 与 I2C 共用 */
#define BSP_CAM_SIOD                BSP_I2C_SDA
#define BSP_CAM_SIOC                BSP_I2C_SCL

/* DVP 数据线 */
#define BSP_CAM_D0                  16
#define BSP_CAM_D1                  18
#define BSP_CAM_D2                  8
#define BSP_CAM_D3                  17
#define BSP_CAM_D4                  15
#define BSP_CAM_D5                  6
#define BSP_CAM_D6                  4
#define BSP_CAM_D7                  9

/* DVP 同步信号 */
#define BSP_CAM_VSYNC               3
#define BSP_CAM_HREF                46
#define BSP_CAM_PCLK                7

#define BSP_CAM_RESET               BSP_PIN_NC

/* ==================== SD 卡 SDMMC 1-bit ==================== */

#define BSP_SD_CMD                  48
#define BSP_SD_CLK                  47
#define BSP_SD_DAT0                 21

/* ==================== I2S 音频 ==================== */

#define BSP_I2S_MCK                 38
#define BSP_I2S_BCK                 14
#define BSP_I2S_WS                  13

/* ESP32 -> Codec */
#define BSP_I2S_DOUT                45

/* Codec -> ESP32 */
#define BSP_I2S_DIN                 12

/* ==================== UART0 下载 / 调试接口 ==================== */

#define BSP_UART0_PORT              0
#define BSP_UART0_TX                43
#define BSP_UART0_RX                44
#define BSP_UART0_BAUDRATE          115200

/* USB 转串口自动下载控制 */
#define BSP_UART0_DTR               BSP_PIN_NC
#define BSP_UART0_RTS               BSP_PIN_NC

/* ==================== USB 原生接口 ==================== */

#define BSP_USB_DP                  20
#define BSP_USB_DM                  19

/* ==================== 额外 GPIO ==================== */

/* 这两个 GPIO 已经连接外围器件，不能当作空闲 IO */
#define BSP_GPIO_IO10               10
#define BSP_GPIO_IO11               11

/* ==================== 其他控制 ==================== */

/* LCD 片选、功放使能、摄像头掉电由 IO 扩展芯片控制 */
#define BSP_LCD_CS_IS_EXPANDER      1
#define BSP_AUDIO_PA_EN_IS_EXPANDER 1
#define BSP_CAM_PWDN_IS_EXPANDER    1
