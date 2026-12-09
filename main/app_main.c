// SPDX-License-Identifier: Apache-2.0
#include "shoal.h"
#include "shoal_damage.h"
#include "shoal_display.h"
#if CONFIG_SHOAL_P4_KDP
#include "shoal_wide_view.h"
#define CANVAS_PIXELS (SHOAL_WIDE_WIDTH * SHOAL_WIDE_HEIGHT)
#else
#define CANVAS_PIXELS (SHOAL_WIDTH * SHOAL_HEIGHT)
#endif
#include "shoal_pack.h"
#include "shoal_sdcard.h"
#define GSP_BUNDLE_ENABLE_RAW_IDS
#include "bundle_gsp.h"
#include "esp_gsp_esp_lcd.h"
#include "esp_gsp_debug.h"

#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "esp_app_desc.h"
#include "esp_crc.h"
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

#if CONFIG_SHOAL_ASSETS_FLASH
extern const uint16_t _binary_shoal_habitat_start[];
extern const uint16_t _binary_shoal_riverbank_start[], _binary_shoal_blackwater_start[];
extern const uint8_t _binary_shoal_mask_start[], _binary_shoal_riverbank_mask_start[], _binary_shoal_blackwater_mask_start[];
extern const uint8_t _binary_shoal_fish_start[], _binary_shoal_fish_end[];
#endif

static Shoal world;
#if CONFIG_SHOAL_P4_KDP
static uint16_t *landscape;
#endif
static ShoalPack sd_pack;
static bool using_sd_pack;
static ShoalAssets fallback_assets;
static uint16_t *procedural_plate;
static uint8_t *procedural_mask;
static bool console;
static volatile bool assets_suspended;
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
#if !CONFIG_SHOAL_PRESENT_FULL || CONFIG_SHOAL_P4_KDP
static ShoalDamage damage;
#endif

static const ShoalAssets *active_assets(void)
{
    return using_sd_pack ? &sd_pack.assets : &fallback_assets;
}

static void *board_alloc(size_t bytes, bool prefer_psram)
{
    uint32_t caps = prefer_psram ? (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
                                 : (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    void *p = heap_caps_malloc(bytes, caps);
    if (!p && !prefer_psram)
        p = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p;
}

static void board_free(void *ptr)
{
    heap_caps_free(ptr);
}

static esp_err_t init_console_input(void)
{
#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
    usb_serial_jtag_driver_config_t config = {.rx_buffer_size = 8192, .tx_buffer_size = 1024};
    return usb_serial_jtag_driver_install(&config);
#else
    return uart_driver_install(CONFIG_ESP_CONSOLE_UART_NUM, 8192, 0, 0, NULL, 0);
#endif
}

static int console_read(void *buf, size_t len, TickType_t wait_ticks)
{
#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
    return usb_serial_jtag_read_bytes(buf, len, wait_ticks);
#else
    return uart_read_bytes(CONFIG_ESP_CONSOLE_UART_NUM, buf, len, wait_ticks);
#endif
}

static void console_write_str(const char *s)
{
    size_t len = strlen(s);
#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
    usb_serial_jtag_write_bytes(s, len, pdMS_TO_TICKS(200));
#else
    uart_write_bytes(CONFIG_ESP_CONSOLE_UART_NUM, s, len);
#endif
}

static bool console_read_exact(uint8_t *dst, size_t n, int timeout_ms)
{
    size_t got = 0;
    int64_t deadline = esp_timer_get_time() + (int64_t)timeout_ms * 1000;
    while (got < n) {
        int64_t rem = deadline - esp_timer_get_time();
        if (rem <= 0)
            return false;
        TickType_t wait = pdMS_TO_TICKS(rem > 50000 ? 50 : (int)(rem / 1000) + 1);
        int r = console_read(dst + got, n - got, wait);
        if (r > 0)
            got += (size_t)r;
    }
    return true;
}

static void free_procedural_fallback(void)
{
    if (procedural_plate) {
        board_free(procedural_plate);
        procedural_plate = NULL;
    }
    if (procedural_mask) {
        board_free(procedural_mask);
        procedural_mask = NULL;
    }
}

#if !CONFIG_SHOAL_ASSETS_FLASH
static void build_procedural_fallback(void)
{
    if (procedural_plate && procedural_mask)
        return;
    const size_t px_count = (size_t)SHOAL_WIDTH * SHOAL_HEIGHT;
    procedural_plate = board_alloc(px_count * sizeof(uint16_t), true);
    procedural_mask = board_alloc(px_count / 8, true);
    ESP_ERROR_CHECK(procedural_plate && procedural_mask ? ESP_OK : ESP_ERR_NO_MEM);
    memset(procedural_mask, 0, px_count / 8);
    // Serene turquoise-to-emerald underwater gradient fallback when no SD card pack is present.
    for (int y = 0; y < SHOAL_HEIGHT; ++y) {
        float t = (float)y / (float)SHOAL_HEIGHT;
        int r = (int)(18.f + (1.f - t) * 26.f + (t > 0.82f ? (t - 0.82f) * 420.f : 0.f));
        int g = (int)(62.f + (1.f - t) * 84.f + (t > 0.82f ? (t - 0.82f) * 320.f : 0.f));
        int b = (int)(58.f + (1.f - t) * 98.f);
        if (r > 255) r = 255;
        if (g > 255) g = 255;
        if (b > 255) b = 255;
        uint16_t col = (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
        uint16_t *row = procedural_plate + (size_t)y * SHOAL_WIDTH;
        for (int x = 0; x < SHOAL_WIDTH; ++x)
            row[x] = col;
    }
    memset(&fallback_assets, 0, sizeof(fallback_assets));
    for (int i = 0; i < SHOAL_SCENES; ++i) {
        fallback_assets.scenes[i].pixels = procedural_plate;
        fallback_assets.scenes[i].mask = procedural_mask;
    }
    fallback_assets.scene_count = SHOAL_SCENES;
    fallback_assets.species_count = SHOAL_SPECIES;
    fallback_assets.stock_count = SHOAL_STOCKS;
}
#endif

static void use_fallback(void)
{
    if (using_sd_pack) {
        shoal_pack_close(&sd_pack);
        using_sd_pack = false;
    }
#if !CONFIG_SHOAL_ASSETS_FLASH
    build_procedural_fallback();
#endif
    shoal_init(&world, 0x53484f41u, &shoal_default_config);
#if !CONFIG_SHOAL_PRESENT_FULL || CONFIG_SHOAL_P4_KDP
    damage.initialized = false;
#endif
}

static bool select_world_assets(void)
{
    if (!shoal_pack_select_scene(&sd_pack, world.scene))
        return false;
    shoal_bind_assets(&world, &sd_pack.assets);
    if (!shoal_pack_sync_species(&sd_pack, &world))
        return false;
    shoal_pack_update_lighting(&sd_pack, &world, 0);
    return true;
}

static bool try_open_sd_pack(void)
{
    if (!shoal_sdcard_mounted()) {
        use_fallback();
        return false;
    }
#if CONFIG_IDF_TARGET_ESP32P4 && !CONFIG_SHOAL_P4_KDP
    // The 1024 x 600 P4 port can retain multiple habitats and species.
    const bool cache_all = true;
#else
    // Keep the active habitat and stock alongside the panel framebuffers.
    const bool cache_all = false;
#endif
    assets_suspended = true;
    if (using_sd_pack) {
        shoal_pack_close(&sd_pack);
        using_sd_pack = false;
    }
    free_procedural_fallback();
    if (shoal_pack_open(&sd_pack, SHOAL_SD_PACK_DIR, board_alloc, board_free, cache_all)) {
        using_sd_pack = true;
        ShoalConfig cfg = {.school_size = sd_pack.loaded_v2 ? 7 : shoal_default_config.school_size,
                           .cruise_speed = shoal_default_config.cruise_speed};
        shoal_init(&world, 0x53484f41u, &cfg);
        shoal_bind_assets(&world, &sd_pack.assets);
        if (sd_pack.loaded_v2)
            shoal_set_stock(&world, 1); // Start with the freshwater showcase stock.
        shoal_pack_load_state(&sd_pack, &world);
        if (!select_world_assets()) {
            ESP_LOGW(TAG, "Cannot load the saved habitat or stock");
            goto fallback;
        }
#if !CONFIG_SHOAL_PRESENT_FULL || CONFIG_SHOAL_P4_KDP
        damage.initialized = false;
#endif
        ESP_LOGI(TAG, "SD_PACK_READY v2=%d habitats=%d species=%d stocks=%d free_psram=%u",
                 sd_pack.loaded_v2 ? 1 : 0, sd_pack.habitat_count, sd_pack.species_count,
                 sd_pack.stock_count, (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
        assets_suspended = false;
        return true;
    }
fallback:
    use_fallback();
    assets_suspended = false;
    ESP_LOGW(TAG, "No pack found in %s; using fallback visuals", SHOAL_SD_PACK_DIR);
    return false;
}

static void sync_sd_for_world(void)
{
    if (!using_sd_pack)
        return;
    assets_suspended = true;
    if (!select_world_assets()) {
        ESP_LOGW(TAG, "Cannot load habitat %d or stock %d", world.scene, world.stock);
        int previous = sd_pack.active_scene;
        if (previous >= 0 && previous != world.scene) {
            shoal_set_scene(&world, previous);
            if (!select_world_assets())
                use_fallback();
        } else {
            use_fallback();
        }
    }
#if !CONFIG_SHOAL_PRESENT_FULL || CONFIG_SHOAL_P4_KDP
    damage.initialized = false;
#endif
    assets_suspended = false;
}

static void handle_sdstat(const char *rel)
{
    if (!shoal_sdcard_mounted()) {
        console_write_str("SDSTAT NO_SD\n");
        return;
    }
    char path[256];
    if (!shoal_sdcard_pack_path(rel, path, sizeof(path))) {
        console_write_str("SDSTAT ERR\n");
        return;
    }
    FILE *f = fopen(path, "rb");
    if (!f) {
        console_write_str(errno == ENOENT ? "SDSTAT MISSING\n" : "SDSTAT ERR\n");
        return;
    }
    enum { CHUNK = 4096 };
    uint8_t *buf = board_alloc(CHUNK, false);
    if (!buf) {
        fclose(f);
        console_write_str("SDSTAT ERR\n");
        return;
    }
    assets_suspended = true;
    size_t total = 0, r;
    uint32_t crc = 0;
    while ((r = fread(buf, 1, CHUNK, f)) > 0) {
        crc = esp_crc32_le(crc, buf, r);
        total += r;
    }
    bool failed = ferror(f);
    fclose(f);
    assets_suspended = false;
    board_free(buf);
    if (failed) {
        console_write_str("SDSTAT ERR\n");
        return;
    }
    char reply[64];
    snprintf(reply, sizeof(reply), "SDSTAT %u %08" PRIx32 "\n", (unsigned)total, crc);
    console_write_str(reply);
}

static void handle_sdput(const char *args)
{
    char rel[160] = {0};
    unsigned long size = 0;
    unsigned long expected_crc = 0;
    char extra;
    if (sscanf(args, "%159s %lu %lx %c", rel, &size, &expected_crc, &extra) != 3 || !shoal_sdcard_mounted()) {
        console_write_str("SDPUT_ERR ARGS\n");
        return;
    }
    FILE *f = shoal_sdcard_begin_upload(rel);
    if (!f) {
        console_write_str("SDPUT_ERR OPEN\n");
        return;
    }
    enum { CHUNK = 4096 };
    uint8_t *buf = board_alloc(CHUNK + 4, false);
    if (!buf) {
        fclose(f);
        shoal_sdcard_finish_upload(rel, false);
        console_write_str("SDPUT_ERR MEM\n");
        return;
    }

    assets_suspended = true;
    console_write_str("SDPUT_READY\n");

    size_t received = 0;
    uint32_t file_crc = 0;
    bool ok = true;
    while (received < size) {
        size_t want = size - received;
        if (want > CHUNK) want = CHUNK;
        bool block_ok = false;
        for (int tries = 0; tries < 4; ++tries) {
            if (!console_read_exact(buf, want + 4, 8000)) {
                console_write_str("NAK\n");
                continue;
            }
            uint32_t sent_crc = (uint32_t)buf[want] | ((uint32_t)buf[want + 1] << 8) |
                                ((uint32_t)buf[want + 2] << 16) | ((uint32_t)buf[want + 3] << 24);
            uint32_t calc = esp_crc32_le(0, buf, want);
            if (calc != sent_crc) {
                console_write_str("NAK\n");
                continue;
            }
            if (fwrite(buf, 1, want, f) != want) {
                ok = false;
                break;
            }
            file_crc = esp_crc32_le(file_crc, buf, want);
            received += want;
            block_ok = true;
            console_write_str("ACK\n");
            break;
        }
        if (!block_ok || !ok) {
            ok = false;
            break;
        }
    }
    if (fclose(f) != 0)
        ok = false;
    board_free(buf);
    bool verified = ok && file_crc == (uint32_t)expected_crc;
    bool installed = shoal_sdcard_finish_upload(rel, verified);
    console_write_str(installed ? "SDPUT_OK\n" : verified ? "SDPUT_ERR RENAME\n" : "SDPUT_ERR VERIFY\n");
    assets_suspended = false;
}

static bool coordinate(const char **text, int limit, int *out)
{
    while (isspace((unsigned char)**text))
        (*text)++;
    if (!isdigit((unsigned char)**text))
        return false;
    char *end = NULL;
    long value = strtol(*text, &end, 10);
    if (value >= limit)
        return false;
    *out = (int)value;
    *text = end;
    return true;
}

static void process_line(const char *line)
{
    if (!strcmp(line, "sdinfo")) {
        shoal_sdcard_log_info();
        return;
    }
    if (!strncmp(line, "sdls", 4)) {
        const char *arg = line + 4;
        while (isspace((unsigned char)*arg)) arg++;
        shoal_sdcard_list_dir(arg);
        return;
    }
    if (!strncmp(line, "sdstat ", 7)) {
        handle_sdstat(line + 7);
        return;
    }
    if (!strncmp(line, "sdput ", 6)) {
        handle_sdput(line + 6);
        return;
    }
    if (!strcmp(line, "sdreload")) {
        if (!shoal_sdcard_mounted())
            shoal_sdcard_mount();
        console_write_str(try_open_sd_pack() ? "SDRELOAD OK\n" : "SDRELOAD FALLBACK\n");
        return;
    }
#if !CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
    if (!strncmp(line, "baud ", 5)) {
        int rate = atoi(line + 5);
        if (rate >= 115200 && rate <= 2000000) {
            console_write_str("BAUD_OK\n");
            uart_wait_tx_done(CONFIG_ESP_CONSOLE_UART_NUM, pdMS_TO_TICKS(100));
            uart_set_baudrate(CONFIG_ESP_CONSOLE_UART_NUM, (uint32_t)rate);
        }
        return;
    }
#endif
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
    if (!strcmp(line, "scene") || !strncmp(line, "scene ", 6)) {
        if (line[5] == ' ')
            shoal_set_scene(&world, atoi(line + 6));
        else
            shoal_cycle_scene(&world);
        sync_sd_for_world();
        ESP_LOGI(TAG, "change command=scene scene=%d stock=%d mode=%d", world.scene, world.stock, world.mode);
        return;
    }
    if (!strcmp(line, "stock") || !strncmp(line, "stock ", 6)) {
        if (line[5] == ' ')
            shoal_set_stock(&world, atoi(line + 6));
        else
            shoal_cycle_stock(&world);
        sync_sd_for_world();
        ESP_LOGI(TAG, "change command=stock scene=%d stock=%d mode=%d", world.scene, world.stock, world.mode);
        return;
    }
    if (!strcmp(line, "mode")) {
        shoal_cycle_mode(&world);
        ESP_LOGI(TAG, "change command=mode scene=%d stock=%d mode=%d", world.scene, world.stock, world.mode);
        return;
    }
    if (!strncmp(line, "food ", 5)) {
        const char *value = line + 5;
        int kind;
        if (!coordinate(&value, SHOAL_FOOD_KINDS, &kind) || *value)
            return;
        world.food_kind = (uint8_t)kind;
        ESP_LOGI(TAG, "food_kind=%u", (unsigned)world.food_kind);
        return;
    }
    if (!strncmp(line, "light ", 6)) {
        const char *value = line + 6;
        int mode;
        if (!coordinate(&value, SHOAL_LIGHT_MODES, &mode) || *value)
            return;
        world.light_mode = (ShoalLightMode)mode;
        if (using_sd_pack)
            shoal_pack_update_lighting(&sd_pack, &world, 0);
#if !CONFIG_SHOAL_PRESENT_FULL || CONFIG_SHOAL_P4_KDP
        damage.initialized = false;
#endif
        ESP_LOGI(TAG, "light_mode=%d", (int)world.light_mode);
        return;
    }
    if (!strncmp(line, "diffuser ", 9)) {
        world.diffuser_on = atoi(line + 9) != 0;
        return;
    }
    if (!strncmp(line, "algae ", 6)) {
        world.algae_enabled = atoi(line + 6) != 0;
        return;
    }
    if (!strncmp(line, "hud ", 4)) {
        world.hud_hidden = atoi(line + 4) == 0;
#if !CONFIG_SHOAL_PRESENT_FULL || CONFIG_SHOAL_P4_KDP
        damage.initialized = false;
#endif
        return;
    }
    if (!strncmp(line, "cam ", 4)) {
        float cx = 0.f, cy = 0.f;
        char trailing;
        if (sscanf(line + 4, "%f %f %c", &cx, &cy, &trailing) != 2 || !isfinite(cx) || !isfinite(cy)) {
            ESP_LOGW(TAG, "cam requires two finite coordinates");
            return;
        }
        shoal_set_camera(&world, cx, cy);
        ESP_LOGI(TAG, "cam target_x=%.2f target_y=%.2f", world.cam_target_x, world.cam_target_y);
        return;
    }
    if (!strncmp(line, "parallax ", 9)) {
        shoal_set_parallax_auto(&world, atoi(line + 9) != 0);
        ESP_LOGI(TAG, "parallax_auto=%d", world.parallax_auto ? 1 : 0);
        return;
    }
    if (!strcmp(line, "visitor")) {
        shoal_fauna_call(&world.fauna, world.scene);
        return;
    }
    if (!strcmp(line, "breed")) {
        shoal_trigger_breed(&world);
        return;
    }
    if (!strncmp(line, "spawn ", 6)) {
        if (shoal_spawn_fish(&world, atoi(line + 6)))
            sync_sd_for_world();
        return;
    }
    if (!strcmp(line, "save") && using_sd_pack) {
        ESP_LOGI(TAG, "save=%d", shoal_pack_save_state(&sd_pack, &world) ? 1 : 0);
        return;
    }
    if (!strcmp(line, "load") && using_sd_pack) {
        if (shoal_pack_load_state(&sd_pack, &world))
            sync_sd_for_world();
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
            while (isspace((unsigned char)*args)) args++;
            if (*args == '\0') {
                if (startle)
                    shoal_startle(&world, x, y);
                else
                    shoal_feed_kind(&world, x, y, (ShoalFoodKind)world.food_kind);
                ESP_LOGI(TAG, "%s source=serial x=%d y=%d", command, x, y);
                return;
            }
        }
    }
    ESP_LOGW(TAG, "commands: scene [n] | stock [n] | mode | food 0..3 | light 0..4 | visitor | breed | feed x y | startle x y | sdinfo | sdls | sdreload | save | load");
}

static void poll_console(void)
{
    static char line[224];
    static size_t used;
    static bool overflow;
    char bytes[64];
    int n = console_read(bytes, sizeof(bytes), 0);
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
    if (advanced == 1 && count < MAX_INTERVALS) {
        intervals[count++] = (uint32_t)(now - last);
    }
    frames += advanced;
    last = now;
    int64_t elapsed = now - start;
    if (elapsed < REPORT_US && count < MAX_INTERVALS)
        return;
#if CONFIG_IDF_TARGET_ESP32S31
    unsigned vsyncs = shoal_display_vsync_count();
    double scan_hz = (vsyncs - previous_vsyncs) * 1000000.0 / elapsed;
    ESP_LOGI(TAG, "scan_vsync_hz=%.2f inferred_pclk_mhz=%.2f", scan_hz, scan_hz * 1344 * 635 / 1000000.0);
    previous_vsyncs = vsyncs;
#endif
    qsort(intervals, count, sizeof(*intervals), compare_u32);
    unsigned rank95 = (count * 95 + 99) / 100;
    double p95 = count ? intervals[rank95 - 1] / 1000.0 : 0;
    ESP_LOGI(TAG, "stats frames=%u fps=%.2f p95_ms=%.2f meals=%u heap=%u psram=%u scene=%d stock=%d mode=%d fish=%u nest=%d sd=%d",
             frames, frames * 1000000.0 / elapsed, p95,
             state.meals, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             state.scene, state.stock, state.mode, state.fish, (int)state.nest, using_sd_pack ? 1 : 0);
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
             (pixels - previous_pixels) * 100.0 / (frames * (double)CANVAS_PIXELS));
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
    if (assets_suspended || surface->pixel_format != ESP_GSP_CANVAS_PIXEL_RGB565)
        return;
    int64_t start = esp_timer_get_time();
#if CONFIG_SHOAL_P4_KDP
    ShoalRect tile = {surface->x, surface->y, surface->width, surface->height};
    shoal_wide_draw(landscape, surface->pixels, (int)(surface->stride_bytes / 2), tile);
#else
    shoal_render(&world, active_assets(), surface->pixels, (int)(surface->stride_bytes / 2),
                 surface->x, surface->y, surface->width, surface->height);
#endif
    uint32_t elapsed = (uint32_t)(esp_timer_get_time() - start);
    portENTER_CRITICAL(&stats_lock);
    draw_us += elapsed;
    draw_calls++;
    drawn_pixels += (uint32_t)surface->width * surface->height;
    portEXIT_CRITICAL(&stats_lock);
}

static int64_t last_step;
static void tick(esp_gsp_handle_t ui, void *ctx)
{
    static int64_t fraction;
    static ShoalNestStage previous_nest[SHOAL_MAX_SCENES];
    static bool shark_visible;
    int old_rate = target_fps;
    int64_t start = esp_timer_get_time();
    if (console)
        poll_console();
    if (assets_suspended)
        return;

    int64_t now = esp_timer_get_time();
    int64_t elapsed = now - last_step;
    last_step = now;
    fraction += (elapsed > 250000 ? 250000 : elapsed) * 60;
    while (fraction >= 1000000) {
        shoal_step(&world, 1.0f / 60.0f);
        fraction -= 1000000;
    }
    if (using_sd_pack && shoal_pack_update_lighting(&sd_pack, &world, 25)) {
#if !CONFIG_SHOAL_PRESENT_FULL || CONFIG_SHOAL_P4_KDP
        damage.initialized = false;
#endif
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
        ESP_LOGI(TAG, "visitor scene=%d active=%d", world.scene, shark);
        shark_visible = shark;
    }
#if !CONFIG_SHOAL_PRESENT_FULL || CONFIG_SHOAL_P4_KDP
    ShoalRect changed[SHOAL_DAMAGE_MAX];
    unsigned count = shoal_damage_update(&damage, &world, active_assets(), changed);
#if CONFIG_SHOAL_P4_KDP
    for (unsigned i = 0; i < count; ++i) {
        ShoalRect r = changed[i];
        shoal_render(&world, active_assets(), landscape + r.y * SHOAL_WIDTH + r.x,
                     SHOAL_WIDTH, r.x, r.y, r.w, r.h);
    }
#endif
#endif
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
    for (unsigned i = 0; i < count; i++) {
        ShoalRect r = changed[i];
#if CONFIG_SHOAL_P4_KDP
        r = shoal_wide_dirty(r);
#endif
        gsp_rect_t dirty = {.x1 = r.x, .y1 = r.y, .x2 = r.x + r.w, .y2 = r.y + r.h};
        ESP_ERROR_CHECK(esp_gsp_canvas_invalidate_dirty(ui, GSP_AQUARIUM_BIND_HABITAT, dirty));
    }
#endif
}

static void on_pointer(esp_gsp_handle_t ui, int32_t x, int32_t y, bool pressed, void *ctx)
{
    static bool was_pressed, tracking, dragging;
    static int32_t down_x, down_y;
    static int64_t down_us;
    if (assets_suspended)
        return;
    int64_t now = esp_timer_get_time();
#if CONFIG_SHOAL_P4_KDP
    bool inside = shoal_wide_pointer(&x, &y);
#else
    bool inside = x >= 0 && x < SHOAL_WIDTH && y >= 0 && y < SHOAL_HEIGHT;
#endif
    if (pressed && !was_pressed) {
        tracking = inside;
        down_x = x;
        down_y = y;
        down_us = now;
        dragging = false;
    } else if (tracking && pressed && was_pressed) {
        int32_t dx = x - down_x, dy = y - down_y;
        if (!dragging && y > 48 && (dx * dx + dy * dy >= 18 * 18 || now - down_us > 220000)) {
            dragging = true;
            shoal_pointer_lure(&world, x, y, true);
        } else if (dragging) {
            shoal_pointer_lure(&world, x, y, true);
        }
    } else if (tracking && !pressed && was_pressed) {
        tracking = false;
        if (dragging) {
            shoal_pointer_lure(&world, x, y, false);
            dragging = false;
        } else {
            int old_sc = world.scene, old_st = world.stock;
            shoal_tap(&world, down_x, down_y);
            if (world.scene != old_sc || world.stock != old_st)
                sync_sd_for_world();
            ESP_LOGI(TAG, "tap source=touch x=%d y=%d scene=%d stock=%d mode=%d",
                     (int)down_x, (int)down_y, world.scene, world.stock, world.mode);
        }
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
    if (!console)
        ESP_LOGW(TAG, "serial input unavailable");

    // Mount microSD card (4-bit SDMMC) and try loading the full v2 pack from /sdcard/shoal
    shoal_sdcard_mount();

#if CONFIG_SHOAL_ASSETS_FLASH
    const size_t atlas_bytes = (uintptr_t)_binary_shoal_fish_end - (uintptr_t)_binary_shoal_fish_start;
    ESP_ERROR_CHECK(shoal_atlas_valid(_binary_shoal_fish_start, atlas_bytes) ? ESP_OK : ESP_ERR_INVALID_SIZE);
    fallback_assets = (ShoalAssets){
        .scenes = {{_binary_shoal_habitat_start, _binary_shoal_mask_start},
                   {_binary_shoal_riverbank_start, _binary_shoal_riverbank_mask_start},
                   {_binary_shoal_blackwater_start, _binary_shoal_blackwater_mask_start}},
        .atlas = _binary_shoal_fish_start,
        .scene_count = SHOAL_SCENES,
        .species_count = SHOAL_SPECIES,
        .stock_count = SHOAL_STOCKS,
    };
#endif
#if CONFIG_SHOAL_P4_KDP
    landscape = board_alloc(SHOAL_WIDTH * SHOAL_HEIGHT * sizeof(*landscape), true);
    ESP_ERROR_CHECK(landscape ? ESP_OK : ESP_ERR_NO_MEM);
#endif
    try_open_sd_pack();
#if CONFIG_SHOAL_P4_KDP
    shoal_render(&world, active_assets(), landscape, SHOAL_WIDTH, 0, 0, SHOAL_WIDTH, SHOAL_HEIGHT);
#endif

    esp_gsp_handle_t ui;
    esp_gsp_config_t app = gsp_bundle_config();
    ESP_ERROR_CHECK(esp_gsp_esp_lcd_start_prepared(&app, &lcd, prepare, NULL, &ui));
    ESP_LOGI(TAG, "SHOAL_READY target=%s fish=%u sd_pack=%d free_psram=%u renderer=GSP-Canvas/ESP-LCD",
             CONFIG_IDF_TARGET, world.count, using_sd_pack ? 1 : 0,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));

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
