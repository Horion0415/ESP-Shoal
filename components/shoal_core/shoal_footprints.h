// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "shoal_damage.h"

// Asset owners can recycle buffer addresses on a rebind.
void shoal_render_invalidate_assets(void);

void shoal_frame_footprints(const Shoal *world, const ShoalAssets *assets,
                            ShoalFootprint objects[SHOAL_DAMAGE_OBJECTS]);
