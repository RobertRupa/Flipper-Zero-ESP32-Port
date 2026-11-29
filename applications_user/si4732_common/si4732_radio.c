#include "si4732_radio.h"

#include <furi.h>
#include <furi_hal_gpio.h>
#include <furi_hal_i2c.h>
#include <boards/board.h>

#include <string.h>

#define SI4732_I2C_ADDRESS_PRIMARY 0x22
#define SI4732_I2C_ADDRESS_ALT 0xC6
#define SI4732_I2C_TIMEOUT_MS 100
#define SI4732_CTS_TIMEOUT_MS 200
#define SI4732_FM_MIN 8750
#define SI4732_FM_MAX 10800
#define SI4732_AM_MIN 150
#define SI4732_AM_MAX 30000

static const char si4732_reset_owner[] = "SI4732 Radio";
#if defined(BOARD_PIN_SI4732_RESET)
static const GpioPin si4732_reset_pin = {.port = NULL, .pin = BOARD_PIN_SI4732_RESET};
#else
static const GpioPin si4732_reset_pin = {.port = NULL, .pin = UINT16_MAX};
#endif
#if defined(BOARD_PIN_SI4732_MUTE)
static const GpioPin si4732_mute_pin = {.port = NULL, .pin = BOARD_PIN_SI4732_MUTE};
#else
static const GpioPin si4732_mute_pin = {.port = NULL, .pin = UINT16_MAX};
#endif

extern const uint8_t* si4732_ssb_patch_data(void);
extern uint16_t si4732_ssb_patch_size(void);

static bool si4732_is_fm(Si4732Mode mode) {
    return mode == Si4732ModeFm;
}

static bool si4732_is_ssb(Si4732Mode mode) {
    return mode == Si4732ModeLsb || mode == Si4732ModeUsb;
}

static bool si4732_wait_cts(const Si4732Radio* radio, uint32_t timeout_ms) {
    const uint32_t started = furi_get_tick();
    uint8_t status = 0;

    do {
        if(furi_hal_i2c_rx(
               &furi_hal_i2c_handle_external,
               radio->address,
               &status,
               sizeof(status),
               SI4732_I2C_TIMEOUT_MS) &&
           (status & 0x80U)) {
            return (status & 0x40U) == 0;
        }
        furi_delay_ms(1);
    } while((uint32_t)(furi_get_tick() - started) < timeout_ms);

    return false;
}

static bool si4732_send_locked(
    const Si4732Radio* radio,
    const uint8_t* command,
    size_t command_size) {
    if(!si4732_wait_cts(radio, SI4732_CTS_TIMEOUT_MS)) return false;
    if(!furi_hal_i2c_tx(
           &furi_hal_i2c_handle_external,
           radio->address,
           command,
           command_size,
           SI4732_I2C_TIMEOUT_MS)) {
        return false;
    }
    return si4732_wait_cts(radio, SI4732_CTS_TIMEOUT_MS);
}

static bool si4732_send(
    const Si4732Radio* radio,
    const uint8_t* command,
    size_t command_size) {
    furi_hal_i2c_acquire(&furi_hal_i2c_handle_external);
    const bool success = si4732_send_locked(radio, command, command_size);
    furi_hal_i2c_release(&furi_hal_i2c_handle_external);
    return success;
}

static bool si4732_power_down(const Si4732Radio* radio) {
    const uint8_t command[] = {0x11};
    furi_hal_i2c_acquire(&furi_hal_i2c_handle_external);
    const bool ready = si4732_wait_cts(radio, SI4732_CTS_TIMEOUT_MS);
    const bool sent = ready && furi_hal_i2c_tx(
                                   &furi_hal_i2c_handle_external,
                                   radio->address,
                                   command,
                                   sizeof(command),
                                   SI4732_I2C_TIMEOUT_MS);
    furi_hal_i2c_release(&furi_hal_i2c_handle_external);
    return sent;
}

static bool si4732_power_up(Si4732Radio* radio, bool fm, bool patch) {
    const uint8_t command[] = {0x01, (uint8_t)(0x10U | (fm ? 0x00U : 0x01U) | (patch ? 0x20U : 0x00U)), 0x05};
    furi_hal_i2c_acquire(&furi_hal_i2c_handle_external);
    const bool success = si4732_send_locked(radio, command, sizeof(command));
    furi_hal_i2c_release(&furi_hal_i2c_handle_external);
    if(success) furi_delay_ms(5);
    return success;
}

static bool si4732_set_property(Si4732Radio* radio, uint16_t property, uint16_t value) {
    const uint8_t command[] = {
        0x12,
        0x00,
        (uint8_t)(property >> 8),
        (uint8_t)property,
        (uint8_t)(value >> 8),
        (uint8_t)value,
    };
    return si4732_send(radio, command, sizeof(command));
}

static bool si4732_set_volume(Si4732Radio* radio) {
    return si4732_set_property(radio, 0x4000, 40);
}

static bool si4732_configure_ssb(Si4732Radio* radio) {
    /* SSB_MODE: 1.2 kHz filter, AVC enabled, AFC disabled for SSB. */
    return si4732_set_property(radio, 0x0101, 0x9000);
}

static bool si4732_download_patch(Si4732Radio* radio) {
    const uint8_t* patch = si4732_ssb_patch_data();
    const uint16_t patch_size = si4732_ssb_patch_size();
    if(!patch || patch_size == 0 || patch_size % 8 != 0) return false;

    furi_hal_i2c_acquire(&furi_hal_i2c_handle_external);
    bool success = true;
    for(uint16_t offset = 0; offset < patch_size; offset += 8) {
        if(!si4732_wait_cts(radio, SI4732_CTS_TIMEOUT_MS) ||
           !furi_hal_i2c_tx(
               &furi_hal_i2c_handle_external,
               radio->address,
               patch + offset,
               8,
               SI4732_I2C_TIMEOUT_MS) ||
           !si4732_wait_cts(radio, SI4732_CTS_TIMEOUT_MS)) {
            success = false;
            break;
        }
    }
    furi_hal_i2c_release(&furi_hal_i2c_handle_external);
    return success;
}

static bool si4732_tune(Si4732Radio* radio, uint16_t frequency) {
    uint8_t command[6] = {0x40, 0x00, (uint8_t)(frequency >> 8), (uint8_t)frequency, 0x00, 0x00};
    size_t command_size = sizeof(command);

    if(si4732_is_fm(radio->mode)) {
        command[0] = 0x20;
        command_size = 5;
    } else if(radio->mode == Si4732ModeLsb) {
        command[1] = 0x41;
    } else if(radio->mode == Si4732ModeUsb) {
        command[1] = 0x81;
    }

    if(!si4732_send(radio, command, command_size)) return false;
    radio->frequency = frequency;
    return true;
}

static void si4732_release_pins(Si4732Radio* radio) {
    if(radio->mute_reserved) {
        furi_hal_gpio_write(&si4732_mute_pin, true);
        furi_hal_gpio_unreserve(&si4732_mute_pin, si4732_reset_owner);
        radio->mute_reserved = false;
    }
    if(radio->reset_reserved) {
        furi_hal_gpio_write(&si4732_reset_pin, true);
        furi_hal_gpio_unreserve(&si4732_reset_pin, si4732_reset_owner);
        radio->reset_reserved = false;
    }
}

bool si4732_radio_start(Si4732Radio* radio, Si4732Mode initial_mode) {
    furi_check(radio);
    memset(radio, 0, sizeof(*radio));
    radio->mode = initial_mode;
    radio->frequency = si4732_is_fm(initial_mode) ? 10250 : 7100;

#if !defined(BOARD_PIN_SI4732_RESET) || !defined(BOARD_PIN_SI4732_MUTE)
    return false;
#else
    if(!furi_hal_i2c_external_available()) return false;
    if(!furi_hal_gpio_reserve(&si4732_reset_pin, si4732_reset_owner)) return false;
    radio->reset_reserved = true;
    furi_hal_gpio_init_owned(
        &si4732_reset_pin,
        GpioModeOutputPushPull,
        GpioPullNo,
        GpioSpeedLow,
        si4732_reset_owner);
    if(!furi_hal_gpio_reserve(&si4732_mute_pin, si4732_reset_owner)) {
        si4732_release_pins(radio);
        return false;
    }
    radio->mute_reserved = true;
    furi_hal_gpio_init_owned(
        &si4732_mute_pin,
        GpioModeOutputPushPull,
        GpioPullNo,
        GpioSpeedLow,
        si4732_reset_owner);
    furi_hal_gpio_write(&si4732_mute_pin, true);
    furi_hal_gpio_write(&si4732_reset_pin, false);
    furi_delay_ms(10);
    furi_hal_gpio_write(&si4732_reset_pin, true);
    furi_delay_ms(20);

    furi_hal_i2c_acquire(&furi_hal_i2c_handle_external);
    const bool primary_ready = furi_hal_i2c_is_device_ready(
        &furi_hal_i2c_handle_external,
        SI4732_I2C_ADDRESS_PRIMARY,
        SI4732_I2C_TIMEOUT_MS);
    const bool alternate_ready =
        !primary_ready && furi_hal_i2c_is_device_ready(
                              &furi_hal_i2c_handle_external,
                              SI4732_I2C_ADDRESS_ALT,
                              SI4732_I2C_TIMEOUT_MS);
    furi_hal_i2c_release(&furi_hal_i2c_handle_external);

    if(primary_ready) {
        radio->address = SI4732_I2C_ADDRESS_PRIMARY;
    } else if(alternate_ready) {
        radio->address = SI4732_I2C_ADDRESS_ALT;
    } else {
        si4732_release_pins(radio);
        return false;
    }

    if(!si4732_power_up(radio, si4732_is_fm(initial_mode), false)) {
        si4732_release_pins(radio);
        return false;
    }
    radio->active = true;
    if(!si4732_set_volume(radio) || !si4732_tune(radio, radio->frequency)) {
        si4732_radio_stop(radio);
        return false;
    }
    furi_hal_gpio_write(&si4732_mute_pin, false);
    return true;
#endif
}

bool si4732_radio_set_mode(Si4732Radio* radio, Si4732Mode mode) {
    furi_check(radio);
    if(!radio->active) return false;
    if(mode == radio->mode) return true;

    const bool was_fm = si4732_is_fm(radio->mode);
    const bool will_be_fm = si4732_is_fm(mode);
    const bool wants_patch = si4732_is_ssb(mode);
    bool success = true;

    if(was_fm != will_be_fm || radio->patch_loaded != wants_patch) {
        success = si4732_power_down(radio);
        if(success && wants_patch) {
            success = si4732_power_up(radio, false, true) && si4732_download_patch(radio) &&
                      si4732_configure_ssb(radio);
        } else if(success) {
            success = si4732_power_up(radio, will_be_fm, false);
        }
        if(success) {
            radio->patch_loaded = wants_patch;
            success = si4732_set_volume(radio);
        }
    }

    if(!success) return false;
    radio->mode = mode;
    const uint16_t minimum = will_be_fm ? SI4732_FM_MIN : SI4732_AM_MIN;
    const uint16_t maximum = will_be_fm ? SI4732_FM_MAX : SI4732_AM_MAX;
    if(radio->frequency < minimum || radio->frequency > maximum) {
        radio->frequency = will_be_fm ? 10250 : 7100;
    }
    return si4732_tune(radio, radio->frequency);
}

bool si4732_radio_tune_relative(Si4732Radio* radio, int direction) {
    furi_check(radio);
    if(!radio->active || direction == 0) return false;

    const uint16_t minimum = si4732_is_fm(radio->mode) ? SI4732_FM_MIN : SI4732_AM_MIN;
    const uint16_t maximum = si4732_is_fm(radio->mode) ? SI4732_FM_MAX : SI4732_AM_MAX;
    const uint16_t step = si4732_radio_get_step(radio);
    uint32_t frequency = radio->frequency;
    if(direction > 0) {
        frequency = frequency + step > maximum ? minimum : frequency + step;
    } else {
        frequency = frequency < minimum + step ? maximum : frequency - step;
    }
    return si4732_tune(radio, (uint16_t)frequency);
}

uint16_t si4732_radio_get_step(const Si4732Radio* radio) {
    furi_check(radio);
    return si4732_is_fm(radio->mode) ? 10 : 1;
}

bool si4732_radio_toggle_mute(Si4732Radio* radio) {
    furi_check(radio);
    if(!radio->active || !si4732_is_fm(radio->mode)) return false;
    const bool muted = !radio->muted;
    if(!si4732_set_property(radio, 0x4001, muted ? 0x0003 : 0x0000)) return false;
    furi_hal_gpio_write(&si4732_mute_pin, muted);
    radio->muted = muted;
    return true;
}

void si4732_radio_stop(Si4732Radio* radio) {
    furi_check(radio);
    if(radio->active) {
        furi_hal_gpio_write(&si4732_mute_pin, true);
        (void)si4732_power_down(radio);
        radio->active = false;
        radio->patch_loaded = false;
    }
    si4732_release_pins(radio);
}