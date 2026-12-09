// SPDX-License-Identifier: Apache-2.0
#define _POSIX_C_SOURCE 200809L
#include "shoal_damage.h"
#include "assets.h"
#define GSP_BUNDLE_ENABLE_RAW_IDS
#include "bundle_gsp.h"
#include "gsp_sim_bridge.h"

#include <ctype.h>
#include <math.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static Shoal world;
static ShoalPack *pack;
static ShoalDamage damage;
static ShoalRect changes[SHOAL_DAMAGE_MAX];
static unsigned change_count;
static bool pressed;
static bool dragging_lure;
static int down_x, down_y;
static uint64_t down_ms;
static void *timer;
static uint64_t previous_ms;
static double remainder_steps;

// Studio playback & telemetry state
static bool paused;
static int step_once;
static float time_scale = 1.0f;
static double last_draw_ms;
static double ema_draw_ms;
static unsigned last_dirty_count;
static double last_dirty_pct;
static uint64_t last_state_write_ms;
static FILE *control;
static unsigned file_sequence;
static const char *file_action = "";
static bool file_ok;
static const char *state_path;

static double monotonic_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec * 1e-6;
}

static void sync_pack_for_world(void)
{
    shoal_pack_select_scene(pack, world.scene);
    shoal_bind_assets(&world, &pack->assets);
    shoal_pack_sync_species(pack, &world);
    shoal_pack_update_lighting(pack, &world, 0);
}

static void draw(const esp_gsp_canvas_surface_t *s, void *ctx)
{
    (void)ctx;
    if (s->pixel_format != ESP_GSP_CANVAS_PIXEL_RGB565)
        return;
    double t0 = monotonic_ms();
    uint16_t *pixels = s->pixels;
    int stride = (int)(s->stride_bytes / sizeof(*pixels));
    size_t drawn_px = 0;
    if (!change_count || s->x || s->y || s->width != SHOAL_WIDTH || s->height != SHOAL_HEIGHT) {
        shoal_render(&world, &pack->assets, pixels, stride, s->x, s->y, s->width, s->height);
        drawn_px = (size_t)s->width * s->height;
        last_dirty_count = 1;
    } else {
        last_dirty_count = change_count;
        for (unsigned i = 0; i < change_count; ++i) {
            ShoalRect r = changes[i];
            shoal_render(&world, &pack->assets, pixels + r.y * stride + r.x, stride, r.x, r.y, r.w, r.h);
            drawn_px += (size_t)r.w * r.h;
        }
    }
    last_draw_ms = monotonic_ms() - t0;
    ema_draw_ms = ema_draw_ms > 0.0 ? ema_draw_ms * 0.85 + last_draw_ms * 0.15 : last_draw_ms;
    last_dirty_pct = 100.0 * (double)drawn_px / (double)(SHOAL_WIDTH * SHOAL_HEIGHT);
    change_count = 0;
}

static void pointer(esp_gsp_handle_t ui, int32_t x, int32_t y, bool down, void *ctx)
{
    (void)ui;
    (void)ctx;
    uint64_t now = gsp_sim_bridge_time_ms();
    if (down && !pressed) {
        down_x = x;
        down_y = y;
        down_ms = now;
        dragging_lure = false;
    } else if (down && pressed) {
        int dx = x - down_x, dy = y - down_y;
        if (!dragging_lure && (dx * dx + dy * dy >= 18 * 18 || now - down_ms > 220)) {
            if (y > 48) {
                dragging_lure = true;
                shoal_pointer_lure(&world, x, y, true);
            }
        } else if (dragging_lure) {
            shoal_pointer_lure(&world, x, y, true);
        }
    } else if (!down && pressed) {
        if (dragging_lure) {
            shoal_pointer_lure(&world, x, y, false);
            dragging_lure = false;
        } else {
            int old_scene = world.scene, old_stock = world.stock;
            shoal_tap(&world, down_x, down_y);
            if (world.scene != old_scene || world.stock != old_stock)
                sync_pack_for_world();
        }
    }
    pressed = down;
}

static bool reload_assets(void)
{
    ShoalPack *candidate = calloc(1, sizeof(*candidate));
    if (!candidate)
        return false;
    bool ok = aquarium_assets_load(candidate) &&
              world.scene < candidate->habitat_count && world.stock < candidate->stock_count;
    for (unsigned i = 0; ok && i < world.count; ++i)
        ok = (unsigned)world.fish[i].species < (unsigned)candidate->species_count;
    if (ok)
        ok = shoal_pack_select_scene(candidate, world.scene) && shoal_pack_sync_species(candidate, &world);
    if (ok) {
        ShoalPack *old = pack;
        pack = candidate;
        candidate = old;
    }
    aquarium_assets_release(candidate);
    free(candidate);
    shoal_pack_activate_catalog(pack);
    if (ok) {
        sync_pack_for_world();
        damage.initialized = false;
    }
    return ok;
}

static void apply_command(const char *line)
{
    char cmd[32] = {0};
    double a = 0, b = 0, c = 0;
    int n = sscanf(line, "%31s %lf %lf %lf", cmd, &a, &b, &c);
    if (n < 1 || !isfinite(a) || !isfinite(b) || !isfinite(c) ||
        fabs(a) > INT_MAX || fabs(b) > INT_MAX || fabs(c) > INT_MAX)
        return;

    if (!strcmp(cmd, "scene") && n >= 2) {
        shoal_set_scene(&world, (int)a);
        sync_pack_for_world();
        damage.initialized = false;
    } else if (!strcmp(cmd, "stock") && n >= 2) {
        shoal_set_stock(&world, (int)a);
        sync_pack_for_world();
    } else if (!strcmp(cmd, "mode") && n >= 2) {
        shoal_set_mode(&world, (int)a);
    } else if (!strcmp(cmd, "food_kind") && n >= 2) {
        world.food_kind = (uint8_t)(((int)a % SHOAL_FOOD_KINDS + SHOAL_FOOD_KINDS) % SHOAL_FOOD_KINDS);
    } else if (!strcmp(cmd, "light") && n >= 2) {
        world.light_mode = (ShoalLightMode)(((int)a % SHOAL_LIGHT_MODES + SHOAL_LIGHT_MODES) % SHOAL_LIGHT_MODES);
        shoal_pack_update_lighting(pack, &world, 0);
        damage.initialized = false;
    } else if (!strcmp(cmd, "day_phase") && n >= 2) {
        world.day_phase = (float)fmax(0.0, fmin(0.999, a));
        world.light_mode = SHOAL_LIGHT_AUTO;
        shoal_pack_update_lighting(pack, &world, 0);
        damage.initialized = false;
    } else if (!strcmp(cmd, "current") && n >= 2) {
        world.current_scale = (float)fmax(0.0, fmin(2.5, a));
    } else if (!strcmp(cmd, "diffuser") && n >= 2) {
        world.diffuser_on = a > 0.5;
    } else if (!strcmp(cmd, "algae") && n >= 2) {
        world.algae_enabled = a > 0.5;
        if (world.algae_enabled) {
            for (int i = 0; i < SHOAL_ALGAE_SPOTS; ++i)
                if (world.ecology.algae[i].density < 45)
                    world.ecology.algae[i].density = 65;
        }
        damage.initialized = false;
    } else if (!strcmp(cmd, "hud") && n >= 2) {
        world.hud_hidden = a < 0.5;
        damage.initialized = false;
    } else if (!strcmp(cmd, "debug") && n >= 2) {
        world.debug_overlay = (uint8_t)((int)a & 0x0f);
        damage.initialized = false;
    } else if (!strcmp(cmd, "cam") && n >= 2) {
        shoal_set_camera(&world, (float)a, n >= 3 ? (float)b : 0.f);
    } else if (!strcmp(cmd, "parallax") && n >= 2) {
        shoal_set_parallax_auto(&world, a > 0.5);
    } else if (!strcmp(cmd, "pause") && n >= 2) {
        paused = a > 0.5;
    } else if (!strcmp(cmd, "speed") && n >= 2) {
        time_scale = (float)fmax(0.1, fmin(4.0, a));
    } else if (!strcmp(cmd, "step")) {
        paused = true;
        int steps = (n >= 2 && a > 1) ? (int)a : 1;
        if (steps <= INT_MAX - step_once)
            step_once += steps;
    } else if (!strcmp(cmd, "spawn") && n >= 2) {
        if (shoal_spawn_fish(&world, (int)a))
            sync_pack_for_world();
    } else if (!strcmp(cmd, "remove") && n >= 2 && a >= 0 && a < world.count) {
        shoal_remove_fish(&world, (unsigned)a);
    } else if (!strcmp(cmd, "feed") && n >= 3) {
        ShoalFoodKind k = n >= 4 ? (ShoalFoodKind)((int)c % SHOAL_FOOD_KINDS) : (ShoalFoodKind)world.food_kind;
        shoal_feed_kind(&world, (int)a, (int)b, k);
    } else if (!strcmp(cmd, "knock") && n >= 3) {
        shoal_startle(&world, (int)a, (int)b);
    } else if (!strcmp(cmd, "lure") && n >= 4) {
        shoal_pointer_lure(&world, (int)a, (int)b, c > 0.5);
    } else if (!strcmp(cmd, "visitor")) {
        shoal_fauna_call(&world.fauna, world.scene);
    } else if (!strcmp(cmd, "breed")) {
        shoal_trigger_breed(&world);
    } else if (!strcmp(cmd, "save")) {
        file_action = "save";
        file_ok = shoal_pack_save_state(pack, &world);
        ++file_sequence;
    } else if (!strcmp(cmd, "load")) {
        file_action = "load";
        file_ok = shoal_pack_load_state(pack, &world);
        ++file_sequence;
        if (file_ok) {
            sync_pack_for_world();
            damage.initialized = false;
        }
    } else if (!strcmp(cmd, "reload")) {
        file_action = "reload";
        file_ok = reload_assets();
        ++file_sequence;
    }
}

static void poll_control_file(void)
{
    if (!control)
        return;
    clearerr(control);
    char line[512];
    for (unsigned i = 0; i < 64; ++i) {
        fpos_t start;
        if (fgetpos(control, &start) || !fgets(line, sizeof(line), control))
            break;
        if (!strchr(line, '\n')) {
            fsetpos(control, &start);
            break;
        }
        apply_command(line);
    }
}

static void write_state_snapshot(uint64_t now)
{
    if (!state_path || now - last_state_write_ms < 150)
        return;
    last_state_write_ms = now;
    char tmp[320];
    snprintf(tmp, sizeof(tmp), "%s.tmp", state_path);
    FILE *f = fopen(tmp, "wb");
    if (!f)
        return;
    fprintf(f,
            "{\"scene\":%d,\"scene_count\":%d,\"stock\":%d,\"stock_count\":%d,"
            "\"mode\":%d,\"food_kind\":%u,\"light_mode\":%d,\"day_phase\":%.4f,"
            "\"current_scale\":%.2f,\"diffuser_on\":%s,\"algae_enabled\":%s,"
            "\"hud_hidden\":%s,\"debug_overlay\":%u,\"paused\":%s,\"time_scale\":%.2f,"
            "\"file_sequence\":%u,\"file_action\":\"%s\",\"file_ok\":%s,"
            "\"cam_x\":%.3f,\"parallax_auto\":%s,\"diorama_3d\":%s,"
            "\"meals\":%u,\"count\":%u,\"species_count\":%d,\"nest_stage\":%d,"
            "\"visitor_active\":%s,\"sifts\":%u,\"algae_cleaned\":%u,"
            "\"draw_ms\":%.2f,\"dirty_count\":%u,\"dirty_pct\":%.1f,\"v2_pack\":%s,\"fish\":[",
            world.scene, world.scene_count, world.stock, world.stock_count,
            world.mode, (unsigned)world.food_kind, (int)world.light_mode, world.day_phase,
            world.current_scale, world.diffuser_on ? "true" : "false",
            world.algae_enabled ? "true" : "false", world.hud_hidden ? "true" : "false",
            (unsigned)world.debug_overlay, paused ? "true" : "false", time_scale,
            file_sequence, file_action, file_ok ? "true" : "false",
            world.cam_x, world.parallax_auto ? "true" : "false",
            world.diorama_3d ? "true" : "false",
            world.meals, world.count, world.species_count,
            (int)world.ecology.nurseries[world.scene].stage,
            world.fauna.shark_age >= 0 ? "true" : "false",
            world.ecology.sifts, world.ecology.algae_cleaned,
            ema_draw_ms, last_dirty_count, last_dirty_pct,
            pack->loaded_v2 ? "true" : "false");
    for (unsigned i = 0; i < world.count; ++i) {
        const ShoalFish *fi = &world.fish[i];
        int x, y;
        shoal_fish_screen_position(&world, fi, &x, &y);
        fprintf(f, "%s{\"i\":%u,\"sp\":%d,\"x\":%d,\"y\":%d,\"z\":%d,\"sz\":%.2f,\"st\":%u}",
                i ? "," : "", i, fi->species, x, y,
                (int)fi->z, fi->size, (unsigned)fi->state);
    }
    fputs("]}\n", f);
    fclose(f);
    rename(tmp, state_path);
}

static void tick(esp_gsp_handle_t ui, void *ctx)
{
    (void)ctx;
    poll_control_file();

    uint64_t now = gsp_sim_bridge_time_ms();
    uint64_t elapsed = now - previous_ms;
    previous_ms = now;

    if (!paused) {
        double capped = (double)(elapsed > 250 ? 250 : elapsed);
        remainder_steps += capped * 0.06 * (double)time_scale;
        int guard = 0;
        while (remainder_steps >= 1.0 && guard < 16) {
            shoal_step(&world, 1.0f / 60.0f);
            remainder_steps -= 1.0;
            guard++;
        }
    } else if (step_once > 0) {
        shoal_step(&world, 1.0f / 60.0f);
        step_once--;
    }

    // Spread automatic lighting updates across ticks.
    bool lit_changed = shoal_pack_update_lighting(pack, &world, 40);
    if (lit_changed)
        damage.initialized = false;

    bool pending = change_count != 0;
    change_count = shoal_damage_update(&damage, &world, &pack->assets, changes);
    if (pending) {
        change_count = 1;
        changes[0] = (ShoalRect){0, 0, SHOAL_WIDTH, SHOAL_HEIGHT};
    }
    for (unsigned i = 0; i < change_count; ++i) {
        ShoalRect r = changes[i];
        gsp_rect_t rect = {.x1 = r.x, .y1 = r.y, .x2 = r.x + r.w, .y2 = r.y + r.h};
        esp_gsp_canvas_invalidate_dirty(ui, GSP_AQUARIUM_BIND_HABITAT, rect);
    }
    write_state_snapshot(now);
}

esp_gsp_err_t gsp_bridge_app_init(esp_gsp_handle_t ui)
{
    pack = calloc(1, sizeof(*pack));
    if (!pack || !aquarium_assets_load(pack)) {
        free(pack);
        pack = NULL;
        return ESP_GSP_FAIL;
    }
    damage = (ShoalDamage){0};
    change_count = 0;
    const char *ctrl_path = getenv("SHOAL_CTRL_FILE");
    control = ctrl_path ? fopen(ctrl_path, "rb") : NULL;
    if (ctrl_path && !control)
        return ESP_GSP_FAIL;
    file_sequence = 0;
    state_path = getenv("SHOAL_STATE_FILE");
    paused = false;
    step_once = 0;
    time_scale = 1.0f;
    ema_draw_ms = 0.0;
    last_state_write_ms = 0;

    ShoalConfig config = shoal_default_config;
    const char *seed = getenv("SHOAL_SEED");
    const char *school_size = getenv("SHOAL_SCHOOL_SIZE");
    if (school_size)
        config.school_size = atoi(school_size);
    else if (pack->loaded_v2)
        config.school_size = 9; // One additional bottom feeder completes the stock.

    shoal_init(&world, seed ? (uint32_t)strtoul(seed, NULL, 0) : 0x53484f41u, &config);
    shoal_bind_assets(&world, &pack->assets);
    if (pack->loaded_v2) {
        // Default to EXOTIC Showcase (Discus, Angelfish, Betta, Tetras, Rasbora, Pleco) on Wood!
        shoal_set_stock(&world, 1);
    }
    sync_pack_for_world();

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
    dragging_lure = false;
    remainder_steps = 0.0;
    previous_ms = gsp_sim_bridge_time_ms();
    const char *fps = getenv("SHOAL_FPS");
    int period_ms = fps && atoi(fps) == 30 ? 33 : 16;
    timer = esp_gsp_timer_create(ui, period_ms, tick, NULL);
    fprintf(stderr, "ESP-Shoal: GSP canvas 1024x600, %u fish, %s, seed 0x%08x\n",
            world.count, pack->loaded_v2 ? "indexed pack" : "embedded artwork",
            seed ? (uint32_t)strtoul(seed, NULL, 0) : 0x53484f41u);
    if (!timer)
        return ESP_GSP_ERR_NO_MEM;
    const char *ready_path = getenv("SHOAL_BACKEND_READY");
    if (ready_path) {
        FILE *ready = fopen(ready_path, "wb");
        if (!ready)
            return ESP_GSP_FAIL;
        if (fclose(ready))
            return ESP_GSP_FAIL;
    }
    return ESP_GSP_OK;
}

void gsp_bridge_app_deinit(esp_gsp_handle_t ui)
{
    if (timer)
        esp_gsp_timer_delete(ui, timer);
    esp_gsp_set_pointer_observer(ui, NULL, NULL);
    esp_gsp_canvas_stop(ui, GSP_AQUARIUM_BIND_HABITAT);
    if (control)
        fclose(control);
    control = NULL;
    if (pack) {
        aquarium_assets_release(pack);
        free(pack);
        pack = NULL;
    }
    timer = NULL;
}
