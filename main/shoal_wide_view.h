// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "shoal.h"
#include "shoal_damage.h"

enum { SHOAL_WIDE_WIDTH = 1280, SHOAL_WIDE_HEIGHT = 750, SHOAL_WIDE_TOP = 25 };

// Draw and invalidate in canvas-local pixels. Pointer input is in screen pixels.
void shoal_wide_draw(const Shoal *world, const ShoalAssets *assets, uint16_t *out, int stride,
                     ShoalRect tile);
ShoalRect shoal_wide_dirty(ShoalRect world);
bool shoal_wide_pointer(int32_t *x, int32_t *y);
