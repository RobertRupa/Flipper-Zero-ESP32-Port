#include "target_input.h"

#include <boards/board.h>
#include <driver/gpio.h>
#include <esp_err.h>

#define TAG "InputEncoderSI4732"
#define INPUT_DEBOUNCE_POLLS 2U
#define INPUT_LONG_PRESS_MS 500U
#define ENCODER_STEPS_PER_DETENT 2

typedef struct {
    uint8_t ab_state;
    int8_t accum;
} EncoderState;

typedef struct {
    bool raw_pressed;
    bool debounced_pressed;
    uint8_t debounce_polls;
    uint32_t press_started_at;
    bool long_press_sent;
} ButtonState;

static EncoderState encoder;
static ButtonState encoder_button;

static const int8_t encoder_transitions[16] = {
    0, -1, +1, 0,
    +1, 0, 0, -1,
    -1, 0, 0, +1,
    0, +1, -1, 0,
};

static void input_publish(
    FuriPubSub* pubsub,
    InputKey key,
    InputType type,
    uint32_t sequence) {
    const InputEvent event = {
        .sequence_source = INPUT_SEQUENCE_SOURCE_HARDWARE,
        .sequence_counter = sequence,
        .key = key,
        .type = type,
    };
    furi_pubsub_publish(pubsub, &event);
}

static void input_emit_short(FuriPubSub* pubsub, InputKey key, uint32_t sequence) {
    input_publish(pubsub, key, InputTypePress, sequence);
    input_publish(pubsub, key, InputTypeShort, sequence);
    input_publish(pubsub, key, InputTypeRelease, sequence);
}

static bool input_configure_gpio(gpio_num_t pin) {
    const gpio_config_t config = {
        .pin_bit_mask = 1ULL << pin,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    const esp_err_t error = gpio_config(&config);
    if(error != ESP_OK) {
        FURI_LOG_E(TAG, "GPIO %d config failed: %s", pin, esp_err_to_name(error));
        return false;
    }
    return true;
}

void target_input_init(void) {
    furi_check(input_configure_gpio((gpio_num_t)BOARD_PIN_ENCODER_A));
    furi_check(input_configure_gpio((gpio_num_t)BOARD_PIN_ENCODER_B));
    furi_check(input_configure_gpio((gpio_num_t)BOARD_PIN_ENCODER_BTN));

    const bool a = gpio_get_level((gpio_num_t)BOARD_PIN_ENCODER_A);
    const bool b = gpio_get_level((gpio_num_t)BOARD_PIN_ENCODER_B);
    encoder.ab_state = (a << 1) | b;
    encoder.accum = 0;
    encoder_button.raw_pressed = false;
    encoder_button.debounced_pressed = false;
    encoder_button.debounce_polls = INPUT_DEBOUNCE_POLLS;
    encoder_button.press_started_at = 0;
    encoder_button.long_press_sent = false;
}

static void encoder_poll(
    FuriPubSub* pubsub,
    uint32_t* sequence_counter) {
    const bool a = gpio_get_level((gpio_num_t)BOARD_PIN_ENCODER_A);
    const bool b = gpio_get_level((gpio_num_t)BOARD_PIN_ENCODER_B);
    const uint8_t new_state = (a << 1) | b;
    if(new_state == encoder.ab_state) return;

    const int8_t delta = encoder_transitions[(encoder.ab_state << 2) | new_state];
    encoder.ab_state = new_state;
    if(delta == 0) return;

    encoder.accum += delta;
    if(encoder.accum >= ENCODER_STEPS_PER_DETENT) {
        encoder.accum = 0;
        input_emit_short(pubsub, InputKeyDown, ++(*sequence_counter));
    } else if(encoder.accum <= -ENCODER_STEPS_PER_DETENT) {
        encoder.accum = 0;
        input_emit_short(pubsub, InputKeyUp, ++(*sequence_counter));
    }
}

static void encoder_button_poll(
    FuriPubSub* pubsub,
    uint32_t now,
    uint32_t* sequence_counter) {
    const bool raw_pressed = gpio_get_level((gpio_num_t)BOARD_PIN_ENCODER_BTN) == 0;
    if(raw_pressed == encoder_button.raw_pressed) {
        if(encoder_button.debounce_polls < INPUT_DEBOUNCE_POLLS) {
            encoder_button.debounce_polls++;
        }
    } else {
        encoder_button.raw_pressed = raw_pressed;
        encoder_button.debounce_polls = 1;
    }
    if(encoder_button.debounce_polls < INPUT_DEBOUNCE_POLLS) return;

    if(encoder_button.debounced_pressed == encoder_button.raw_pressed) {
        if(encoder_button.debounced_pressed && !encoder_button.long_press_sent &&
           now - encoder_button.press_started_at >= furi_ms_to_ticks(INPUT_LONG_PRESS_MS)) {
            encoder_button.long_press_sent = true;
            input_publish(pubsub, InputKeyBack, InputTypePress, ++(*sequence_counter));
            input_publish(pubsub, InputKeyBack, InputTypeShort, *sequence_counter);
        }
        return;
    }

    encoder_button.debounced_pressed = encoder_button.raw_pressed;
    if(encoder_button.debounced_pressed) {
        encoder_button.press_started_at = now;
        encoder_button.long_press_sent = false;
    } else if(encoder_button.long_press_sent) {
        input_publish(pubsub, InputKeyBack, InputTypeRelease, ++(*sequence_counter));
    } else {
        input_emit_short(pubsub, InputKeyOk, ++(*sequence_counter));
    }
}

void target_input_poll(FuriPubSub* pubsub, uint32_t* sequence_counter) {
    encoder_poll(pubsub, sequence_counter);
    encoder_button_poll(pubsub, furi_get_tick(), sequence_counter);
}
