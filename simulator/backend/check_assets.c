// SPDX-License-Identifier: Apache-2.0
#include "assets.h"
#include <stdio.h>

int main(void)
{
    ShoalPack pack = {0};
    if (!aquarium_assets_load(&pack))
        return 1;
    fprintf(stderr, "ESP-Shoal assets valid: %s (%d habitats, %d species, %d stocks)\n",
            pack.loaded_v2 ? "indexed pack" : "embedded artwork",
            pack.habitat_count, pack.species_count, pack.stock_count);
    aquarium_assets_release(&pack);
    return 0;
}
