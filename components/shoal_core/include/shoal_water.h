// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "shoal.h"

#define SHOAL_WATER_PATCHES 6

// Copy the active habitat current and advance suspended matter without retaining pack pointers.
void shoal_water_bind_current(Shoal *world, const ShoalAssets *assets);
void shoal_water_step_current(Shoal *world, float dt);
void shoal_water_draw(const Shoal *world, const ShoalBackdrop *background, uint16_t *pixels,
                      int stride, int x, int y, int w, int h);
void shoal_water_footprints(const Shoal *world, ShoalFootprint out[SHOAL_WATER_PATCHES]);
void shoal_water_anim_clip_plate_rows(const ShoalBackdrop *background, int x, int w, int *y0, int *y1);
void shoal_water_invalidate(void);
