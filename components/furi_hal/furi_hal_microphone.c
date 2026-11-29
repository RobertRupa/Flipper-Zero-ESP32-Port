#include "furi_hal_microphone.h"
#include "boards/board.h"
#include "furi_hal_i2c.h"

#include <driver/i2s_std.h>
#include <esp_err.h>
#include <furi.h>
#include <furi_hal_power.h>
#include <freertos/FreeRTOS.h>

#define TAG "FuriHalMic"

/* ES7210 register setup follows Espressif's MIT-licensed driver used by LilyGO. */
#if defined(BOARD_HAS_MIC) && BOARD_HAS_MIC && defined(BOARD_PIN_MIC_I2S_BCLK) && \
    defined(BOARD_PIN_MIC_I2S_WCLK) && defined(BOARD_PIN_MIC_I2S_DIN) && \
    defined(BOARD_PIN_MIC_I2S_MCLK)

#define MICROPHONE_I2S_PORT I2S_NUM_1
#define MICROPHONE_SAMPLE_RATE 16000
#define MICROPHONE_ES7210_ADDR 0x40
#define MICROPHONE_I2C_TIMEOUT_MS 100

static FuriMutex* microphone_mutex;
static bool microphone_ready;
static bool microphone_running;
static bool microphone_i2s_installed;
static i2s_chan_handle_t microphone_i2s_handle;

static bool microphone_write_register(uint8_t reg, uint8_t value) {
    return furi_hal_i2c_write_reg_8(
        &furi_hal_i2c_handle_external,
        MICROPHONE_ES7210_ADDR << 1,
        reg,
        value,
        MICROPHONE_I2C_TIMEOUT_MS);
}

static bool microphone_read_register(uint8_t reg, uint8_t* value) {
    return furi_hal_i2c_read_reg_8(
        &furi_hal_i2c_handle_external,
        MICROPHONE_ES7210_ADDR << 1,
        reg,
        value,
        MICROPHONE_I2C_TIMEOUT_MS);
}

static bool microphone_update_register(uint8_t reg, uint8_t mask, uint8_t value) {
    uint8_t current;
    if(!microphone_read_register(reg, &current)) return false;
    current = (current & (uint8_t)~mask) | (value & mask);
    return microphone_write_register(reg, current);
}

static bool microphone_select_inputs(void) {
    for(uint8_t reg = 0x43; reg <= 0x46; ++reg) {
        if(!microphone_update_register(reg, 0x10, 0x00)) return false;
    }

    if(!microphone_write_register(0x4b, 0xff) || !microphone_write_register(0x4c, 0xff)) {
        return false;
    }

    if(!microphone_update_register(0x01, 0x0b, 0x00) ||
       !microphone_write_register(0x4b, 0x00) ||
       !microphone_update_register(0x43, 0x10, 0x10) ||
       !microphone_update_register(0x44, 0x10, 0x10) ||
       !microphone_update_register(0x01, 0x15, 0x00) ||
       !microphone_write_register(0x4c, 0x00) ||
       !microphone_update_register(0x45, 0x10, 0x10) ||
       !microphone_update_register(0x46, 0x10, 0x10)) {
        return false;
    }

    return microphone_update_register(0x43, 0x0f, 0x00) &&
           microphone_update_register(0x44, 0x0f, 0x00) &&
           microphone_update_register(0x45, 0x0f, 0x0e) &&
           microphone_update_register(0x46, 0x0f, 0x0e);
}

static bool microphone_configure_codec(void) {
    static const uint8_t init_registers[][2] = {
        {0x00, 0xff}, /* Reset */
        {0x00, 0x41},
        {0x01, 0x1f}, /* Disable clocks during setup */
        {0x09, 0x30},
        {0x0a, 0x30},
        {0x40, 0xc3}, /* Analog power and 3.3 V operation */
        {0x41, 0x70}, /* MIC1/2 bias */
        {0x42, 0x70}, /* MIC3/4 bias */
        {0x07, 0x20}, /* 16 kHz oversampling */
        {0x02, 0xc1}, /* 4.096 MHz MCLK / 16 kHz LRCK */
    };

    for(size_t i = 0; i < sizeof(init_registers) / sizeof(init_registers[0]); ++i) {
        if(!microphone_write_register(init_registers[i][0], init_registers[i][1])) return false;
    }

    uint8_t interface;
    if(!microphone_read_register(0x11, &interface)) return false;
    interface = (interface & 0x1f) | 0x60; /* Philips I2S, 16-bit samples */
    interface &= 0xfc;
    if(!microphone_write_register(0x11, interface) ||
       !microphone_write_register(0x12, 0x00) ||
       !microphone_write_register(0x04, 0x01) ||
       !microphone_write_register(0x05, 0x00) ||
       !microphone_select_inputs()) {
        return false;
    }

    return true;
}

static bool microphone_start_codec(void) {
    uint8_t clock_off;
    if(!microphone_read_register(0x01, &clock_off) ||
       !microphone_write_register(0x01, clock_off) ||
       !microphone_write_register(0x06, 0x00) ||
       !microphone_write_register(0x47, 0x00) ||
       !microphone_write_register(0x48, 0x00) ||
       !microphone_write_register(0x49, 0x00) ||
       !microphone_write_register(0x4a, 0x00)) {
        return false;
    }
    return microphone_select_inputs();
}

static bool microphone_stop_codec(void) {
    return microphone_write_register(0x47, 0xff) &&
           microphone_write_register(0x48, 0xff) &&
           microphone_write_register(0x49, 0xff) &&
           microphone_write_register(0x4a, 0xff) &&
           microphone_write_register(0x4b, 0xff) &&
           microphone_write_register(0x4c, 0xff) &&
           microphone_write_register(0x01, 0x7f) &&
           microphone_write_register(0x06, 0x07);
}

static bool microphone_start_i2s(void) {
    i2s_chan_config_t channel_config =
        I2S_CHANNEL_DEFAULT_CONFIG(MICROPHONE_I2S_PORT, I2S_ROLE_MASTER);
    channel_config.dma_desc_num = 8;
    channel_config.dma_frame_num = 64;

    esp_err_t err = i2s_new_channel(&channel_config, NULL, &microphone_i2s_handle);
    if(err != ESP_OK) {
        FURI_LOG_E(TAG, "I2S RX channel allocation failed: %s", esp_err_to_name(err));
        return false;
    }
    microphone_i2s_installed = true;

    i2s_std_slot_config_t slot_config = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(
        I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO);
    slot_config.slot_mask = I2S_STD_SLOT_LEFT;
    const i2s_std_config_t standard_config = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(MICROPHONE_SAMPLE_RATE),
        .slot_cfg = slot_config,
        .gpio_cfg = {
            .mclk = (gpio_num_t)BOARD_PIN_MIC_I2S_MCLK,
            .bclk = (gpio_num_t)BOARD_PIN_MIC_I2S_BCLK,
            .ws = (gpio_num_t)BOARD_PIN_MIC_I2S_WCLK,
            .dout = I2S_GPIO_UNUSED,
            .din = (gpio_num_t)BOARD_PIN_MIC_I2S_DIN,
            .invert_flags = {0},
        },
    };
    err = i2s_channel_init_std_mode(microphone_i2s_handle, &standard_config);
    if(err == ESP_OK) err = i2s_channel_enable(microphone_i2s_handle);
    if(err != ESP_OK) {
        FURI_LOG_E(TAG, "I2S RX start failed: %s", esp_err_to_name(err));
        i2s_del_channel(microphone_i2s_handle);
        microphone_i2s_handle = NULL;
        microphone_i2s_installed = false;
        return false;
    }

    return true;
}

static void microphone_stop_locked(void) {
    if(microphone_running) {
        furi_hal_i2c_acquire(&furi_hal_i2c_handle_external);
        const bool codec_stopped = microphone_stop_codec();
        furi_hal_i2c_release(&furi_hal_i2c_handle_external);
        if(!codec_stopped) FURI_LOG_W(TAG, "ES7210 shutdown failed");
        furi_hal_power_light_sleep_inhibit_exit();
    }

    if(microphone_i2s_installed) {
        i2s_channel_disable(microphone_i2s_handle);
        i2s_del_channel(microphone_i2s_handle);
        microphone_i2s_handle = NULL;
        microphone_i2s_installed = false;
    }
    microphone_running = false;
}

void furi_hal_microphone_init(void) {
    if(!microphone_mutex) microphone_mutex = furi_mutex_alloc(FuriMutexTypeNormal);
    if(!microphone_mutex) {
        FURI_LOG_E(TAG, "Could not allocate microphone mutex");
        return;
    }

    furi_check(furi_mutex_acquire(microphone_mutex, FuriWaitForever) == FuriStatusOk);
    if(!microphone_ready) {
        furi_hal_i2c_acquire(&furi_hal_i2c_handle_external);
        const bool detected = furi_hal_i2c_is_device_ready(
            &furi_hal_i2c_handle_external,
            MICROPHONE_ES7210_ADDR << 1,
            MICROPHONE_I2C_TIMEOUT_MS);
        microphone_ready = detected && microphone_configure_codec();
        if(detected && !microphone_stop_codec()) microphone_ready = false;
        furi_hal_i2c_release(&furi_hal_i2c_handle_external);
    }
    furi_check(furi_mutex_release(microphone_mutex) == FuriStatusOk);

    if(microphone_ready) {
        FURI_LOG_I(TAG, "ES7210 ready (I2S1, 16 kHz, BCLK=%d WS=%d DIN=%d MCLK=%d)",
                   BOARD_PIN_MIC_I2S_BCLK,
                   BOARD_PIN_MIC_I2S_WCLK,
                   BOARD_PIN_MIC_I2S_DIN,
                   BOARD_PIN_MIC_I2S_MCLK);
    } else {
        FURI_LOG_W(TAG, "ES7210 not detected or configuration failed");
    }
}

void furi_hal_microphone_deinit(void) {
    if(!microphone_mutex) return;
    furi_check(furi_mutex_acquire(microphone_mutex, FuriWaitForever) == FuriStatusOk);
    microphone_stop_locked();
    microphone_ready = false;
    furi_check(furi_mutex_release(microphone_mutex) == FuriStatusOk);
}

bool furi_hal_microphone_is_ready(void) {
    if(!microphone_mutex) return false;
    furi_check(furi_mutex_acquire(microphone_mutex, FuriWaitForever) == FuriStatusOk);
    const bool ready = microphone_ready;
    furi_check(furi_mutex_release(microphone_mutex) == FuriStatusOk);
    return ready;
}

bool furi_hal_microphone_start(void) {
    if(!microphone_mutex) return false;
    furi_check(furi_mutex_acquire(microphone_mutex, FuriWaitForever) == FuriStatusOk);

    bool started = microphone_running;
    if(microphone_ready && !microphone_running) {
        started = microphone_start_i2s();
        if(started) {
            furi_hal_i2c_acquire(&furi_hal_i2c_handle_external);
            started = microphone_start_codec();
            if(!started) microphone_stop_codec();
            furi_hal_i2c_release(&furi_hal_i2c_handle_external);
        }
        if(started) {
            microphone_running = true;
            furi_hal_power_light_sleep_inhibit_enter();
        } else {
            microphone_stop_locked();
        }
    }

    furi_check(furi_mutex_release(microphone_mutex) == FuriStatusOk);
    return started;
}

void furi_hal_microphone_stop(void) {
    if(!microphone_mutex) return;
    furi_check(furi_mutex_acquire(microphone_mutex, FuriWaitForever) == FuriStatusOk);
    microphone_stop_locked();
    furi_check(furi_mutex_release(microphone_mutex) == FuriStatusOk);
}

bool furi_hal_microphone_read(int16_t* samples, size_t sample_count, uint32_t timeout_ms) {
    if((!samples && sample_count) || sample_count > SIZE_MAX / sizeof(*samples)) return false;
    if(sample_count == 0) return true;
    if(!microphone_mutex) return false;

    const bool infinite_timeout = timeout_ms == UINT32_MAX;
    const TickType_t started_at = xTaskGetTickCount();
    const TickType_t total_timeout = infinite_timeout ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);
    const size_t bytes_to_read = sample_count * sizeof(*samples);
    size_t bytes_read_total = 0;

    while(bytes_read_total < bytes_to_read) {
        furi_check(furi_mutex_acquire(microphone_mutex, FuriWaitForever) == FuriStatusOk);
        if(!microphone_running) {
            furi_check(furi_mutex_release(microphone_mutex) == FuriStatusOk);
            return false;
        }

        uint32_t wait_ms = 100;
        if(!infinite_timeout) {
            const TickType_t elapsed = xTaskGetTickCount() - started_at;
            if(elapsed >= total_timeout) {
                furi_check(furi_mutex_release(microphone_mutex) == FuriStatusOk);
                return false;
            }
            const TickType_t remaining = total_timeout - elapsed;
            TickType_t wait_ticks = pdMS_TO_TICKS(wait_ms);
            if(wait_ticks == 0) wait_ticks = 1;
            if(wait_ticks > remaining) wait_ticks = remaining;
            wait_ms = (uint32_t)(((uint64_t)wait_ticks * 1000U + configTICK_RATE_HZ - 1U) /
                                 configTICK_RATE_HZ);
            if(wait_ms == 0) wait_ms = 1;
        }

        size_t bytes_read = 0;
        const esp_err_t err = i2s_channel_read(
            microphone_i2s_handle,
            (uint8_t*)samples + bytes_read_total,
            bytes_to_read - bytes_read_total,
            &bytes_read,
            wait_ms);
        furi_check(furi_mutex_release(microphone_mutex) == FuriStatusOk);
        if(err != ESP_OK) return false;
        bytes_read_total += bytes_read;

        if(bytes_read == 0) {
            if(!infinite_timeout && xTaskGetTickCount() - started_at >= total_timeout) {
                return false;
            }
            furi_delay_ms(1);
        }
    }
    return true;
}

#else

void furi_hal_microphone_init(void) {
}

void furi_hal_microphone_deinit(void) {
}

bool furi_hal_microphone_is_ready(void) {
    return false;
}

bool furi_hal_microphone_start(void) {
    return false;
}

void furi_hal_microphone_stop(void) {
}

bool furi_hal_microphone_read(int16_t* samples, size_t sample_count, uint32_t timeout_ms) {
    UNUSED(samples);
    UNUSED(sample_count);
    UNUSED(timeout_ms);
    return false;
}

#endif