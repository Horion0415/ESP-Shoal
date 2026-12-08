// SPDX-License-Identifier: Apache-2.0
#include "assets.h"
#include <stdio.h>
#include <stdlib.h>

// The launcher selects the packed asset directory.
static void *read_asset(const char *name, size_t expected_size, size_t *out_size)
{
    FILE *file = fopen(name, "rb");
    uint8_t *data = NULL;
    if (file && fseek(file, 0, SEEK_END) == 0) {
        long bytes = ftell(file);
        // The largest supported atlas has a full RGBA-indexed crop for every pose.
        const size_t frames = SHOAL_SPECIES * SHOAL_ANGLES * SHOAL_PHASES;
        const size_t max_atlas = 12 + 512 * SHOAL_SPECIES + 4 * (frames + 1)
                               + frames * (13 + SHOAL_ATLAS_W * SHOAL_ATLAS_H * 3 / 2);
        if (bytes > 0 && (expected_size ? (size_t)bytes == expected_size : (size_t)bytes <= max_atlas) &&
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

void aquarium_assets_release(ShoalAssets *assets)
{
    for (int i = 0; i < SHOAL_SCENES; ++i) {
        free((void *)assets->scenes[i].pixels);
        free((void *)assets->scenes[i].mask);
    }
    free((void *)assets->atlas);
    *assets = (ShoalAssets){0};
}

bool aquarium_assets_load(ShoalAssets *assets)
{
    const size_t background_bytes = SHOAL_WIDTH * SHOAL_HEIGHT * sizeof(uint16_t);
    const size_t mask_bytes = SHOAL_WIDTH * SHOAL_HEIGHT / 8;
    size_t atlas_bytes = 0;
    const char *const backgrounds[] = {"habitat.rgb565", "riverbank.rgb565", "blackwater.rgb565"};
    const char *const masks[] = {"habitat-mask.bin", "riverbank-mask.bin", "blackwater-mask.bin"};
    for (int i = 0; i < SHOAL_SCENES; ++i) {
        assets->scenes[i].pixels = read_asset(backgrounds[i], background_bytes, NULL);
        assets->scenes[i].mask = read_asset(masks[i], mask_bytes, NULL);
        if (!assets->scenes[i].pixels || !assets->scenes[i].mask) {
            aquarium_assets_release(assets);
            return false;
        }
    }
    assets->atlas = read_asset("fish-atlas.bin", 0, &atlas_bytes);
    if (!shoal_atlas_valid(assets->atlas, atlas_bytes)) {
        fprintf(stderr, "ESP-Shoal: invalid fish-atlas.bin (%zu bytes). Rebuild with tools/pack_fish.py.\n", atlas_bytes);
        aquarium_assets_release(assets);
        return false;
    }

    return true;
}
