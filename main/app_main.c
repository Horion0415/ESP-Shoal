// SPDX-License-Identifier: Apache-2.0
#include "shoal.h"
#include "shoal_display.h"
#define GSP_BUNDLE_ENABLE_RAW_IDS
#include "bundle_gsp.h"
#include "esp_gsp_esp_lcd.h"
#include "esp_gsp_debug.h"

#include <ctype.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
#include "driver/usb_serial_jtag.h"
#else
#include "driver/uart.h"
#endif

static const char *TAG = "shoal";
extern const uint16_t _binary_shoal_habitat_start[];
extern const uint16_t _binary_shoal_riverbank_start[], _binary_shoal_blackwater_start[];
extern const uint8_t _binary_shoal_mask_start[], _binary_shoal_riverbank_mask_start[], _binary_shoal_blackwater_mask_start[];
extern const uint8_t _binary_shoal_fish_start[], _binary_shoal_fish_end[];

static Shoal world;
static ShoalAssets assets;
static bool console;
static portMUX_TYPE stats_lock = portMUX_INITIALIZER_UNLOCKED;
typedef struct {
    unsigned meals;
    int scene, stock, mode;
} SceneStats;
static SceneStats published;

static esp_err_t init_console_input(void)
{
#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
    usb_serial_jtag_driver_config_t config = {.rx_buffer_size = 512, .tx_buffer_size = 512};
    return usb_serial_jtag_driver_install(&config);
#else
    return uart_driver_install(CONFIG_ESP_CONSOLE_UART_NUM, 512, 0, 0, NULL, 0);
#endif
}

static bool coordinate(const char **text, int limit, int *out)
{
    while (isspace((unsigned char)**text)) {
        (*text)++;
    }
    if (!isdigit((unsigned char)**text)) {
        return false;
    }
    char *end = NULL;
    long value = strtol(*text, &end, 10);
    if (value >= limit) {
        return false;
    }
    *out = (int)value;
    *text = end;
    return true;
}

static void process_line(const char *line)
{
    if (!strcmp(line, "scene") || !strcmp(line, "stock") || !strcmp(line, "mode")) {
        if (!strcmp(line, "scene")) {
            shoal_cycle_scene(&world);
        } else if (!strcmp(line, "stock")) {
            shoal_cycle_stock(&world);
        } else {
            shoal_cycle_mode(&world);
        }
        ESP_LOGI(TAG, "change command=%s scene=%d stock=%d mode=%d", line,
                 (int)world.scene, (int)world.stock, (int)world.mode);
        return;
    }
    bool startle = !strncmp(line, "startle", 7);
    const char *command = startle ? "startle" : "feed";
    size_t length = strlen(command);
    if (!strncmp(line, command, length) && isspace((unsigned char)line[length])) {
        const char *args = line + length;
        int x, y;
        if (coordinate(&args, SHOAL_WIDTH, &x) && isspace((unsigned char)*args) &&
            coordinate(&args, SHOAL_HEIGHT, &y)) {
            while (isspace((unsigned char)*args)) {
                args++;
            }
            if (*args == '\0') {
                if (startle) {
                    shoal_startle(&world, x, y);
                } else {
                    shoal_feed(&world, x, y);
                }
                ESP_LOGI(TAG, "%s source=serial x=%d y=%d", command, x, y);
                return;
            }
        }
    }
    ESP_LOGW(TAG, "commands: scene | stock | mode | feed x y | startle x y");
}

static void poll_console(void)
{
    static char line[48];
    static size_t used;
    static bool overflow;
    char bytes[64];
#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
    int n = usb_serial_jtag_read_bytes(bytes, sizeof(bytes), 0);
#else
    int n = uart_read_bytes(CONFIG_ESP_CONSOLE_UART_NUM, bytes, sizeof(bytes), 0);
#endif
    for (int i = 0; i < n; i++) {
        if (bytes[i] == '\n' || bytes[i] == '\r') {
            if (used && !overflow) {
                line[used] = '\0';
                process_line(line);
            }
            used = 0;
            overflow = false;
        } else if (used + 1 < sizeof(line)) {
            line[used++] = bytes[i];
        } else {
            overflow = true;
        }
    }
}

enum { REPORT_US = 10000000, MAX_INTERVALS = 320 };
static uint32_t intervals[MAX_INTERVALS];

static int compare_u32(const void *left, const void *right)
{
    uint32_t a = *(const uint32_t *)left, b = *(const uint32_t *)right;
    return (a > b) - (a < b);
}

static void measure_present(int64_t now, unsigned advanced, SceneStats state)
{
    static int64_t start, last;
    static unsigned count, frames;
    if (!last) {
        start = last = now;
        return;
    }
    if (advanced == 1) {
        intervals[count++] = (uint32_t)(now - last);
    }
    frames += advanced;
    last = now;
    int64_t elapsed = now - start;
    if (elapsed < REPORT_US && count < MAX_INTERVALS) {
        return;
    }
    qsort(intervals, count, sizeof(*intervals), compare_u32);
    unsigned rank95 = (count * 95 + 99) / 100;
    double p95 = count ? intervals[rank95 - 1] / 1000.0 : 0;
    ESP_LOGI(TAG, "stats frames=%u fps=%.2f p95_ms=%.2f meals=%u heap=%u psram=%u scene=%d stock=%d mode=%d p95_samples=%u",
             frames, frames * 1000000.0 / elapsed, p95,
             state.meals, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             state.scene, state.stock, state.mode, count);
    frames = 0;
    start = now;
    count = 0;
}

static void draw(const esp_gsp_canvas_surface_t *surface, void *ctx)
{
    if (surface->pixel_format == ESP_GSP_CANVAS_PIXEL_RGB565) {
        shoal_render(&world, &assets, surface->pixels, (int)(surface->stride_bytes / 2),
                     surface->x, surface->y, surface->width, surface->height);
    }
}

static int64_t last_step;
static void tick(esp_gsp_handle_t ui, void *ctx)
{
    static int64_t fraction;
    static bool pressed;
    int x, y;
    bool touching = shoal_display_touch(&x, &y);
    if (touching && !pressed) {
        shoal_tap(&world, x, y);
        ESP_LOGI(TAG, "tap source=touch x=%d y=%d scene=%d stock=%d mode=%d",
                 x, y, world.scene, world.stock, world.mode);
    }
    pressed = touching;
    if (console) {
        poll_console();
    }
    int64_t now = esp_timer_get_time();
    int64_t elapsed = now - last_step;
    last_step = now;
    fraction += (elapsed > 250000 ? 250000 : elapsed) * 60;
    while (fraction >= 1000000) {
        shoal_step(&world, 1.0f / 60.0f);
        fraction -= 1000000;
    }
    portENTER_CRITICAL(&stats_lock);
    published = (SceneStats){world.meals, world.scene, world.stock, world.mode};
    portEXIT_CRITICAL(&stats_lock);
    ESP_ERROR_CHECK(esp_gsp_canvas_invalidate(ui, GSP_AQUARIUM_BIND_HABITAT));
}

static void prepare(esp_gsp_handle_t ui, void *ctx)
{
    ESP_ERROR_CHECK(esp_gsp_canvas_set_draw_cb(ui, GSP_AQUARIUM_BIND_HABITAT, draw, NULL));
    last_step = esp_timer_get_time();
    ESP_ERROR_CHECK(esp_gsp_timer_create(ui, 33, tick, NULL) ? ESP_OK : ESP_ERR_NO_MEM);
}

void app_main(void)
{
    char elf[65];
    esp_app_get_elf_sha256(elf, sizeof(elf));
    ESP_LOGI(TAG, "SHOAL_BOOT target=%s ELF=%s", CONFIG_IDF_TARGET, elf);
    esp_gsp_esp_lcd_config_t lcd = ESP_GSP_ESP_LCD_CONFIG_INIT();
    ESP_ERROR_CHECK(shoal_display_init(&lcd.display));
    console = init_console_input() == ESP_OK;
    if (!console) {
        ESP_LOGW(TAG, "serial input unavailable");
    }

    const size_t bytes = SHOAL_WIDTH * SHOAL_HEIGHT * sizeof(uint16_t);
    const uint16_t *backgrounds[] = {_binary_shoal_habitat_start, _binary_shoal_riverbank_start,
                                     _binary_shoal_blackwater_start};
    uint16_t *cache = heap_caps_malloc(3 * bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    ESP_ERROR_CHECK(cache ? ESP_OK : ESP_ERR_NO_MEM);
    for (int i = 0; i < 3; i++) {
        memcpy(cache + (size_t)i * SHOAL_WIDTH * SHOAL_HEIGHT, backgrounds[i], bytes);
    }
    ESP_ERROR_CHECK(shoal_atlas_valid(_binary_shoal_fish_start,
                        (size_t)((uintptr_t)_binary_shoal_fish_end - (uintptr_t)_binary_shoal_fish_start))
                        ? ESP_OK : ESP_ERR_INVALID_SIZE);
    assets = (ShoalAssets){
        .background = cache, .mask = _binary_shoal_mask_start, .atlas = _binary_shoal_fish_start,
        .other_background = {cache + SHOAL_WIDTH * SHOAL_HEIGHT, cache + 2 * SHOAL_WIDTH * SHOAL_HEIGHT},
        .other_mask = {_binary_shoal_riverbank_mask_start, _binary_shoal_blackwater_mask_start},
    };
    const uint32_t seed = 0x53484f41;
    shoal_init(&world, seed, &shoal_default_config);
    esp_gsp_handle_t ui;
    esp_gsp_config_t app = gsp_bundle_config();
    ESP_ERROR_CHECK(esp_gsp_esp_lcd_start_prepared(&app, &lcd, prepare, NULL, &ui));
    ESP_LOGI(TAG, "SHOAL_READY target=%s fish=%u seed=%08" PRIx32 " serial=%d renderer=GSP-Canvas/ESP-LCD",
             CONFIG_IDF_TARGET, (unsigned)(shoal_default_config.school_size + 1), seed, console);
    // Observe completed GSP render/submit attempts, independently of the animation timer.
    uint32_t previous = esp_gsp_frame_count(ui);
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(2));
        uint32_t current = esp_gsp_frame_count(ui);
        if (current != previous) {
            int64_t now = esp_timer_get_time();
            portENTER_CRITICAL(&stats_lock);
            SceneStats state = published;
            portEXIT_CRITICAL(&stats_lock);
            measure_present(now, current - previous, state);
            previous = current;
        }
    }
}
