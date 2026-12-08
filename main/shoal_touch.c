// SPDX-License-Identifier: Apache-2.0
#include "shoal_display.h"
#include "shoal_touch.h"

#include "driver/i2c_master.h"
#include "esp_lcd_io_i2c.h"
#include "esp_lcd_touch_gt911.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "sdkconfig.h"

static esp_lcd_touch_handle_t touch;
static int64_t retry_after_us;

esp_err_t shoal_touch_init(void)
{
#if CONFIG_IDF_TARGET_ESP32P4
    const int sda = 7, scl = 8;
#else
    const int sda = 52, scl = 53;
#endif
    i2c_master_bus_handle_t bus;
    const i2c_master_bus_config_t config = {
        .i2c_port = I2C_NUM_0, .sda_io_num = sda, .scl_io_num = scl,
        .clk_source = I2C_CLK_SRC_DEFAULT, .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    esp_err_t err = i2c_new_master_bus(&config, &bus);
    if (err != ESP_OK) {
        return err;
    }

    esp_lcd_panel_io_i2c_config_t io_config = ESP_LCD_TOUCH_IO_I2C_GT911_CONFIG();
    io_config.scl_speed_hz = 400000;
    io_config.transaction_timeout_ms = 10;
    if (i2c_master_probe(bus, io_config.dev_addr, 20) != ESP_OK) {
        io_config.dev_addr = ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS_BACKUP;
        err = i2c_master_probe(bus, io_config.dev_addr, 20);
    }

    esp_lcd_panel_io_handle_t io = NULL;
    if (err == ESP_OK) {
        err = esp_lcd_new_panel_io_i2c(bus, &io_config, &io);
    }
    if (err == ESP_OK) {
        const esp_lcd_touch_config_t controller = {
            .x_max = 1023, .y_max = 599,
            // The S31 reset also drives the LCD; it has already been pulsed.
            .rst_gpio_num = GPIO_NUM_NC, .int_gpio_num = GPIO_NUM_NC,
#if CONFIG_IDF_TARGET_ESP32P4
            .flags = {.mirror_x = true, .mirror_y = true},
#endif
        };
        err = esp_lcd_touch_new_i2c_gt911(io, &controller, &touch);
    }
    if (err != ESP_OK) {
        if (io) {
            esp_lcd_panel_io_del(io);
        }
        i2c_del_master_bus(bus);
        return err;
    }

    ESP_LOGI("shoal_touch", "GT911 ready at 0x%02x (SDA=%d SCL=%d)", (int)io_config.dev_addr, sda, scl);
    return ESP_OK;
}

bool shoal_display_touch(int *x, int *y)
{
    if (!touch || !x || !y || esp_timer_get_time() < retry_after_us) {
        return false;
    }
    if (esp_lcd_touch_read_data(touch) != ESP_OK) {
        retry_after_us = esp_timer_get_time() + 1000000;
        return false;
    }
    esp_lcd_touch_point_data_t point;
    uint8_t count = 0;
    if (esp_lcd_touch_get_data(touch, &point, &count, 1) != ESP_OK || !count ||
        point.x >= 1024 || point.y >= 600) {
        return false;
    }
    *x = point.x;
    *y = point.y;
    return true;
}
