// SPDX-License-Identifier: Apache-2.0
#include "shoal.h"
#include "shoal_damage.h"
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
    unsigned meals, fish, sifts;
    int scene, stock, mode;
    ShoalNestStage nest;
} SceneStats;
static SceneStats published;
static uint32_t draw_us, tick_us, draw_calls, drawn_pixels;
static int target_fps = CONFIG_SHOAL_TARGET_FPS;
static void *animation_timer;
#if !CONFIG_SHOAL_PRESENT_FULL
static ShoalDamage damage;
#endif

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
#if CONFIG_IDF_TARGET_ESP32S31
    if (!strncmp(line, "pclk ", 5)) {
        const char *value = line + 5;
        int mhz;
        if (coordinate(&value, 52, &mhz) && *value == 0 && shoal_display_set_pclk(mhz) == ESP_OK) {
            ESP_LOGI(TAG, "requested_pclk_mhz=%d", mhz);
        }
        return;
    }
#endif
    if (!strcmp(line, "rate 30") || !strcmp(line, "rate 60")) {
        target_fps = line[5] == '6' ? 60 : 30;
        ESP_LOGI(TAG, "target_fps=%d", target_fps);
        return;
    }
    if (!strcmp(line, "scene") || !strcmp(line, "stock") || !strcmp(line, "mode")) {
        if (!strcmp(line, "scene")) {
            shoal_cycle_scene(&world);
        } else if (!strcmp(line, "stock")) {
            shoal_cycle_stock(&world);
        } else {
            shoal_cycle_mode(&world);
        }
        ESP_LOGI(TAG, "change command=%s scene=%d stock=%d mode=%d albino=%d", line,
                 world.scene, world.stock, world.mode, world.fish[world.config.school_size].albino);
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
    ESP_LOGW(TAG, "commands: scene | stock | mode | feed x y | startle x y | rate 30/60");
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

enum { REPORT_US = 10000000, MAX_INTERVALS = 650 };
static uint32_t intervals[MAX_INTERVALS];

static int compare_u32(const void *left, const void *right)
{
    uint32_t a = *(const uint32_t *)left, b = *(const uint32_t *)right;
    return (a > b) - (a < b);
}

static void measure_present(esp_gsp_handle_t ui, int64_t now, unsigned advanced, SceneStats state)
{
    static int64_t start, last;
    static unsigned count, frames;
#if CONFIG_IDF_TARGET_ESP32S31
    static unsigned previous_vsyncs;
#endif
    if (!last) {
#if CONFIG_IDF_TARGET_ESP32S31
        previous_vsyncs = shoal_display_vsync_count();
#endif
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
#if CONFIG_IDF_TARGET_ESP32S31
    unsigned vsyncs = shoal_display_vsync_count();
    double scan_hz = (vsyncs - previous_vsyncs) * 1000000.0 / elapsed;
    ESP_LOGI(TAG, "scan_vsync_hz=%.2f inferred_pclk_mhz=%.2f", scan_hz, scan_hz * 1344 * 635 / 1000000.0);
    previous_vsyncs = vsyncs;
#endif
    qsort(intervals, count, sizeof(*intervals), compare_u32);
    unsigned rank95 = (count * 95 + 99) / 100;
    double p95 = count ? intervals[rank95 - 1] / 1000.0 : 0;
    ESP_LOGI(TAG, "stats frames=%u fps=%.2f p95_ms=%.2f meals=%u heap=%u psram=%u scene=%d stock=%d mode=%d p95_samples=%u fish=%u nest=%d sifts=%u",
             frames, frames * 1000000.0 / elapsed, p95,
             state.meals, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             state.scene, state.stock, state.mode, count, state.fish, (int)state.nest, state.sifts);
    static uint64_t previous_busy, previous_raster, previous_submit;
    static uint32_t previous_draw, previous_tick, previous_calls, previous_pixels;
    uint64_t busy, raster, submit;
    uint32_t current;
    esp_gsp_render_stats(ui, &current, &busy);
    esp_gsp_render_phases(ui, &raster, &submit);
    portENTER_CRITICAL(&stats_lock);
    uint32_t draws = draw_us, ticks = tick_us, calls = draw_calls, pixels = drawn_pixels;
    portEXIT_CRITICAL(&stats_lock);
    ESP_LOGI(TAG, "profile draw_ms=%.2f tick_ms=%.2f gsp_busy_ms=%.2f raster_ms=%.2f submit_ms=%.2f canvas_calls=%.1f canvas_pct=%.1f",
             (draws - previous_draw) / (1000.0 * frames), (ticks - previous_tick) / (1000.0 * frames),
             (busy - previous_busy) / (1000.0 * frames), (raster - previous_raster) / (1000.0 * frames),
             (submit - previous_submit) / (1000.0 * frames), (calls - previous_calls) / (double)frames,
             (pixels - previous_pixels) * 100.0 / (frames * (double)SHOAL_WIDTH * SHOAL_HEIGHT));
    previous_busy = busy;
    previous_raster = raster;
    previous_submit = submit;
    previous_draw = draws;
    previous_tick = ticks;
    previous_calls = calls;
    previous_pixels = pixels;
    frames = 0;
    start = now;
    count = 0;
}

static void draw(const esp_gsp_canvas_surface_t *surface, void *ctx)
{
    if (surface->pixel_format == ESP_GSP_CANVAS_PIXEL_RGB565) {
        int64_t start = esp_timer_get_time();
        shoal_render(&world, &assets, surface->pixels, (int)(surface->stride_bytes / 2),
                     surface->x, surface->y, surface->width, surface->height);
        uint32_t elapsed = (uint32_t)(esp_timer_get_time() - start);
        portENTER_CRITICAL(&stats_lock);
        draw_us += elapsed;
        draw_calls++;
        drawn_pixels += (uint32_t)surface->width * surface->height;
        portEXIT_CRITICAL(&stats_lock);
    }
}

static int64_t last_step;
static void tick(esp_gsp_handle_t ui, void *ctx)
{
    static int64_t fraction;
    static ShoalNestStage previous_nest[SHOAL_SCENES];
    static bool shark_visible;
    int old_rate = target_fps;
    int64_t start = esp_timer_get_time();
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
    if (old_rate != target_fps) {
        ESP_ERROR_CHECK(esp_gsp_timer_delete(ui, animation_timer));
        animation_timer = esp_gsp_timer_create(ui, 1000 / target_fps, tick, NULL);
        ESP_ERROR_CHECK(animation_timer ? ESP_OK : ESP_ERR_NO_MEM);
    }
    ShoalNestStage nest = world.ecology.nurseries[world.scene].stage;
    if (previous_nest[world.scene] != nest) {
        ESP_LOGI(TAG, "nursery scene=%d stage=%d fish=%u meals=%u", world.scene, (int)nest, world.count, world.meals);
        previous_nest[world.scene] = nest;
    }
    bool shark = world.fauna.shark_age >= 0;
    if (shark != shark_visible) {
        ESP_LOGI(TAG, "shark scene=%d active=%d", world.scene, shark);
        shark_visible = shark;
    }
    uint32_t duration = (uint32_t)(esp_timer_get_time() - start);
    portENTER_CRITICAL(&stats_lock);
    tick_us += duration;
    published = (SceneStats){
        .meals = world.meals, .fish = world.count, .sifts = world.ecology.sifts,
        .scene = world.scene, .stock = world.stock, .mode = world.mode, .nest = nest
    };
    portEXIT_CRITICAL(&stats_lock);
#if CONFIG_SHOAL_PRESENT_FULL
    ESP_ERROR_CHECK(esp_gsp_canvas_invalidate(ui, GSP_AQUARIUM_BIND_HABITAT));
#else
    ShoalRect changed[SHOAL_DAMAGE_MAX];
    unsigned count = shoal_damage_update(&damage, &world, &assets, changed);
    for (unsigned i = 0; i < count; i++) {
        const ShoalRect *r = &changed[i];
        gsp_rect_t dirty = {.x1 = r->x, .y1 = r->y, .x2 = r->x + r->w, .y2 = r->y + r->h};
        ESP_ERROR_CHECK(esp_gsp_canvas_invalidate_dirty(ui, GSP_AQUARIUM_BIND_HABITAT, dirty));
    }
#endif
}

static void on_pointer(esp_gsp_handle_t ui, int32_t x, int32_t y, bool pressed, void *ctx)
{
    static bool was_pressed;
    if (pressed && !was_pressed && x >= 0 && x < SHOAL_WIDTH && y >= 0 && y < SHOAL_HEIGHT) {
        shoal_tap(&world, x, y);
        ESP_LOGI(TAG, "tap source=touch x=%d y=%d scene=%d stock=%d mode=%d",
                 (int)x, (int)y, world.scene, world.stock, world.mode);
    }
    was_pressed = pressed;
}

static void prepare(esp_gsp_handle_t ui, void *ctx)
{
    ESP_ERROR_CHECK(esp_gsp_set_pointer_observer(ui, on_pointer, NULL));
    ESP_ERROR_CHECK(esp_gsp_canvas_set_draw_cb(ui, GSP_AQUARIUM_BIND_HABITAT, draw, NULL));
    last_step = esp_timer_get_time();
    animation_timer = esp_gsp_timer_create(ui, 1000 / target_fps, tick, NULL);
    ESP_ERROR_CHECK(animation_timer ? ESP_OK : ESP_ERR_NO_MEM);
}

void app_main(void)
{
    char elf[65];
    esp_app_get_elf_sha256(elf, sizeof(elf));
    ESP_LOGI(TAG, "SHOAL_BOOT target=%s ELF=%s", CONFIG_IDF_TARGET, elf);
    esp_gsp_esp_lcd_config_t lcd = ESP_GSP_ESP_LCD_CONFIG_INIT();
    ESP_ERROR_CHECK(shoal_display_init(&lcd));
    console = init_console_input() == ESP_OK;
    if (!console) {
        ESP_LOGW(TAG, "serial input unavailable");
    }

    const size_t atlas_bytes = (uintptr_t)_binary_shoal_fish_end - (uintptr_t)_binary_shoal_fish_start;
    ESP_ERROR_CHECK(shoal_atlas_valid(_binary_shoal_fish_start, atlas_bytes) ? ESP_OK : ESP_ERR_INVALID_SIZE);
#if CONFIG_SPIRAM_RODATA
    // XIP has already loaded these read-only sections into PSRAM.
    assets = (ShoalAssets){
        .scenes = {{_binary_shoal_habitat_start, _binary_shoal_mask_start},
                   {_binary_shoal_riverbank_start, _binary_shoal_riverbank_mask_start},
                   {_binary_shoal_blackwater_start, _binary_shoal_blackwater_mask_start}},
        .atlas = _binary_shoal_fish_start,
    };
    ESP_LOGI(TAG, "assets=PSRAM XIP background=%p atlas=%p", assets.scenes[0].pixels, assets.atlas);
#else
    const size_t pixels = SHOAL_WIDTH * SHOAL_HEIGHT;
    const size_t bytes = pixels * sizeof(uint16_t);
    const uint16_t *backgrounds[] = {_binary_shoal_habitat_start, _binary_shoal_riverbank_start,
                                     _binary_shoal_blackwater_start};
    uint16_t *cache = heap_caps_malloc(3 * bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    ESP_ERROR_CHECK(cache ? ESP_OK : ESP_ERR_NO_MEM);
    for (int i = 0; i < 3; i++) {
        memcpy(cache + (size_t)i * pixels, backgrounds[i], bytes);
    }
    const size_t mask_bytes = pixels / 8;
    uint8_t *hot = heap_caps_malloc(atlas_bytes + 3 * mask_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    ESP_ERROR_CHECK(hot ? ESP_OK : ESP_ERR_NO_MEM);
    uint8_t *masks = hot + atlas_bytes;
    memcpy(hot, _binary_shoal_fish_start, atlas_bytes);
    memcpy(masks, _binary_shoal_mask_start, mask_bytes);
    memcpy(masks + mask_bytes, _binary_shoal_riverbank_mask_start, mask_bytes);
    memcpy(masks + 2 * mask_bytes, _binary_shoal_blackwater_mask_start, mask_bytes);
    assets = (ShoalAssets){
        .scenes = {{cache, masks},
                   {cache + pixels, masks + mask_bytes},
                   {cache + 2 * pixels, masks + 2 * mask_bytes}},
        .atlas = hot,
    };
#endif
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
            measure_present(ui, now, current - previous, state);
            previous = current;
        }
    }
}
