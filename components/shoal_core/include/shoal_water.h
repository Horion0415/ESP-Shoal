// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "shoal.h"

#define SHOAL_WATER_PATCHES 6

void shoal_water_draw(const Shoal *world, const ShoalBackdrop *background, uint16_t *pixels,
                      int stride, int x, int y, int w, int h);
void shoal_water_footprints(const Shoal *world, ShoalFootprint out[SHOAL_WATER_PATCHES]);
