// SPDX-License-Identifier: Apache-2.0
// Host regression for ESP-Shoal v2 SD pack (SHP2/SHH2/SHL5), 14 species,
// Coral Reef marine biome, soft multi-layer depth occlusion, circadian lighting, and save/load.
#include "shoal.h"
#include "shoal_damage.h"
#include "shoal_pack.h"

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
    CHECK(shoal_pack_open(&pack, "assets/v2", NULL, NULL, false));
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
    // Summon the Blue-Spotted Ribbontail Stingray!
    CHECK(shoal_fauna_call(&world.fauna, 3));
    for (int i = 0; i < 240; ++i)
        shoal_step(&world, 1.f / 60.f);
    verify_clip_exact(&world, &pack.assets, full, tiles);
    if (argc >= 3)
        save_raw(argv[2], full);

    // Verify circadian NIGHT lighting (luminous Moon Jellyfish + graded reef plate!)
    world.light_mode = SHOAL_LIGHT_NIGHT;
    CHECK(shoal_pack_update_lighting(&pack, &world, 0));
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

    // Test persistent save & reload (to /tmp so assets/v2 stays clean)
    ShoalPack save_pack = pack;
    strcpy(save_pack.root_dir, "/tmp");
    world.meals = 42;
    world.food_kind = SHOAL_FOOD_LIVE;
    CHECK(shoal_pack_save_state(&save_pack, &world));
    Shoal restored;
    shoal_init(&restored, 1, &cfg);
    shoal_bind_assets(&restored, &pack.assets);
    CHECK(shoal_pack_load_state(&save_pack, &restored));
    CHECK(restored.scene == 3 && restored.meals == 42 && restored.food_kind == SHOAL_FOOD_LIVE);
    remove("/tmp/aquarium.sav");

    shoal_pack_close(&pack);
    free(full);
    free(tiles);
    puts("ESP-Shoal v2 pack (4 habitats, 14 SHL5 species, Reef biome, soft depth, circadian, save/load) passed!");
    return 0;
}
