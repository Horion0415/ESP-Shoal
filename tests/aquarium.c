// SPDX-License-Identifier: Apache-2.0
// Host regression for fixed-step feeding, depth occlusion and the Canvas clip contract.
#include "shoal.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void *read_asset(const char *path, size_t size)
{
    FILE *f = fopen(path, "rb");
    assert(f);
    void *data = malloc(size);
    assert(data && fread(data, 1, size, f) == size && fgetc(f) == EOF);
    fclose(f);
    return data;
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
            assert(isfinite(a.fish[j].heading));
            assert(a.fish[j].x >= 0 && a.fish[j].x < 1024 && a.fish[j].y >= 0 && a.fish[j].y < 600);
        }
    }
    assert(a.meals > 0 && memcmp(&a, &b, sizeof(a)) == 0);
    printf("7 fish, deterministic feeding: %u meals in 35 seconds\n", a.meals);
    shoal_tap(&b, 50, 25);
    assert(b.scene == 1);
    for (int i = 0; i < SHOAL_STOCKS; i++)
        shoal_tap(&b, 150, 25);
    assert(b.stock == 0);
    shoal_tap(&b, 250, 25);
    shoal_tap(&b, 480, 212);
    assert(b.mode == 1 && b.scare_age == 0 && b.scare_x == 480);
    shoal_tap(&b, 250, 25);
    assert(b.mode == 2 && b.challenge_left == 45);
    for (int i = 0; i < 60 * 45; i++) {
        if (i % 100 == 0 && b.challenge_meals < 8) {
            const ShoalFish *f = &b.fish[0];
            shoal_tap(&b, (int)f->x, (int)f->y);
        }
        shoal_step(&b, 1.f / 60);
    }
    assert(b.challenge_meals == 8);
    const size_t frame_size = SHOAL_WIDTH * SHOAL_HEIGHT * sizeof(uint16_t);
    FILE *atlas_file = fopen("assets/fish-atlas.bin", "rb");
    assert(atlas_file && fseek(atlas_file, 0, SEEK_END) == 0);
    size_t atlas_size = (size_t)ftell(atlas_file);
    fclose(atlas_file);
    ShoalAssets assets = {
        .background = read_asset("assets/habitat.rgb565", frame_size),
        .mask = read_asset("assets/habitat-mask.bin", SHOAL_WIDTH * SHOAL_HEIGHT / 8),
        .atlas = read_asset("assets/fish-atlas.bin", atlas_size),
        .other_background = {read_asset("assets/riverbank.rgb565", frame_size),
                             read_asset("assets/blackwater.rgb565", frame_size)},
        .other_mask = {read_asset("assets/riverbank-mask.bin", SHOAL_WIDTH * SHOAL_HEIGHT / 8),
                       read_asset("assets/blackwater-mask.bin", SHOAL_WIDTH * SHOAL_HEIGHT / 8)}};
    assert(shoal_atlas_valid(assets.atlas, atlas_size));
    assert(!shoal_atlas_valid(assets.atlas, atlas_size - 1));
    uint16_t *full = malloc(frame_size), *tiles = malloc(frame_size);
    assert(full && tiles);
    shoal_init(&a, 0x53484f41, &shoal_default_config);
    for (int i = 0; i < 104; i++)
        shoal_step(&a, 1.f / 60);
    shoal_render(&a, &assets, full, 1024, 0, 0, 1024, 600);
    for (int y = 0; y < 600; y += 20)
        for (int x = 0; x < 1024; x += 64)
            shoal_render(&a, &assets, tiles + y * 1024 + x, 1024, x, y, 64, 20);
    assert(memcmp(full, tiles, frame_size) == 0);
    if (argc == 2) {
        FILE *out = fopen(argv[1], "wb");
        assert(out && fwrite(full, 1, frame_size, out) == frame_size);
        fclose(out);
    }
    memset((void *)assets.mask, 255, SHOAL_WIDTH * SHOAL_HEIGHT / 8);
    for (unsigned j = 0; j < a.count; j++)
        a.fish[j].z = -60;
    shoal_render(&a, &assets, full, 1024, 0, 0, 1024, 600);
    a.count = 0;
    shoal_render(&a, &assets, tiles, 1024, 0, 0, 1024, 600);
    assert(memcmp(full, tiles, frame_size) == 0);
    for (int i = 0; i < 2; i++) {
        free((void *)assets.other_background[i]);
        free((void *)assets.other_mask[i]);
    }
    free(full);
    free(tiles);
    free((void *)assets.atlas);
    free((void *)assets.mask);
    free((void *)assets.background);
    puts("full/480 clipped regions agree; all rear fish hidden by foreground mask");
    return 0;
}
