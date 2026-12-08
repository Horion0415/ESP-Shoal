// SPDX-License-Identifier: Apache-2.0
#include "assets.h"
#include <stdio.h>
#include <stdlib.h>

static void *host_alloc(size_t bytes, bool prefer_psram)
{
    (void)prefer_psram;
    return malloc(bytes);
}

static void host_free(void *ptr)
{
    free(ptr);
}

bool aquarium_assets_load(ShoalPack *pack)
{
    if (!shoal_pack_open(pack, ".", host_alloc, host_free, true)) {
        fprintf(stderr, "ESP-Shoal: failed to load asset pack from working directory.\n");
        return false;
    }
    if (pack->loaded_v2) {
        for (int i = 1; i < pack->habitat_count; ++i) {
            if (!shoal_pack_select_scene(pack, i)) {
                fprintf(stderr, "ESP-Shoal: unavailable habitat %s\n", pack->habitats[i].id);
                goto fail;
            }
        }
        if (!shoal_pack_select_scene(pack, 0))
            goto fail;
    }
    return true;
fail:
    shoal_pack_close(pack);
    return false;
}

void aquarium_assets_release(ShoalPack *pack)
{
    shoal_pack_close(pack);
}
