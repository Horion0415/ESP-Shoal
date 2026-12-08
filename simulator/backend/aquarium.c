// SPDX-License-Identifier: Apache-2.0
#include "shoal_damage.h"
#define GSP_BUNDLE_ENABLE_RAW_IDS
#include "bundle_gsp.h"
#include "gsp_sim_bridge.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

static Shoal world;
static ShoalAssets assets;
static ShoalDamage damage;
static ShoalRect changes[SHOAL_DAMAGE_MAX];
static unsigned change_count;
static bool pressed;
static void *timer;
static uint64_t previous_ms;
static unsigned remainder;

// The launcher selects the packed asset directory.
static void *read_asset(const char *name, size_t expected_size, size_t *out_size)
{
    FILE *file = fopen(name, "rb");
    uint8_t *data = NULL;
    if (file && fseek(file, 0, SEEK_END) == 0) {
        long bytes = ftell(file);
        if (bytes > 0 && (!expected_size || (size_t)bytes == expected_size) &&
            fseek(file, 0, SEEK_SET) == 0) {
            data = malloc((size_t)bytes);
            if (data && fread(data, 1, (size_t)bytes, file) != (size_t)bytes) {
                free(data);
                data = NULL;
            }
            if (data && out_size)
                *out_size = (size_t)bytes;
        }
    }
    if (!data)
        fprintf(stderr, "ESP-Shoal: could not load %s\n", name);
    if (file)
        fclose(file);
    return data;
}

static void draw(const esp_gsp_canvas_surface_t *s, void *ctx)
{
    (void)ctx;
    if (s->pixel_format != ESP_GSP_CANVAS_PIXEL_RGB565)
        return;
    uint16_t *pixels = s->pixels;
    int stride = (int)(s->stride_bytes / sizeof(*pixels));
    // The native bridge retains the full Canvas between draw callbacks.
    if (!change_count || s->x || s->y || s->width != SHOAL_WIDTH || s->height != SHOAL_HEIGHT) {
        shoal_render(&world, &assets, pixels, stride, s->x, s->y, s->width, s->height);
    } else {
        for (unsigned i = 0; i < change_count; ++i) {
            ShoalRect r = changes[i];
            shoal_render(&world, &assets, pixels + r.y * stride + r.x, stride, r.x, r.y, r.w, r.h);
        }
    }
    change_count = 0;
}

static void pointer(esp_gsp_handle_t ui, int32_t x, int32_t y, bool down, void *ctx)
{
    (void)ui;
    (void)ctx;
    if (down && !pressed)
        shoal_tap(&world, x, y);
    pressed = down;
}

static void tick(esp_gsp_handle_t ui, void *ctx)
{
    (void)ctx;
    uint64_t now = gsp_sim_bridge_time_ms();
    uint64_t elapsed = now - previous_ms;
    previous_ms = now;
    // Seconds advance independently from the cost of uploading/drawing a frame.
    // Cap overdue work on resume from debugger or OS suspension.
    remainder += (unsigned)(elapsed > 250 ? 250 : elapsed) * 60;
    while (remainder >= 1000) {
        shoal_step(&world, 1.0f / 60.0f);
        remainder -= 1000;
    }
    bool pending = change_count != 0;
    change_count = shoal_damage_update(&damage, &world, &assets, changes);
    if (pending) {
        // A second tick arrived before the previous changes were drawn.
        change_count = 1;
        changes[0] = (ShoalRect){0, 0, SHOAL_WIDTH, SHOAL_HEIGHT};
    }
    for (unsigned i = 0; i < change_count; ++i) {
        ShoalRect r = changes[i];
        gsp_rect_t rect = {.x1 = r.x, .y1 = r.y, .x2 = r.x + r.w, .y2 = r.y + r.h};
        esp_gsp_canvas_invalidate_dirty(ui, GSP_AQUARIUM_BIND_HABITAT, rect);
    }
}

static void release_assets(void)
{
    for (int i = 0; i < SHOAL_SCENES; ++i) {
        free((void *)assets.scenes[i].pixels);
        free((void *)assets.scenes[i].mask);
    }
    free((void *)assets.atlas);
    assets = (ShoalAssets){0};
}

esp_gsp_err_t gsp_bridge_app_init(esp_gsp_handle_t ui)
{
    const size_t background_bytes = SHOAL_WIDTH * SHOAL_HEIGHT * sizeof(uint16_t);
    const size_t mask_bytes = SHOAL_WIDTH * SHOAL_HEIGHT / 8;
    size_t atlas_bytes = 0;
    const char *const backgrounds[] = {"habitat.rgb565", "riverbank.rgb565", "blackwater.rgb565"};
    const char *const masks[] = {"habitat-mask.bin", "riverbank-mask.bin", "blackwater-mask.bin"};
    for (int i = 0; i < SHOAL_SCENES; ++i) {
        assets.scenes[i].pixels = read_asset(backgrounds[i], background_bytes, NULL);
        assets.scenes[i].mask = read_asset(masks[i], mask_bytes, NULL);
        if (!assets.scenes[i].pixels || !assets.scenes[i].mask) {
            release_assets();
            return ESP_GSP_FAIL;
        }
    }
    assets.atlas = read_asset("fish-atlas.bin", 0, &atlas_bytes);
    if (!shoal_atlas_valid(assets.atlas, atlas_bytes)) {
        fprintf(stderr, "ESP-Shoal: invalid fish-atlas.bin (%zu bytes). Rebuild with tools/pack_fish.py.\n", atlas_bytes);
        release_assets();
        return ESP_GSP_FAIL;
    }

    damage = (ShoalDamage){0};
    change_count = 0;
    ShoalConfig config = shoal_default_config;
    const char *seed = getenv("SHOAL_SEED");
    const char *school_size = getenv("SHOAL_SCHOOL_SIZE");
    if (school_size)
        config.school_size = atoi(school_size);
    shoal_init(&world, seed ? (uint32_t)strtoul(seed, NULL, 0) : 0x53484f41u, &config);
    esp_gsp_err_t result = esp_gsp_set_pointer_observer(ui, pointer, NULL);
    if (result == ESP_GSP_OK)
        result = esp_gsp_canvas_set_draw_cb(ui, GSP_AQUARIUM_BIND_HABITAT, draw, NULL);
    if (result == ESP_GSP_OK)
        result = gsp_sim_bridge_poll(ui, 0);
    if (result == ESP_GSP_OK)
        result = esp_gsp_flush(ui, 2000);
    if (result != ESP_GSP_OK) {
        fprintf(stderr, "ESP-Shoal: canvas setup failed (%d)\n", result);
        return result;
    }
    pressed = false;
    remainder = 0;
    previous_ms = gsp_sim_bridge_time_ms();
    const char *fps = getenv("SHOAL_FPS");
    int period_ms = fps && atoi(fps)==30 ? 33 : 16;
    timer = esp_gsp_timer_create(ui, period_ms, tick, NULL);
    fprintf(stderr, "ESP-Shoal: GSP canvas 1024x600, %u fish, seed 0x%08x\n", world.count,
            seed ? (uint32_t)strtoul(seed, NULL, 0) : 0x53484f41u);
    return timer ? ESP_GSP_OK : ESP_GSP_ERR_NO_MEM;
}

void gsp_bridge_app_deinit(esp_gsp_handle_t ui)
{
    if (timer)
        esp_gsp_timer_delete(ui, timer);
    esp_gsp_set_pointer_observer(ui, NULL, NULL);
    esp_gsp_canvas_stop(ui, GSP_AQUARIUM_BIND_HABITAT);
    release_assets();
    timer = NULL;
}
