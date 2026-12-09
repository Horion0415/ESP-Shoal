// SPDX-License-Identifier: Apache-2.0
#include "shoal_touch.h"

#include "driver/i2c_master.h"
#include "esp_lcd_io_i2c.h"
#include "esp_lcd_touch_gt911.h"
#include "esp_log.h"
#include "sdkconfig.h"

esp_err_t shoal_touch_init(esp_lcd_touch_handle_t *out)
{
#if CONFIG_SHOAL_P4_KDP
    const int sda = 18, scl = 19;
#elif CONFIG_IDF_TARGET_ESP32P4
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
#if !CONFIG_SHOAL_P4_KDP
    if (i2c_master_probe(bus, io_config.dev_addr, 20) != ESP_OK) {
        io_config.dev_addr = ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS_BACKUP;
        err = i2c_master_probe(bus, io_config.dev_addr, 20);
    }
#endif

    esp_lcd_panel_io_handle_t io = NULL;
    if (err == ESP_OK) {
        err = esp_lcd_new_panel_io_i2c(bus, &io_config, &io);
    }
    if (err == ESP_OK) {
#if CONFIG_SHOAL_P4_KDP
        static esp_lcd_touch_io_gt911_config_t gt911 = {.dev_addr = ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS};
#endif
        const esp_lcd_touch_config_t controller = {
#if CONFIG_SHOAL_P4_KDP
            // The aquarium maps native panel coordinates into its landscape world.
            .x_max = 799, .y_max = 1279,
            .rst_gpio_num = 20, .int_gpio_num = 21, .levels.reset = 1,
            .driver_data = &gt911,
#else
            .x_max = 1023, .y_max = 599,
            // The S31 reset also drives the LCD; it has already been pulsed.
            .rst_gpio_num = GPIO_NUM_NC, .int_gpio_num = GPIO_NUM_NC,
            // Keep GT911 in physical panel coordinates; esp_gsp_esp_lcd maps touch via display.hw.rotation!
#if CONFIG_IDF_TARGET_ESP32P4
            .flags = {.mirror_x = true, .mirror_y = true},
#endif
#endif
        };
        err = esp_lcd_touch_new_i2c_gt911(io, &controller, out);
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
