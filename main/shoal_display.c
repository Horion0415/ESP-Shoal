// SPDX-License-Identifier: Apache-2.0
#include "shoal_display.h"
#include "shoal_touch.h"

#include "esp_check.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_io.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#if CONFIG_IDF_TARGET_ESP32P4
#if CONFIG_SHOAL_P4_KDP
#include "driver/gpio.h"
#include "shoal_jd9365_init.h"
#else
#include "esp_lcd_ek79007.h"
#endif
#include "esp_lcd_mipi_dsi.h"
#include "esp_ldo_regulator.h"
#elif CONFIG_IDF_TARGET_ESP32S31
#include "driver/gpio.h"
#include "esp_lcd_panel_rgb.h"
#endif

#if CONFIG_SHOAL_P4_KDP
enum { LCD_POWER = 22, BACKLIGHT = 23 };
#else
enum { WIDTH = 1024, HEIGHT = 600 };
#endif
#if CONFIG_SHOAL_PRESENT_PARTIAL
enum { PANEL_FBS = 3 };
#if CONFIG_SHOAL_P4_KDP
// Leave internal DMA memory for eMMC while rendering the panel strips.
enum { DRAW_LINES = 32 };
#else
enum { DRAW_LINES = 48 };
#endif
#else
enum { PANEL_FBS = 2 };
#endif
static const char *TAG = "shoal_display";
static esp_lcd_panel_handle_t panel;
#if CONFIG_IDF_TARGET_ESP32P4
static esp_ldo_channel_handle_t phy;
static esp_lcd_dsi_bus_handle_t bus;
static esp_lcd_panel_io_handle_t io;

static esp_err_t create_panel(void)
{
    const esp_ldo_channel_config_t ldo = {.chan_id = 3, .voltage_mv = 2500};
    ESP_RETURN_ON_ERROR(esp_ldo_acquire_channel(&ldo, &phy), TAG, "DSI PHY supply");
#if CONFIG_SHOAL_P4_KDP
    const gpio_config_t supply = {.mode = GPIO_MODE_OUTPUT, .pin_bit_mask = (1ULL << LCD_POWER) | (1ULL << BACKLIGHT)};
    ESP_RETURN_ON_ERROR(gpio_config(&supply), TAG, "LCD supply pins");
    ESP_RETURN_ON_ERROR(gpio_set_level(BACKLIGHT, 0), TAG, "backlight off");
    ESP_RETURN_ON_ERROR(gpio_set_level(LCD_POWER, 1), TAG, "LCD power");
    esp_lcd_dsi_bus_config_t dsi = JD9365_PANEL_BUS_DSI_2CH_CONFIG();
    dsi.lane_bit_rate_mbps = 1300;
    const esp_lcd_dbi_io_config_t dbi = JD9365_PANEL_IO_DBI_CONFIG();
#else
    const esp_lcd_dsi_bus_config_t dsi = EK79007_PANEL_BUS_DSI_2CH_CONFIG();
    const esp_lcd_dbi_io_config_t dbi = EK79007_PANEL_IO_DBI_CONFIG();
#endif
    ESP_RETURN_ON_ERROR(esp_lcd_new_dsi_bus(&dsi, &bus), TAG, "DSI bus");
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_dbi(bus, &dbi, &io), TAG, "DBI commands");
#if CONFIG_SHOAL_P4_KDP
    esp_lcd_dpi_panel_config_t dpi = JD9365_800_1280_PANEL_60HZ_DPI_CONFIG_CF(LCD_COLOR_FMT_RGB565);
    dpi.dpi_clock_freq_mhz = 70;
    dpi.num_fbs = PANEL_FBS;
    const jd9365_vendor_config_t vendor = {
        .init_cmds = kdp_panel_init, .init_cmds_size = sizeof(kdp_panel_init) / sizeof(kdp_panel_init[0]),
        .mipi_config = {.dsi_bus = bus, .dpi_config = &dpi, .lane_num = 2},
    };
    const esp_lcd_panel_dev_config_t dev = {
        .reset_gpio_num = 6, .flags.reset_active_high = true, .bits_per_pixel = 16,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB, .vendor_config = (void *)&vendor,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_jd9365(io, &dev, &panel), TAG, "JD9365");
#else
    const esp_lcd_dpi_panel_config_t dpi = {
        .dpi_clk_src = MIPI_DSI_DPI_CLK_SRC_DEFAULT, .dpi_clock_freq_mhz = 52,
        .in_color_format = LCD_COLOR_FMT_RGB565, .num_fbs = PANEL_FBS,
        .video_timing = {
            .h_size = WIDTH, .v_size = HEIGHT,
            .hsync_pulse_width = 10, .hsync_back_porch = 160, .hsync_front_porch = 160,
            .vsync_pulse_width = 1, .vsync_back_porch = 23, .vsync_front_porch = 12,
        },
    };
    const ek79007_vendor_config_t vendor = {.mipi_config = {.dsi_bus = bus, .dpi_config = &dpi}};
    const esp_lcd_panel_dev_config_t dev = {
        .reset_gpio_num = 27, .bits_per_pixel = 16,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB, .vendor_config = (void *)&vendor,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_ek79007(io, &dev, &panel), TAG, "EK79007");
#endif
    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(panel), TAG, "reset panel");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(panel), TAG, "init panel");
#if CONFIG_SHOAL_P4_KDP
    return gpio_set_level(BACKLIGHT, 1);
#else
    return ESP_OK;
#endif
}
#else
static uint32_t vsync_count;
enum { VSYNC_PIN = 18 };

static void vsync_edge(void *ctx)
{
    __atomic_fetch_add(&vsync_count, 1, __ATOMIC_RELAXED);
}

unsigned shoal_display_vsync_count(void)
{
    return __atomic_load_n(&vsync_count, __ATOMIC_RELAXED);
}

esp_err_t shoal_display_set_pclk(unsigned mhz)
{
    if (mhz < 25 || mhz > 51) {
        return ESP_ERR_INVALID_ARG;
    }
    return esp_lcd_rgb_panel_set_pclk(panel, mhz * 1000000);
}

static esp_err_t prepare_rgb_pins(void)
{
    // HX8282 RGB565 uses the high 5/6/5 lines. Ground the eight unused low bits.
    static const int low[] = {40, 13, 39, 45, 9, 5, 50, 6};
    gpio_config_t cfg = {.mode = GPIO_MODE_OUTPUT, .pin_bit_mask = (1ULL << 51) | (1ULL << 19)};
    for (size_t i = 0; i < sizeof(low) / sizeof(low[0]); i++) {
        cfg.pin_bit_mask |= 1ULL << low[i];
    }
    ESP_RETURN_ON_ERROR(gpio_config(&cfg), TAG, "RGB control pins");
    for (size_t i = 0; i < sizeof(low) / sizeof(low[0]); i++) {
        ESP_RETURN_ON_ERROR(gpio_set_level(low[i], 0), TAG, "RGB low bit");
    }
    ESP_RETURN_ON_ERROR(gpio_set_level(19, 0), TAG, "backlight off");
    ESP_RETURN_ON_ERROR(gpio_set_level(51, 0), TAG, "LCD/touch reset");
    vTaskDelay(pdMS_TO_TICKS(20));
    ESP_RETURN_ON_ERROR(gpio_set_level(51, 1), TAG, "release reset");
    vTaskDelay(pdMS_TO_TICKS(120));
    return ESP_OK;
}

static esp_err_t create_panel(void)
{
    ESP_RETURN_ON_ERROR(prepare_rgb_pins(), TAG, "HX8282 pins");
    const esp_lcd_rgb_panel_config_t rgb = {
        .clk_src = LCD_CLK_SRC_DEFAULT,
        .timings = {
            .pclk_hz = CONFIG_SHOAL_RGB_PCLK_MHZ * 1000000, .h_res = WIDTH, .v_res = HEIGHT,
            .hsync_pulse_width = 20, .hsync_back_porch = 140, .hsync_front_porch = 160,
            .vsync_pulse_width = 3, .vsync_back_porch = 20, .vsync_front_porch = 12,
        },
        .data_width = 16, .in_color_format = LCD_COLOR_FMT_RGB565, .out_color_format = LCD_COLOR_FMT_RGB565,
        .num_fbs = PANEL_FBS, .bounce_buffer_size_px = 0, .dma_burst_size = 128, .flags.fb_in_psram = true,
        .hsync_gpio_num = 17, .vsync_gpio_num = VSYNC_PIN, .de_gpio_num = 61, .pclk_gpio_num = 4, .disp_gpio_num = -1,
        .data_gpio_nums = {14, 0, 15, 1, 16, 60, 10, 43, 11, 42, 12, 48, 7, 47, 8, 46},
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_rgb_panel(&rgb, &panel), TAG, "RGB panel");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(panel), TAG, "HX8282");
    // Sample the routed VSYNC pin without replacing the presenter's panel callbacks.
    ESP_RETURN_ON_ERROR(gpio_input_enable(VSYNC_PIN), TAG, "VSYNC sense");
    esp_err_t isr = gpio_install_isr_service(0);
    if (isr != ESP_ERR_INVALID_STATE) {
        ESP_RETURN_ON_ERROR(isr, TAG, "GPIO interrupt service");
    }
    ESP_RETURN_ON_ERROR(gpio_set_intr_type(VSYNC_PIN, GPIO_INTR_POSEDGE), TAG, "VSYNC edge");
    ESP_RETURN_ON_ERROR(gpio_isr_handler_add(VSYNC_PIN, vsync_edge, NULL), TAG, "VSYNC counter");
    return gpio_set_level(19, 1);
}
#endif

esp_err_t shoal_display_init(esp_gsp_esp_lcd_config_t *out)
{
    ESP_RETURN_ON_FALSE(out && !panel, ESP_ERR_INVALID_STATE, TAG, "invalid display initialization");
    esp_err_t err = create_panel();
    if (err != ESP_OK) {
        if (panel) {
            esp_lcd_panel_del(panel);
            panel = NULL;
        }
#if CONFIG_IDF_TARGET_ESP32P4
        if (io) {
            esp_lcd_panel_io_del(io);
            io = NULL;
        }
        if (bus) {
            esp_lcd_del_dsi_bus(bus);
            bus = NULL;
        }
#if CONFIG_SHOAL_P4_KDP
        gpio_set_level(BACKLIGHT, 0);
        gpio_set_level(LCD_POWER, 0);
#endif
        if (phy) {
            esp_ldo_release_channel(phy);
            phy = NULL;
        }
#endif
        return err;
    }
    out->display = (esp_display_present_target_config_t){
        .hw = {
            .panel = panel,
#if CONFIG_IDF_TARGET_ESP32P4
            .panel_type = ESP_DISPLAY_PRESENT_PANEL_MIPI_DSI,
#else
            .panel_type = ESP_DISPLAY_PRESENT_PANEL_RGB,
#endif
            .input_pixel_format = ESP_DISPLAY_PRESENT_PIXEL_FORMAT_RGB565,
#if CONFIG_SHOAL_ROTATE_180
            .rotation = ESP_DISPLAY_PRESENT_ROTATE_180,
#else
            .rotation = ESP_DISPLAY_PRESENT_ROTATE_0,
#endif
        },
#if CONFIG_SHOAL_PRESENT_PARTIAL
        .fb.mode = ESP_DISPLAY_PRESENT_MODE_TRIPLE_PARTIAL,
        .drawbuf = {.lines = DRAW_LINES, .buffers = 2},
#elif CONFIG_SHOAL_PRESENT_DIRECT
        .fb.mode = ESP_DISPLAY_PRESENT_MODE_DOUBLE_DIRECT,
#else
        .fb.mode = ESP_DISPLAY_PRESENT_MODE_DOUBLE_FULL,
#endif
    };
    out->touch_input_mode = ESP_GSP_TOUCH_INPUT_POLLING;
    const esp_err_t touch = shoal_touch_init(&out->touch);
    if (touch != ESP_OK) {
        ESP_LOGW(TAG, "GT911 unavailable (%s)", esp_err_to_name(touch));
    }
    return ESP_OK;
}
