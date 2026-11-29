#include <stdio.h>

#include "driver/gpio.h"
#include "driver/i2c.h"
#include "driver/spi_master.h"
#include "driver/sdspi_host.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdmmc_cmd.h"

enum {
    LCD_CS = 10, LCD_DC = 13, LCD_RESET = 9, LCD_BL = 15,
    SD_CS = 39, RADIO_CS = 44, RADIO_GDO0 = 43,
    TUNER_RESET = 16, ENCODER_A = 1, ENCODER_B = 2, ENCODER_BUTTON = 0,
};

static const char *TAG = "t_embed_si4732";
static uint16_t color_lines[3][170];

static void output(gpio_num_t pin, int level) {
    gpio_set_level(pin, level);
    gpio_set_direction(pin, GPIO_MODE_OUTPUT);
}

static void delay_ms(unsigned ms) {
    vTaskDelay(pdMS_TO_TICKS(ms) + 1);
}

static void check_display(void) {
    const spi_bus_config_t bus = {
        .sclk_io_num = 12, .mosi_io_num = 11, .miso_io_num = -1,
        .quadwp_io_num = -1, .quadhd_io_num = -1,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_DISABLED));
    const esp_lcd_panel_io_spi_config_t io_config = {
        .cs_gpio_num = LCD_CS, .dc_gpio_num = LCD_DC, .spi_mode = 0,
        .pclk_hz = 20 * 1000 * 1000, .trans_queue_depth = 1,
        .lcd_cmd_bits = 8, .lcd_param_bits = 8,
    };
    esp_lcd_panel_io_handle_t io;
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(SPI2_HOST, &io_config, &io));
    const esp_lcd_panel_dev_config_t panel_config = {
        .reset_gpio_num = LCD_RESET, .bits_per_pixel = 16,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_BGR,
    };
    esp_lcd_panel_handle_t panel;
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io, &panel_config, &panel));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(panel, true));
    ESP_ERROR_CHECK(esp_lcd_panel_set_gap(panel, 35, 0));
    const uint16_t colors[] = {0x00f8, 0xe007, 0x1f00};
    for (int color = 0; color < 3; ++color) {
        for (int x = 0; x < 170; ++x) color_lines[color][x] = colors[color];
    }
    for (int y = 0; y < 320; ++y) {
        ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(panel, 0, y, 170, y + 1, color_lines[y / 107]));
    }
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel, true));
    output(LCD_BL, 1);
}

static esp_err_t probe_tuner(uint8_t address) {
    i2c_cmd_handle_t cmd = i2c_cmd_link_create();
    if (cmd == NULL) return ESP_ERR_NO_MEM;
    i2c_master_start(cmd);
    i2c_master_write_byte(cmd, address << 1, true);
    i2c_master_stop(cmd);
    const esp_err_t result = i2c_master_cmd_begin(I2C_NUM_0, cmd, pdMS_TO_TICKS(25) + 1);
    i2c_cmd_link_delete(cmd);
    return result;
}

static void check_tuner(void) {
    output(TUNER_RESET, 0);
    const i2c_config_t config = {
        .mode = I2C_MODE_MASTER, .sda_io_num = 18, .scl_io_num = 8,
        .sda_pullup_en = true, .scl_pullup_en = true, .master.clk_speed = 100000,
    };
    ESP_ERROR_CHECK(i2c_param_config(I2C_NUM_0, &config));
    ESP_ERROR_CHECK(i2c_driver_install(I2C_NUM_0, config.mode, 0, 0, 0));
    delay_ms(10);
    gpio_set_level(TUNER_RESET, 1);
    delay_ms(20);
    ESP_LOGI(TAG, "SI4732 I2C: %s",
             probe_tuner(0x11) == ESP_OK || probe_tuner(0x63) == ESP_OK ? "ACK" : "no ACK");
}

static void check_radio_and_sd(void) {
    const spi_bus_config_t bus = {
        .sclk_io_num = 40, .mosi_io_num = 41, .miso_io_num = 38,
        .quadwp_io_num = -1, .quadhd_io_num = -1,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI3_HOST, &bus, SPI_DMA_CH_AUTO));
    const spi_device_interface_config_t config = {
        .clock_speed_hz = 1000000, .spics_io_num = -1, .queue_size = 1,
    };
    spi_device_handle_t radio;
    ESP_ERROR_CHECK(spi_bus_add_device(SPI3_HOST, &config, &radio));
    spi_transaction_t transaction = {
        .length = 16, .flags = SPI_TRANS_USE_TXDATA | SPI_TRANS_USE_RXDATA,
        .tx_data = {0xf1, 0},
    };
    gpio_set_level(RADIO_CS, 0);
    for (unsigned tries = 0; tries < 10 && gpio_get_level(38); ++tries) delay_ms(1);
    const esp_err_t result = gpio_get_level(38) ? ESP_ERR_TIMEOUT :
        spi_device_polling_transmit(radio, &transaction);
    gpio_set_level(RADIO_CS, 1);
    spi_bus_remove_device(radio);
    const unsigned version = transaction.rx_data[1];
    if (result == ESP_OK && version != 0 && version != 255) {
        ESP_LOGI(TAG, "CC1101 VERSION: 0x%02x", version);
    } else {
        ESP_LOGW(TAG, "CC1101: no valid VERSION response");
    }
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = SPI3_HOST;
    sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot.host_id = SPI3_HOST;
    slot.gpio_cs = SD_CS;
    const esp_vfs_fat_sdmmc_mount_config_t mount = {.max_files = 2};
    sdmmc_card_t *card;
    const esp_err_t sd = esp_vfs_fat_sdspi_mount("/sdcard", &host, &slot, &mount, &card);
    ESP_LOGI(TAG, "microSD: %s", esp_err_to_name(sd));
}

void app_main(void) {
    output(46, 1);
    gpio_set_direction(RADIO_GDO0, GPIO_MODE_INPUT);
    output(RADIO_CS, 1);
    output(SD_CS, 1);
    output(LCD_BL, 0);
    check_display();
    check_tuner();
    check_radio_and_sd();
    const gpio_config_t encoder = {
        .pin_bit_mask = (1ULL << ENCODER_A) | (1ULL << ENCODER_B) | (1ULL << ENCODER_BUTTON),
        .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&encoder));
    int last = -1;
    while (true) {
        const int state = (gpio_get_level(ENCODER_A) << 2) |
                          (gpio_get_level(ENCODER_B) << 1) | gpio_get_level(ENCODER_BUTTON);
        if (state != last) {
            ESP_LOGI(TAG, "Encoder A:%d B:%d SW:%d", state >> 2, (state >> 1) & 1, state & 1);
            last = state;
        }
        delay_ms(5);
    }
}
