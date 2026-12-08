// SPDX-License-Identifier: Apache-2.0
#include "shoal_pack.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

enum { WIDTH = 180, HEIGHT = 128, BACKGROUND = 0x1927 };
static uint16_t plate[SHOAL_WIDTH * SHOAL_HEIGHT], pixels[WIDTH * HEIGHT];
static ShoalPack pack;

static void check_profile(Shoal *world, const ShoalAssets *assets, bool left)
{
    ShoalFish *f = &world->fish[0];
    f->heading = left ? 3.14159265f : 0.f;
    int min_tail = WIDTH, max_tail = 0, min_nose = WIDTH, max_nose = 0;
    for (int frame = 0; frame < 40; ++frame) {
        f->phase = frame * (6.28318531f / 40.f);
        shoal_render(world, assets, pixels, WIDTH, 512 - WIDTH / 2, 270 - HEIGHT / 2, WIDTH, HEIGHT);
        int tail = WIDTH, nose = -1;
        for (int y = 0; y < HEIGHT; ++y) {
            for (int x = 0; x < WIDTH; ++x) {
                if (pixels[y * WIDTH + x] == BACKGROUND) continue;
                int u = left ? WIDTH - 1 - x : x;
                if (u < tail) tail = u;
                if (u > nose) nose = u;
            }
        }
        if (nose < tail) exit(1);
        if (tail < min_tail) min_tail = tail;
        if (tail > max_tail) max_tail = tail;
        if (nose < min_nose) min_nose = nose;
        if (nose > max_nose) max_nose = nose;
    }
    if (max_tail - min_tail < 2 || max_nose - min_nose > 1) {
        fprintf(stderr, "Species %d facing %s: tail %d px, nose %d px\n", f->species,
                left ? "left" : "right", max_tail - min_tail, max_nose - min_nose);
        exit(1);
    }
}

int main(void)
{
    if (!shoal_pack_open(&pack, "assets/pack", NULL, NULL, true)) return 1;
    Shoal world;
    shoal_init(&world, 42, NULL);
    shoal_bind_assets(&world, &pack.assets);
    world.count = 1;
    world.hud_hidden = true;
    world.fish[0] = (ShoalFish){.x = 512, .y = 270, .size = 1.1f, .effort = 1.1f};
    for (size_t i = 0; i < sizeof(plate) / sizeof(*plate); ++i) plate[i] = BACKGROUND;
    for (int species = 0; species < pack.species_count; ++species) {
        world.fish[0].species = species;
        if (!shoal_pack_sync_species(&pack, &world)) return 1;
        ShoalAssets isolated = pack.assets;
        isolated.scenes[0] = (ShoalBackdrop){.pixels = plate};
        check_profile(&world, &isolated, false);
        check_profile(&world, &isolated, true);
    }
    shoal_pack_close(&pack);
    return 0;
}
