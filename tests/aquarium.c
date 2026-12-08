// SPDX-License-Identifier: Apache-2.0
// Host regression for fixed-step feeding, depth occlusion and the Canvas clip contract.
#include "shoal.h"
#include "shoal_damage.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition);                        \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)

static void *read_asset(const char *path, size_t size)
{
    FILE *f = fopen(path, "rb");
    CHECK(f);
    void *data = malloc(size);
    CHECK(data && fread(data, 1, size, f) == size && fgetc(f) == EOF);
    fclose(f);
    return data;
}
static void check_water(const ShoalAssets *assets, uint16_t *frame, uint16_t *previous)
{
    Shoal world;
    shoal_init(&world, 42, &shoal_default_config);
    const size_t bytes = SHOAL_WIDTH * SHOAL_HEIGHT * sizeof(*frame);
    for (int scene = 0; scene < SHOAL_SCENES; ++scene) {
        const ShoalBackdrop *background = &assets->scenes[scene];
        world.scene = scene;
        world.time = 0;
        bool moving[SHOAL_WATER_PATCHES] = {0};
        for (unsigned i = 0; i < 72; ++i) {
            memcpy(frame, background->pixels, bytes);
            shoal_water_draw(&world, background, frame, SHOAL_WIDTH, 0, 0, SHOAL_WIDTH, SHOAL_HEIGHT);
            ShoalFootprint patches[SHOAL_WATER_PATCHES];
            shoal_water_footprints(&world, patches);
            for (unsigned k = 0; i && k < SHOAL_WATER_PATCHES; ++k) {
                ShoalFootprint p = patches[k];
                CHECK(p.x >= 0 && p.y >= 0 && p.w >= 0 && p.h >= 0 &&
                      p.x + p.w <= SHOAL_WIDTH && p.y + p.h <= SHOAL_HEIGHT);
                CHECK((p.w == 0) == (p.h == 0));
                for (int y = p.y; !moving[k] && y < p.y + p.h; ++y) {
                    size_t pos = (size_t)y * SHOAL_WIDTH + p.x;
                    moving[k] = memcmp(frame + pos, previous + pos, p.w * sizeof(*frame)) != 0;
                }
            }
            memcpy(previous, frame, bytes);
            world.time += 1.0 / 30;
        }
        for (unsigned k = 0; k < SHOAL_WATER_PATCHES; ++k)
            CHECK(moving[k]);
    }
}

// Moving illumination may change brightness, but it must preserve the photographed geometry.
static void check_lit_surfaces(uint16_t *pattern, uint16_t *out)
{
    const size_t pixels = SHOAL_WIDTH * SHOAL_HEIGHT;
    for (size_t i = 0; i < pixels; ++i)
        pattern[i] = ((i ^ (i / SHOAL_WIDTH)) & 1) ? 0xf800 : 0x001f;
    Shoal world;
    shoal_init(&world, 42, &shoal_default_config);
    for (int scene = 0; scene < SHOAL_SCENES; ++scene) {
        world.scene = scene;
        for (int phase = 0; phase < 8; ++phase) {
            world.time = phase * .37;
            ShoalFootprint patches[SHOAL_WATER_PATCHES];
            shoal_water_footprints(&world, patches);
            memcpy(out, pattern, pixels * sizeof(*out));
            ShoalBackdrop plate = {.pixels = pattern};
            shoal_water_draw(&world, &plate, out, SHOAL_WIDTH, 0, 0, SHOAL_WIDTH, SHOAL_HEIGHT);
            for (unsigned k = 3; k < SHOAL_WATER_PATCHES; ++k) {
                ShoalFootprint p = patches[k];
                for (int y = p.y; y < p.y + p.h; ++y) {
                    for (int x = p.x; x < p.x + p.w; ++x) {
                        bool behind_leaf = false;
                        for (unsigned j = 0; j < 3; ++j) {
                            ShoalFootprint leaf = patches[j];
                            behind_leaf |= x >= leaf.x && x < leaf.x + leaf.w &&
                                           y >= leaf.y && y < leaf.y + leaf.h;
                        }
                        if (behind_leaf)
                            continue;
                        int n = y * SHOAL_WIDTH + x;
                        CHECK(((out[n] >> 11) > (out[n] & 31)) == (pattern[n] == 0xf800));
                    }
                }
            }
        }
    }
}

static void check_water_input(const ShoalAssets *assets, uint16_t *calm, uint16_t *disturbed)
{
    Shoal world;
    shoal_init(&world, 42, &shoal_default_config);
    size_t bytes = SHOAL_WIDTH * SHOAL_HEIGHT * sizeof(*calm);
    for (int scene = 0; scene < SHOAL_SCENES; ++scene) {
        world.scene = scene;
        world.ripple_age = 10;
        ShoalFootprint patches[SHOAL_WATER_PATCHES];
        shoal_water_footprints(&world, patches);
        ShoalFootprint light = patches[3];
        ShoalBackdrop bg = assets->scenes[scene];
        memcpy(calm, bg.pixels, bytes);
        shoal_water_draw(&world, &bg, calm, SHOAL_WIDTH, 0, 0, SHOAL_WIDTH, SHOAL_HEIGHT);
        shoal_tap(&world, light.x + light.w/2, light.y + light.h/2);
        world.ripple_age = .17f;
        memcpy(disturbed, bg.pixels, bytes);
        shoal_water_draw(&world, &bg, disturbed, SHOAL_WIDTH, 0, 0, SHOAL_WIDTH, SHOAL_HEIGHT);
        CHECK(memcmp(calm, disturbed, bytes) != 0);
        world.ripple_age = 3;
        memcpy(disturbed, bg.pixels, bytes);
        shoal_water_draw(&world, &bg, disturbed, SHOAL_WIDTH, 0, 0, SHOAL_WIDTH, SHOAL_HEIGHT);
        CHECK(memcmp(calm, disturbed, bytes) == 0);
    }
}

static void check_swallow(void)
{
    Shoal w;
    shoal_init(&w, 42, &shoal_default_config);
    w.mode = 2;
    w.challenge_left = 45;
    for (unsigned i = 0; i < w.count; ++i) w.fish[i].x = 860;
    ShoalFish *f = &w.fish[0];
    f->x = 400; f->y = 220; f->z = 0; f->size = 1; f->heading = 0;
    f->speed = 0;
    w.food[0] = (ShoalFood){.active = true, .x = 459, .y = 224, .z = 0};
    w.food[1] = (ShoalFood){.active = true, .x = 394, .y = 220, .z = 0};
    shoal_step(&w, 1.f/60);
    CHECK(w.food[0].eater == 1 && w.food[1].active && !w.food[1].eater && !w.meals);
    w.food[1].active = false;
    unsigned opening = 0;
    while (w.food[0].active && opening < 40) {
        shoal_step(&w, 1.f/60);
        if (w.food[0].active) CHECK(w.food[0].eater == 1 && f->gape > 0);
        ++opening;
    }
    CHECK(opening >= 6 && opening < 40 && f->gape > .95f);
    CHECK(w.meals == 1 && w.challenge_meals == 1 && !w.food[0].active);
    for (unsigned i = 0; i < 22; ++i)
        shoal_step(&w, 1.f/60);
    CHECK(f->gape == 0 && w.meals == 1);
    puts("Pellet capture, jaw opening and swallow recovery agree");
}

static void check_damage(const ShoalAssets *assets, uint16_t *reference, uint16_t *retained)
{
    Shoal world;
    ShoalDamage history = {0};
    ShoalRect dirty[SHOAL_DAMAGE_MAX];
    ShoalConfig config = {.school_size = 15, .cruise_speed = 70};
    shoal_init(&world, 42, &config);
    size_t total_area = 0;
    for (unsigned frame = 0; frame < 360; ++frame) {
        if (frame % 120 == 0)
            shoal_cycle_scene(&world);
        if (frame % 43 == 0)
            shoal_cycle_stock(&world);
        if (frame % 61 == 0)
            shoal_cycle_mode(&world);
        if (frame % 19 == 0)
            shoal_tap(&world, (frame * 17 + 140) % 1024, frame % 2 ? 170 : 522);
        for (unsigned step = 0; step <= frame % 4; ++step)
            shoal_step(&world, 1.f / 60);
        unsigned count = shoal_damage_update(&history, &world, assets, dirty);
        CHECK(count <= SHOAL_DAMAGE_MAX);
        shoal_render(&world, assets, reference, SHOAL_WIDTH, 0, 0, SHOAL_WIDTH, SHOAL_HEIGHT);
        for (unsigned i = 0; i < count; ++i) {
            ShoalRect r = dirty[i];
            CHECK(r.w > 0 && r.h > 0 && r.x >= 0 && r.y >= 0 &&
                  r.x + r.w <= SHOAL_WIDTH && r.y + r.h <= SHOAL_HEIGHT);
            shoal_render(&world, assets, retained + r.y * SHOAL_WIDTH + r.x, SHOAL_WIDTH,
                         r.x, r.y, r.w, r.h);
            total_area += r.w * r.h;
        }
        CHECK(memcmp(reference, retained, SHOAL_WIDTH * SHOAL_HEIGHT * sizeof(*reference)) == 0);
        CHECK(shoal_damage_update(&history, &world, assets, dirty) == 0);
    }
    printf("360 retained frames match; mean submitted area %.1f%% (16 fish)\n",
           100.0 * total_area / (360.0 * SHOAL_WIDTH * SHOAL_HEIGHT));
}

static void check_ecology(const ShoalAssets *assets, uint16_t *frame, uint16_t *retained)
{
    Shoal w;
    shoal_init(&w, 0x53484f41, &shoal_default_config);
    const size_t bytes = SHOAL_WIDTH * SHOAL_HEIGHT * sizeof(*frame);
    ShoalDamage history = {0};
    ShoalRect dirty[SHOAL_DAMAGE_MAX];
    unsigned seen = 0;
    float peak_brush = 0;
    bool checked_away = false;
    for (unsigned tick = 0; tick < 60*150 && w.count == 7; ++tick) {
        if (tick%180 == 0 && w.ecology.nurseries[0].stage == SHOAL_NEST_IDLE) {
            const ShoalFish *f = &w.fish[tick%360 ? 3 : 0];
            shoal_feed(&w, (int)f->x, (int)f->y);
        }
        shoal_step(&w, 1.f/60);
        seen |= 1u << w.ecology.nurseries[0].stage;
        for (int i = 0; i < 3; ++i)
            peak_brush = fmaxf(peak_brush, fabsf(w.life.brush[i]));
        if (!checked_away && w.ecology.nurseries[0].stage == SHOAL_NEST_EGGS) {
            Shoal away = w;
            shoal_cycle_scene(&away);
            for (int i = 0; i < 60*50; ++i)
                shoal_step(&away, 1.f/60);
            CHECK(away.count == 7 && away.ecology.nurseries[0].stage == SHOAL_NEST_FRY);
            shoal_cycle_scene(&away);
            shoal_cycle_scene(&away);
            CHECK(away.ecology.nurseries[away.scene].stage == SHOAL_NEST_FRY);
            checked_away = true;
        }
        if (tick%24 == 0) {
            unsigned count = shoal_damage_update(&history, &w, assets, dirty);
            for (unsigned i = 0; i < count; ++i) {
                ShoalRect r = dirty[i];
                shoal_render(&w, assets, retained + r.y * SHOAL_WIDTH + r.x,
                             SHOAL_WIDTH, r.x, r.y, r.w, r.h);
            }
            shoal_render(&w, assets, frame, SHOAL_WIDTH, 0, 0, SHOAL_WIDTH, SHOAL_HEIGHT);
            CHECK(memcmp(frame, retained, bytes) == 0);
        }
    }
    CHECK(seen == (1u << (SHOAL_NEST_FRY+1))-1 && w.count == 9 && w.ecology.sifts > 0);
    CHECK(checked_away && peak_brush > 2.f);
    CHECK(w.ecology.nurseries[0].resident_count == 2 && w.fish[7].size < .35f);
    int root_x, root_y;
    shoal_life_root(0, 0, &root_x, &root_y);
    float bend = w.life.brush[0];
    shoal_life_brush(&w.life, root_x, root_y - 32, 120, 54, .05f);
    CHECK(w.life.brush[0] == bend);
    shoal_life_brush(&w.life, root_x, root_y - 32, -22, 54, .05f);
    CHECK(w.life.brush[0] > bend);
    shoal_cycle_scene(&w);
    CHECK(w.count == 7 && w.fauna.shark_age < 0);
    shoal_cycle_mode(&w);
    shoal_step(&w, 1.f/60);
    ShoalFaunaPose turtle = w.fauna.objects[SHOAL_FAUNA_TURTLE];
    shoal_tap(&w, turtle.x + turtle.w/2, turtle.y + turtle.h/2);
    CHECK(w.fauna.dive_age == 0);
    for (unsigned i = 0; i < 3; ++i) {
        shoal_tap(&w, 850, 95);
        shoal_step(&w, .05f);
    }
    CHECK(w.fauna.shark_age >= 0);
    for (unsigned i = 0; i < 45*60; ++i)
        shoal_step(&w, 1.f/60);
    CHECK(w.fauna.shark_age < 0 && w.fauna.dive_age < 0 && w.ecology.nurseries[1].stage == SHOAL_NEST_IDLE);
    shoal_cycle_scene(&w);
    shoal_cycle_scene(&w);
    CHECK(w.count == 9);
    shoal_cycle_stock(&w);
    shoal_cycle_stock(&w);
    CHECK(w.fish[7].species == 0 && w.fish[8].species == 0);
    for (int i = 0; i < 3; ++i) shoal_cycle_stock(&w);
    CHECK(w.fish[6].albino && !w.fish[7].albino);
    shoal_render(&w, assets, frame, SHOAL_WIDTH, 0, 0, SHOAL_WIDTH, SHOAL_HEIGHT);
    w.fish[6].albino = false;
    shoal_render(&w, assets, retained, SHOAL_WIDTH, 0, 0, SHOAL_WIDTH, SHOAL_HEIGHT);
    CHECK(memcmp(frame, retained, bytes) != 0);

    // A full school cannot allocate a brood. A single sex cannot start courtship.
    ShoalConfig full = {.school_size = SHOAL_MAX_FISH - 1, .cruise_speed = 49};
    shoal_init(&w, 42, &full);
    for (unsigned i = 0; i < 60*20; ++i) {
        if (!(i%90)) shoal_feed(&w, (int)w.fish[i%180 ? 0 : 3].x, (int)w.fish[i%180 ? 0 : 3].y);
        shoal_step(&w, 1.f/60);
    }
    CHECK(w.count == SHOAL_MAX_FISH && w.ecology.nurseries[0].stage == SHOAL_NEST_IDLE);
    ShoalConfig solo = {.school_size = 1, .cruise_speed = 49};
    shoal_init(&w, 42, &solo);
    for (unsigned i = 0; i < 60*12; ++i) {
        if (!(i%120)) shoal_feed(&w, (int)w.fish[0].x, (int)w.fish[0].y);
        shoal_step(&w, 1.f/60);
    }
    CHECK(w.meals > 0 && w.ecology.nurseries[0].stage == SHOAL_NEST_IDLE);
    puts("Courtship to recruitment, habitat residency, capacity, sifting and estuary encounter passed");
}

int main(int argc, char **argv)
{
    Shoal a, b;
    shoal_init(&a, 0x53484f41, &shoal_default_config);
    shoal_init(&b, 0x53484f41, &shoal_default_config);
    shoal_feed(&a, 520, 180);
    shoal_feed(&b, 520, 180);
    for (int i = 0; i < 60 * 35; i++) {
        shoal_step(&a, 1.f / 60);
        shoal_step(&b, 1.f / 60);
        for (unsigned j = 0; j < a.count; j++) {
            CHECK(isfinite(a.fish[j].heading));
            CHECK(a.fish[j].x >= 0 && a.fish[j].x < 1024 && a.fish[j].y >= 0 && a.fish[j].y < 600);
        }
    }
    CHECK(a.meals > 0 && memcmp(&a, &b, sizeof(a)) == 0);
    printf("7 fish, deterministic feeding: %u meals in 35 seconds\n", a.meals);
    shoal_tap(&b, 50, 25);
    CHECK(b.scene == 1);
    for (int i = 0; i < SHOAL_STOCKS; i++)
        shoal_tap(&b, 150, 25);
    CHECK(b.stock == 0);
    shoal_tap(&b, 250, 25);
    shoal_tap(&b, 480, 212);
    CHECK(b.mode == 1 && b.scare_age == 0 && b.scare_x == 480);
    shoal_tap(&b, 250, 25);
    CHECK(b.mode == 2 && b.challenge_left == 45);
    for (int i = 0; i < 60 * 45; i++) {
        if (i % 100 == 0 && b.challenge_meals < 8) {
            const ShoalFish *f = &b.fish[0];
            shoal_tap(&b, (int)f->x, (int)f->y);
        }
        shoal_step(&b, 1.f / 60);
    }
    CHECK(b.challenge_meals == 8);
    ShoalLife life;
    shoal_life_init(&life, 42);
    ShoalShrimp *shrimp = &life.shrimp[0];
    int mouth_x = (int)(shrimp->x + 8 * shrimp->facing), mouth_y = (int)(shrimp->y - 5);
    CHECK(shoal_life_graze(&life, mouth_x, mouth_y));
    CHECK(!shoal_life_graze(&life, mouth_x, mouth_y));
    shoal_life_startle(&life, mouth_x, mouth_y);
    CHECK(shrimp->escape > 0);
    float before = shrimp->x;
    shoal_life_step(&life, 1.f / 60, 0, 0, 0, false);
    CHECK(shrimp->x != before);
    const size_t frame_size = SHOAL_WIDTH * SHOAL_HEIGHT * sizeof(uint16_t);
    FILE *atlas_file = fopen("assets/fish-atlas.bin", "rb");
    CHECK(atlas_file && fseek(atlas_file, 0, SEEK_END) == 0);
    size_t atlas_size = (size_t)ftell(atlas_file);
    fclose(atlas_file);
    const size_t mask_size = SHOAL_WIDTH * SHOAL_HEIGHT / 8;
    ShoalAssets assets = {
        .scenes = {{read_asset("assets/habitat.rgb565", frame_size),
                    read_asset("assets/habitat-mask.bin", mask_size)},
                   {read_asset("assets/riverbank.rgb565", frame_size),
                    read_asset("assets/riverbank-mask.bin", mask_size)},
                   {read_asset("assets/blackwater.rgb565", frame_size),
                    read_asset("assets/blackwater-mask.bin", mask_size)}},
        .atlas = read_asset("assets/fish-atlas.bin", atlas_size),
    };
    CHECK(shoal_atlas_valid(assets.atlas, atlas_size));
    CHECK(!shoal_atlas_valid(assets.atlas, atlas_size - 1));
    uint16_t *full = malloc(frame_size), *tiles = malloc(frame_size);
    CHECK(full && tiles);
    shoal_init(&a, 0x53484f41, &shoal_default_config);
    for (int i = 0; i < 104; i++)
        shoal_step(&a, 1.f / 60);
    shoal_render(&a, &assets, full, 1024, 0, 0, 1024, 600);
    for (int y = 0; y < 600; y += 20)
        for (int x = 0; x < 1024; x += 64)
            shoal_render(&a, &assets, tiles + y * 1024 + x, 1024, x, y, 64, 20);
    CHECK(memcmp(full, tiles, frame_size) == 0);
    memcpy(tiles, assets.scenes[a.scene].pixels, frame_size);
    shoal_render_overlays(&a, &assets, tiles, SHOAL_WIDTH, 0, 0, SHOAL_WIDTH, SHOAL_HEIGHT);
    CHECK(memcmp(full, tiles, frame_size) == 0);
    if (argc == 2) {
        FILE *out = fopen(argv[1], "wb");
        CHECK(out && fwrite(full, 1, frame_size, out) == frame_size);
        fclose(out);
    }
    check_lit_surfaces(full, tiles);
    check_swallow();
    check_water(&assets, full, tiles);
    check_water_input(&assets, full, tiles);
    check_damage(&assets, full, tiles);
    check_ecology(&assets, full, tiles);
    memset((void *)assets.scenes[0].mask, 255, SHOAL_WIDTH * SHOAL_HEIGHT / 8);
    for (unsigned j = 0; j < a.count; j++)
        a.fish[j].z = -60;
    shoal_render(&a, &assets, full, 1024, 0, 0, 1024, 600);
    a.count = 0;
    shoal_render(&a, &assets, tiles, 1024, 0, 0, 1024, 600);
    CHECK(memcmp(full, tiles, frame_size) == 0);
    for (int i = 0; i < SHOAL_SCENES; i++) {
        free((void *)assets.scenes[i].pixels);
        free((void *)assets.scenes[i].mask);
    }
    free(full);
    free(tiles);
    free((void *)assets.atlas);
    puts("full/480 clipped regions agree; all rear fish hidden by foreground mask");
    return 0;
}
