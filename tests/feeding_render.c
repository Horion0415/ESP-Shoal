// SPDX-License-Identifier: Apache-2.0
#include "shoal.h"
#include "shoal_damage.h"
#include "shoal_optics.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { X = 398, Y = 177, W = 164, H = 108 };
#define CHECK(test)                                                                                  \
    do {                                                                                             \
        if (!(test)) {                                                                               \
            fprintf(stderr, "%d: %s\n", __LINE__, #test);                                            \
            exit(1);                                                                                 \
        }                                                                                            \
    } while (0)

static void draw(const Shoal *world, const ShoalAssets *assets, uint16_t *pixels)
{
    shoal_render(world, assets, pixels, W, X, Y, W, H);
}

static unsigned offset(const uint8_t *p)
{
    return p[0] | (unsigned)p[1] << 8 | (unsigned)p[2] << 16 | (unsigned)p[3] << 24;
}

// Reconstruct the published SHL3 layout from the same palette and texture bytes.
static uint8_t *check_formats(uint8_t *current, size_t size)
{
    enum {
        DIRECTORY = 12 + 512 * SHOAL_SPECIES,
        FRAMES = SHOAL_SPECIES * SHOAL_ANGLES * SHOAL_PHASES
    };
    CHECK(memcmp(current, "SHL4", 4) == 0 && current[9] == 9);
    uint8_t *first = current + offset(current + DIRECTORY);
    uint8_t original = first[4];
    first[4] = (uint8_t)(2 * (first[1] + first[3]));
    CHECK(!shoal_atlas_valid(current, size));
    first[4] = original;
    current[9] = 8;
    CHECK(!shoal_atlas_valid(current, size));
    current[9] = 9;
    CHECK(!shoal_atlas_valid(current, size - 1));
    size_t length = size - 9 * FRAMES;
    uint8_t *legacy = malloc(length);
    CHECK(legacy);
    unsigned header = offset(current + DIRECTORY), pos = header;
    memcpy(legacy, current, header);
    legacy[3] = '3';
    legacy[9] = 0;
    for (int i = 0; i <= FRAMES; ++i) {
        uint8_t *entry = legacy + DIRECTORY + 4 * i;
        for (int k = 0; k < 4; ++k)
            entry[k] = (uint8_t)(pos >> (8 * k));
        if (i == FRAMES)
            break;
        unsigned begin = offset(current + DIRECTORY + 4 * i),
                 end = offset(current + DIRECTORY + 4 * i + 4);
        memcpy(legacy + pos, current + begin, 4);
        memcpy(legacy + pos + 4, current + begin + 13, end - begin - 13);
        pos += end - begin - 9;
    }
    CHECK(pos == length && shoal_atlas_valid(legacy, length));
    return legacy;
}

static void check_scale_lighting(void)
{
    const uint16_t markings[] = {0x2104, 0xeaca}; // Dark stripe and warm scales.
    const uint8_t bounce[] = {35, 118, 98};
    const ShoalWaterOptics *water = shoal_optics_preset(0);
    ShoalLightingState day = shoal_optics_lighting(water, SHOAL_LIGHT_DAY, .25f);
    ShoalLightingState night = shoal_optics_lighting(water, SHOAL_LIGHT_NIGHT, .25f);
    uint16_t near[2], far[2], moonlit[2];
    shoal_optics_bake_fish_palette(markings, near, 2, water, &day, bounce, 100, 280, false);
    shoal_optics_bake_fish_palette(markings, far, 2, water, &day, bounce, -100, 280, false);
    shoal_optics_bake_fish_palette(markings, moonlit, 2, water, &night, bounce, 100, 280, false);

    int source_red_span = (markings[1] >> 11) - (markings[0] >> 11);
    int far_red_span = (far[1] >> 11) - (far[0] >> 11);
    CHECK(2 * far_red_span >= source_red_span);
    CHECK((near[1] >> 11) > (far[1] >> 11));
    CHECK((near[1] >> 11) > (moonlit[1] >> 11));
}

static void check_shell_lighting(void)
{
    const uint16_t markings[] = {0x2104, 0x8b65}; // Dark band and amber shell.
    const uint8_t wood[] = {28, 52, 30}, sand[] = {180, 177, 155};
    const ShoalWaterOptics *water = shoal_optics_preset(0);
    ShoalLightingState day = shoal_optics_lighting(water, SHOAL_LIGHT_DAY, 0);
    uint16_t shaded[2], sunlit[2];
    shoal_optics_bake_palette(markings, shaded, 2, water, &day, wood, 40, 490, false);
    shoal_optics_bake_palette(markings, sunlit, 2, water, &day, sand, 40, 490, false);

    // Keep the dark band in silhouette over sand and the markings distinct over wood.
    CHECK((sunlit[0] >> 11) <= (shaded[0] >> 11) + 2);
    CHECK(2 * ((shaded[1] >> 11) - (shaded[0] >> 11)) >= (markings[1] >> 11) - (markings[0] >> 11));
}

int main(void)
{
    check_scale_lighting();
    check_shell_lighting();
    FILE *file = fopen("assets/fish-atlas.bin", "rb");
    CHECK(file && fseek(file, 0, SEEK_END) == 0);
    long length = ftell(file);
    CHECK(length > 0 && fseek(file, 0, SEEK_SET) == 0);
    uint8_t *atlas = malloc((size_t)length);
    CHECK(atlas && fread(atlas, 1, (size_t)length, file) == (size_t)length);
    fclose(file);
    CHECK(shoal_atlas_valid(atlas, (size_t)length));
    uint16_t *plate = calloc(SHOAL_WIDTH * SHOAL_HEIGHT, sizeof(*plate));
    uint8_t *mask = calloc(SHOAL_WIDTH * SHOAL_HEIGHT / 8, 1);
    CHECK(plate && mask);
    ShoalAssets assets = {.scenes = {{plate, mask}, {plate, mask}, {plate, mask}}, .atlas = atlas};
    static uint16_t closed[W * H], opened[W * H], tiles[W * H];
    Shoal world;
    shoal_init(&world, 42, &shoal_default_config);
    world.count = 1;
    ShoalFish *fish = &world.fish[0];
    fish->x = 480;
    fish->y = 230;
    fish->size = 1;
    fish->z = 0;
    fish->lift = 0;

    uint8_t *legacy = check_formats(atlas, (size_t)length);
    fish->heading = 0;
    fish->phase = 0;
    fish->gape = 0.7f;
    draw(&world, &assets, closed);
    assets.atlas = legacy;
    draw(&world, &assets, opened);
    CHECK(memcmp(closed, opened, sizeof(closed)) == 0);
    assets.atlas = atlas;
    free(legacy);

    unsigned visible = 0;
    for (int species = 0; species < SHOAL_SPECIES; ++species) {
        fish->species = species;
        for (int angle = 0; angle < SHOAL_ANGLES; ++angle) {
            for (int phase = 0; phase < SHOAL_PHASES; ++phase) {
                float yaw = (angle - 5) * 3.14159265f / 10;
                fish->heading = (phase & 1) ? copysignf(3.14159265f, yaw == 0 ? 1 : yaw) - yaw : yaw;
                fish->phase = phase * (6.2831853f / SHOAL_PHASES);
                fish->albino = species == 1 && (phase & 2);
                world.scene = phase % SHOAL_SCENES;
                fish->gape = 0;
                draw(&world, &assets, closed);
                fish->gape = 1;
                draw(&world, &assets, opened);
                int changed = 0, xmin = W, xmax = 0, ymin = H, ymax = 0;
                for (int i = 0; i < W * H; ++i) {
                    if (opened[i] == closed[i])
                        continue;
                    int x = i % W, y = i / W;
                    if (x < xmin)
                        xmin = x;
                    if (x > xmax)
                        xmax = x;
                    if (y < ymin)
                        ymin = y;
                    if (y > ymax)
                        ymax = y;
                    changed++;
                }
                if (angle < 3)
                    CHECK(changed == 0);
                else {
                    CHECK(changed > 0 && xmax - xmin <= 9 && ymax - ymin <= 12);
                    visible++;
                }
            }
        }
    }
    // Sample intermediate positions at crop boundaries; compare the same world in narrow strips.
    for (int k = 0; k < 48; ++k) {
        fish->species = k % SHOAL_SPECIES;
        fish->size = .43f + (k % 8) * .12f;
        fish->lift = .68f * sinf(k * .9f);
        fish->heading = 3.14f * sinf(k * .37f);
        fish->phase = fmodf(k * .73f, 6.2831853f);
        fish->gape = (k % 9) / 8.f;
        draw(&world, &assets, opened);
        for (int iy = 0; iy < H; iy += 9)
            for (int ix = 0; ix < W; ix += 4)
                shoal_render(&world, &assets, tiles + iy * W + ix, W, X + ix, Y + iy, 4, 9);
        CHECK(memcmp(tiles, opened, sizeof(opened)) == 0);
    }
    // No simulation step: a jaw change alone must invalidate the retained image.
    fish->species = 1;
    fish->albino = true;
    fish->size = .43f;
    fish->lift = .52f;
    fish->heading = .72f;
    fish->gape = 0;
    ShoalDamage history = {0};
    ShoalRect dirty[SHOAL_DAMAGE_MAX];
    CHECK(shoal_damage_update(&history, &world, &assets, dirty) == 1);
    draw(&world, &assets, closed);
    fish->gape = 1;
    CHECK(shoal_damage_update(&history, &world, &assets, dirty) > 0);
    CHECK(shoal_damage_update(&history, &world, &assets, dirty) == 0);
    draw(&world, &assets, opened);
    CHECK(memcmp(closed, opened, sizeof(opened)) != 0);
    for (int iy = 0; iy < H; iy += 9) {
        for (int ix = 0; ix < W; ix += 4)
            shoal_render(&world, &assets, tiles + iy * W + ix, W, X + ix, Y + iy, 4, 9);
    }
    CHECK(memcmp(tiles, opened, sizeof(opened)) == 0);
    memset(mask, 255, SHOAL_WIDTH * SHOAL_HEIGHT / 8);
    fish->z = -70;
    draw(&world, &assets, opened);
    world.count = 0;
    draw(&world, &assets, closed);
    CHECK(memcmp(opened, closed, sizeof(opened)) == 0);
    printf("%u visible feeding poses; departing faces, retained damage, young fish, crop and "
           "occlusion passed\n",
           visible);
    free(mask);
    free(plate);
    free(atlas);
}
