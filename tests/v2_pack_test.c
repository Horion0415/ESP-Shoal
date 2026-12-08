// SPDX-License-Identifier: Apache-2.0
// SD asset formats, active-only memory, camera/lighting, and persistent state.
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "shoal.h"
#include "shoal_damage.h"
#include "shoal_pack.h"
#include "shoal_water.h"
#include "../components/shoal_core/shoal_catalog.h"
#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#define make_directory(path) _mkdir(path)
#define remove_directory _rmdir
#else
#include <sys/stat.h>
#include <unistd.h>
#define make_directory(path) mkdir(path, 0700)
#define remove_directory rmdir
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            fprintf(stderr, "%s:%d: CHECK FAILED: %s\n", __FILE__, __LINE__, #cond);               \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)

static int live_allocations, fail_plates;
static size_t unavailable_size;

static void *counted_alloc(size_t size, bool psram)
{
    (void)psram;
    if (size == unavailable_size) return NULL;
    if (size == SHOAL_WIDTH * SHOAL_HEIGHT * sizeof(uint16_t) && fail_plates > 0) {
        --fail_plates;
        return NULL;
    }
    void *p = malloc(size);
    if (p) ++live_allocations;
    return p;
}

static void counted_free(void *p)
{
    if (p) --live_allocations;
    free(p);
}

static void set32(uint8_t *p, uint32_t n)
{
    for (int i = 0; i < 4; ++i) p[i] = (uint8_t)(n >> (8 * i));
}

static void check_formats(const ShoalPack *pack)
{
    // Two identical magenta frames with the palette at an odd byte offset.
    uint8_t shan[551] = {0};
    memcpy(shan, "SHAN", 4);
    shan[4] = 1; shan[5] = 3;
    set32(shan + 8, sizeof(shan));
    shan[16] = 100; shan[18] = 100; shan[20] = 1; shan[22] = 1; shan[24] = 2;
    set32(shan + 28, 37);
    set32(shan + 32, 549);
    shan[39] = 0x1f; shan[40] = 0xf8; shan[549] = shan[550] = 1;
    ShoalBackdrop bg = {0};
    CHECK(shoal_pack_parse_shan(shan, sizeof(shan), &bg.anim));
    Shoal day = {.light_mode = SHOAL_LIGHT_DAY};
    uint16_t pixel = 0;
    shoal_water_draw(&day, &bg, &pixel, 1, 100, 100, 1, 1);
    CHECK(pixel == 0xf81f);
    set32(shan + 32, sizeof(shan) - 1);
    CHECK(!shoal_pack_parse_shan(shan, sizeof(shan), NULL));

    // A far-right opaque pixel on a 1408-wide layer must occupy column 18.
    enum { STREAM = 16 + (SHOAL_HEIGHT + 1) * 4 };
    uint8_t shly[STREAM + 6] = {0};
    memcpy(shly, "SHLY", 4);
    shly[4] = 0x80; shly[5] = 5; shly[6] = 0x58; shly[7] = 2;
    set32(shly + 12, 6);
    for (int y = 1; y <= SHOAL_HEIGHT; ++y) set32(shly + 16 + 4*y, 6);
    shly[STREAM] = 0xb0; shly[STREAM+1] = 4;
    shly[STREAM+2] = 1; shly[STREAM+3] = 0x80;
    ShoalLayer layer;
    CHECK(shoal_pack_parse_shly(shly, sizeof(shly), &layer));
    CHECK(layer.tile_mask[18 / 8] & (1u << (18 % 8)));
    shly[STREAM+2] = 2;
    CHECK(!shoal_pack_parse_shly(shly, sizeof(shly), NULL));

    const ShoalSpeciesAsset *fish = &pack->assets.species[0];
    uint8_t *copy = malloc(fish->blob_size);
    CHECK(copy && fish->loaded);
    memcpy(copy, fish->blob, fish->blob_size);
    CHECK(shoal_pack_parse_shl5(copy, fish->blob_size, NULL));
    copy[52] = (uint8_t)fish->tile_w;
    CHECK(!shoal_pack_parse_shl5(copy, fish->blob_size, NULL));
    free(copy);
}

static void check_active_scene_failure(ShoalPack *pack)
{
    fail_plates = 1;
    CHECK(!shoal_pack_select_scene(pack, 1));
    CHECK(pack->active_scene == 0 && pack->assets.scenes[0].pixels && !pack->assets.scenes[1].pixels);
    fail_plates = 2;
    CHECK(!shoal_pack_select_scene(pack, 1));
    CHECK(pack->active_scene == -1 && !pack->assets.scenes[0].pixels && !pack->assets.scenes[1].pixels);
    CHECK(shoal_pack_select_scene(pack, 0));
    shoal_catalog_reset_runtime();
    shoal_pack_activate_catalog(pack);
    CHECK(strcmp(shoal_stock_info(0)->name, pack->stocks[0].name) == 0);
    CHECK(strcmp(shoal_species_info(0)->id, pack->assets.species[0].id) == 0);
}

static void check_required_allocations(ShoalPack *pack)
{
    int baseline = live_allocations;
    size_t sizes[] = {pack->assets.scenes[0].anim.blob_size, pack->assets.species[0].blob_size};
    for (int i = 0; i < 2; ++i) {
        // A present clip or resident species with no memory must fail cleanly in either cache mode.
        unavailable_size = sizes[i];
        CHECK(unavailable_size > 0);
        for (int cache_all = 0; cache_all <= 1; ++cache_all) {
            ShoalPack candidate;
            CHECK(!shoal_pack_open(&candidate, "assets/v2", counted_alloc, counted_free, cache_all != 0));
            CHECK(live_allocations == baseline);
        }
        unavailable_size = 0;
    }
    shoal_pack_activate_catalog(pack);
}

static void check_save(const ShoalPack *pack, Shoal *world, const ShoalConfig *cfg)
{
    // Only the save root belongs to this fixture. Asset descriptors stay at their original address.
    ShoalPack save_pack = {0};
#ifdef _WIN32
    char temp[MAX_PATH];
    CHECK(GetTempPathA(MAX_PATH, temp));
    char dir[MAX_PATH];
    CHECK(GetTempFileNameA(temp, "shl", 0, dir));
    CHECK(DeleteFileA(dir) && make_directory(dir) == 0);
#else
    char dir[] = "/tmp/esp-shoal-save-XXXXXX";
    CHECK(mkdtemp(dir));
#endif
    CHECK(strlen(dir) < sizeof(save_pack.root_dir));
    strcpy(save_pack.root_dir, dir);
    char path[256], backup[256], staged[256];
    snprintf(path, sizeof(path), "%s/aquarium.sav", dir);
    snprintf(backup, sizeof(backup), "%s/aquarium.bak", dir);
    snprintf(staged, sizeof(staged), "%s/aquarium.tmp", dir);
    world->meals = 42;
    world->food_kind = SHOAL_FOOD_LIVE;
    // A custom clownfish outside its stock slot still needs its own anemone home.
    CHECK(shoal_spawn_fish(world, CLOWNFISH));
    CHECK(shoal_pack_save_state(&save_pack, world));
    CHECK(make_directory(staged) == 0);
    world->meals = 84;
    CHECK(!shoal_pack_save_state(&save_pack, world));
    Shoal restored;
    shoal_init(&restored, 1, cfg);
    shoal_bind_assets(&restored, &pack->assets);
    CHECK(shoal_pack_load_state(&save_pack, &restored));
    CHECK(restored.scene == 3 && restored.meals == 42 && restored.food_kind == SHOAL_FOOD_LIVE);
    CHECK(restored.count == world->count);
    for (unsigned i = 0; i < world->count; ++i) {
        CHECK(restored.fish[i].species == world->fish[i].species);
        CHECK(restored.fish[i].size == world->fish[i].size);
        if (world->fish[i].species == CLOWNFISH) {
            CHECK(restored.fish[i].home_x == world->fish[i].home_x);
            CHECK(restored.fish[i].home_y == world->fish[i].home_y);
        }
    }
    CHECK(remove_directory(staged) == 0);
    CHECK(shoal_pack_save_state(&save_pack, world));
    CHECK(shoal_pack_load_state(&save_pack, &restored) && restored.meals == 84);
    CHECK(rename(path, backup) == 0);
    restored.meals = 0;
    CHECK(shoal_pack_load_state(&save_pack, &restored) && restored.meals == 84);
    CHECK(remove(backup) == 0 && remove_directory(dir) == 0);
}

static void save_raw(const char *path, const uint16_t *pixels)
{
    FILE *f = fopen(path, "wb");
    CHECK(f);
    CHECK(fwrite(pixels, sizeof(uint16_t), SHOAL_WIDTH * SHOAL_HEIGHT, f) ==
          SHOAL_WIDTH * SHOAL_HEIGHT);
    fclose(f);
}

static void verify_clip_exact(const Shoal *w, const ShoalAssets *a, uint16_t *full, uint16_t *tiles)
{
    const size_t bytes = SHOAL_WIDTH * SHOAL_HEIGHT * sizeof(uint16_t);
    shoal_render(w, a, full, SHOAL_WIDTH, 0, 0, SHOAL_WIDTH, SHOAL_HEIGHT);
    for (int y = 0; y < SHOAL_HEIGHT; y += 20)
        for (int x = 0; x < SHOAL_WIDTH; x += 64)
            shoal_render(w, a, tiles + y * SHOAL_WIDTH + x, SHOAL_WIDTH, x, y, 64, 20);
    CHECK(memcmp(full, tiles, bytes) == 0);
}

int main(int argc, char **argv)
{
    const size_t frame_bytes = SHOAL_WIDTH * SHOAL_HEIGHT * sizeof(uint16_t);
    uint16_t *full = malloc(frame_bytes);
    uint16_t *tiles = malloc(frame_bytes);
    CHECK(full && tiles);

    // 1. Test on-demand PSRAM budget mode (S31 mode: cache_all = false)
    ShoalPack pack;
    CHECK(shoal_pack_open(&pack, "assets/v2", counted_alloc, counted_free, false));
    check_active_scene_failure(&pack);
    check_formats(&pack);
    check_required_allocations(&pack);
    CHECK(pack.loaded_v2 && pack.habitat_count == 4 && pack.species_count == 18 &&
          pack.stock_count == 14);

    Shoal world;
    ShoalConfig cfg = {.school_size = 9, .cruise_speed = 48.f};
    shoal_init(&world, 0x53484f41u, &cfg);
    shoal_bind_assets(&world, &pack.assets);

    // Select WOOD SHOWCASE stock (Discus, Angelfish, Betta, Neon, Rasbora, Cherry, Pleco!)
    shoal_set_scene(&world, 0);
    shoal_set_stock(&world, 1);
    CHECK(shoal_pack_select_scene(&pack, world.scene));
    shoal_bind_assets(&world, &pack.assets);
    CHECK(shoal_pack_sync_species(&pack, &world));

    for (int i = 0; i < 150; ++i)
        shoal_step(&world, 1.f / 60.f);
    verify_clip_exact(&world, &pack.assets, full, tiles);
    if (argc >= 2)
        save_raw(argv[1], full);

    // Switch to CORAL REEF (scene 3) -> auto-selects marine REEF stock + Stingray visitor!
    shoal_set_scene(&world, 3);
    CHECK(shoal_pack_select_scene(&pack, world.scene));
    shoal_bind_assets(&world, &pack.assets);
    CHECK(shoal_pack_sync_species(&pack, &world));
    // Verify unused habitat was evicted in cache_all=false mode and soft depth + SHAN cinemagraph loaded!
    CHECK(pack.assets.scenes[0].pixels == NULL && pack.assets.scenes[3].pixels != NULL);
    CHECK(pack.assets.scenes[3].depth_map != NULL && pack.assets.scenes[3].anim.blob != NULL);
    CHECK(!world.anim_meta[0].patch_count && world.anim_meta[3].patch_count);
    // Summon the Blue-Spotted Ribbontail Stingray!
    CHECK(shoal_fauna_call(&world.fauna, 3));
    for (int i = 0; i < 240; ++i)
        shoal_step(&world, 1.f / 60.f);
    verify_clip_exact(&world, &pack.assets, full, tiles);
    if (argc >= 3)
        save_raw(argv[2], full);

    // Verify circadian NIGHT lighting (luminous Moon Jellyfish + graded reef plate!)
    world.light_mode = SHOAL_LIGHT_NIGHT;
    for (int y = 25; y <= SHOAL_HEIGHT; y += 25) {
        CHECK(shoal_pack_select_scene(&pack, world.scene));
        CHECK(shoal_pack_update_lighting(&pack, &world, 25) == (y == SHOAL_HEIGHT));
        CHECK(pack.lit_row_cursor == y);
    }
    shoal_optics_grade_plate_rows(pack.assets.scenes[3].pixels, full, 0, SHOAL_HEIGHT, &pack.lit_state);
    CHECK(memcmp(full, pack.lit_buffer, frame_bytes) == 0);
    CHECK(pack.assets.scenes[3].lit_pixels != NULL);
    verify_clip_exact(&world, &pack.assets, full, tiles);
    if (argc >= 4)
        save_raw(argv[3], full);

    // Test retained dirty-rect rendering across 90 frames in Reef + Day/Dusk + 4 food types + lure
    world.light_mode = SHOAL_LIGHT_DAY;
    shoal_pack_update_lighting(&pack, &world, 0);
    ShoalDamage dmg = {0};
    ShoalRect dirty[SHOAL_DAMAGE_MAX];
    for (int f = 0; f < 90; ++f) {
        if (f == 15) shoal_feed_kind(&world, 512, 60, SHOAL_FOOD_FLAKE);
        if (f == 30) shoal_feed_kind(&world, 512, 120, SHOAL_FOOD_WAFER);
        if (f == 45) shoal_feed_kind(&world, 512, 160, SHOAL_FOOD_LIVE);
        if (f == 60) shoal_pointer_lure(&world, 520, 260, true);
        if (f == 75) shoal_pointer_lure(&world, 520, 260, false);
        shoal_step(&world, 1.f / 60.f);
        unsigned n = shoal_damage_update(&dmg, &world, &pack.assets, dirty);
        CHECK(n <= SHOAL_DAMAGE_MAX);
        shoal_render(&world, &pack.assets, full, SHOAL_WIDTH, 0, 0, SHOAL_WIDTH, SHOAL_HEIGHT);
        for (unsigned k = 0; k < n; ++k) {
            ShoalRect r = dirty[k];
            shoal_render(&world, &pack.assets, tiles + r.y * SHOAL_WIDTH + r.x,
                         SHOAL_WIDTH, r.x, r.y, r.w, r.h);
        }
        CHECK(memcmp(full, tiles, frame_bytes) == 0);
    }

    world.cam_x = .03124f;
    shoal_damage_update(&dmg, &world, &pack.assets, dirty);
    world.cam_x = .03126f;
    CHECK(shoal_damage_update(&dmg, &world, &pack.assets, dirty) == 1);
    CHECK(dirty[0].w == SHOAL_WIDTH && dirty[0].h == SHOAL_HEIGHT);
    world.cam_x = world.cam_y = 1.f;
    ShoalFish tracked = {.x = 512.f, .y = 300.f, .z = 100.f};
    int sx, sy;
    shoal_fish_screen_position(&world, &tracked, &sx, &sy);
    CHECK(sx == 469 && sy == 308);
    check_save(&pack, &world, &cfg);
    shoal_pack_close(&pack);
    CHECK(live_allocations == 0);
    free(full);
    free(tiles);
    puts("ESP-Shoal v2 pack (4 habitats, 18 SHL5 species, Reef biome, soft depth, circadian, save/load) passed!");
    return 0;
}
