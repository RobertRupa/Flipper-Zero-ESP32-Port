#include "diagnostic_input.h"

#include "board_lilygo_t_embed_si4732.h"
#include "driver/gpio.h"

esp_err_t diagnostic_input_init(void) {
    const gpio_config_t encoder = {
        .pin_bit_mask = (1ULL << ENCODER_A) | (1ULL << ENCODER_B) | (1ULL << ENCODER_BUTTON),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    return gpio_config(&encoder);
}

int diagnostic_input_read(void) {
    return (gpio_get_level(ENCODER_A) << 2) |
           (gpio_get_level(ENCODER_B) << 1) |
           gpio_get_level(ENCODER_BUTTON);
}
