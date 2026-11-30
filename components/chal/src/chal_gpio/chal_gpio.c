#include "chal/chal_gpio/chal_gpio.h"

#include "driver/gpio.h"

esp_err_t chal_gpio_config(int pin, chal_gpio_mode_t mode, chal_gpio_pull_t pull)
{
    gpio_config_t cfg = {
        .pin_bit_mask = (1ULL << pin),
        .mode = (mode == CHAL_GPIO_MODE_INPUT)        ? GPIO_MODE_INPUT
                : (mode == CHAL_GPIO_MODE_OUTPUT)     ? GPIO_MODE_OUTPUT
                                                      : GPIO_MODE_INPUT_OUTPUT,
        .pull_up_en = (pull == CHAL_GPIO_PULL_UP) ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE,
        .pull_down_en = (pull == CHAL_GPIO_PULL_DOWN) ? GPIO_PULLDOWN_ENABLE : GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };

    return gpio_config(&cfg);
}

int chal_gpio_read(int pin)
{
    return gpio_get_level((gpio_num_t)pin);
}

esp_err_t chal_gpio_write(int pin, bool level)
{
    return gpio_set_level((gpio_num_t)pin, level ? 1 : 0);
}
