// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "shoal_water.h"

typedef struct { int16_t x, y, w, h; } ShoalRect;
enum {
    SHOAL_DAMAGE_MAX = 16,
    SHOAL_WATER_SLOT = SHOAL_MAX_FISH + SHOAL_MAX_FOOD + SHOAL_LIFE_OBJECTS + SHOAL_MOTES,
    SHOAL_RIPPLE_SLOT = SHOAL_WATER_SLOT + SHOAL_WATER_PATCHES,
    SHOAL_CONTROLS_SLOT,
    SHOAL_SCORE_SLOT,
    SHOAL_FAUNA_SLOT,
    SHOAL_ECO_SLOT = SHOAL_FAUNA_SLOT + SHOAL_FAUNA_OBJECTS,
    SHOAL_DAMAGE_OBJECTS = SHOAL_ECO_SLOT + SHOAL_ECO_OBJECTS
};
typedef struct {
    ShoalFootprint previous[SHOAL_DAMAGE_OBJECTS];
    double time;
    int scene, stock;
    bool initialized;
} ShoalDamage;

// Zero-initialize the tracker. Call once per presented state on a retained display.
unsigned shoal_damage_update(ShoalDamage *history, const Shoal *world, const ShoalAssets *assets,
                             ShoalRect out[SHOAL_DAMAGE_MAX]);
