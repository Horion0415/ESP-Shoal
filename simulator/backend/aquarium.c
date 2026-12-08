// SPDX-License-Identifier: Apache-2.0
#include "shoal.h"
#define GSP_BUNDLE_ENABLE_RAW_IDS
#include "bundle_gsp.h"
#include "gsp_sim_bridge.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

static Shoal world;
static ShoalAssets assets;
static bool pressed;
static void *timer;
static uint64_t previous_ms;
static unsigned remainder;

// The runner sets cwd to the immutable input asset directory.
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
    if (s->pixel_format == ESP_GSP_CANVAS_PIXEL_RGB565) {
        shoal_render(&world, &assets, s->pixels, (int)(s->stride_bytes / 2), s->x, s->y, s->width,
                     s->height);
    }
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
    (void)esp_gsp_canvas_invalidate(ui, GSP_AQUARIUM_BIND_HABITAT);
}

esp_gsp_err_t gsp_bridge_app_init(esp_gsp_handle_t ui)
{
    const size_t background_bytes = SHOAL_WIDTH * SHOAL_HEIGHT * sizeof(uint16_t);
    const size_t mask_bytes = SHOAL_WIDTH * SHOAL_HEIGHT / 8;
    size_t atlas_bytes = 0;
    assets.background = read_asset("habitat.rgb565", background_bytes, NULL);
    assets.mask = read_asset("habitat-mask.bin", mask_bytes, NULL);
    assets.other_background[0] = read_asset("riverbank.rgb565", background_bytes, NULL);
    assets.other_mask[0] = read_asset("riverbank-mask.bin", mask_bytes, NULL);
    assets.other_background[1] = read_asset("blackwater.rgb565", background_bytes, NULL);
    assets.other_mask[1] = read_asset("blackwater-mask.bin", mask_bytes, NULL);
    assets.atlas = read_asset("fish-atlas.bin", 0, &atlas_bytes);
    if (!assets.background || !assets.mask || !assets.other_background[0] ||
        !assets.other_mask[0] || !assets.other_background[1] || !assets.other_mask[1] ||
        !assets.atlas || !shoal_atlas_valid(assets.atlas, atlas_bytes)) {
        fprintf(stderr, "ESP-Shoal: missing habitat or invalid fish atlas\n");
        return ESP_GSP_FAIL;
    }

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
    timer = esp_gsp_timer_create(ui, 33, tick, NULL);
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
    free((void *)assets.background);
    free((void *)assets.mask);
    for (unsigned i = 0; i < 2; ++i) {
        free((void *)assets.other_background[i]);
        free((void *)assets.other_mask[i]);
    }
    free((void *)assets.atlas);
    assets = (ShoalAssets){0};
    timer = NULL;
}
