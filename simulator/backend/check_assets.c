// SPDX-License-Identifier: Apache-2.0
#include "assets.h"

int main(void)
{
    ShoalAssets assets = {0};
    if (!aquarium_assets_load(&assets))
        return 1;
    aquarium_assets_release(&assets);
    return 0;
}
