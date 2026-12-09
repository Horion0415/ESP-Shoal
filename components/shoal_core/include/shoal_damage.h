// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "shoal_water.h"

typedef struct { int16_t x, y, w, h; } ShoalRect;
enum {
    SHOAL_DAMAGE_MAX = 32,
    SHOAL_SHADOW_SLOT = SHOAL_MAX_FISH,
    SHOAL_FOOD_SLOT = SHOAL_SHADOW_SLOT + SHOAL_MAX_FISH,
    SHOAL_BUBBLE_SLOT = SHOAL_FOOD_SLOT + SHOAL_MAX_FOOD,
    SHOAL_LIFE_SLOT = SHOAL_BUBBLE_SLOT + SHOAL_MAX_BUBBLES,
    SHOAL_MOTE_SLOT = SHOAL_LIFE_SLOT + SHOAL_LIFE_OBJECTS,
    SHOAL_WATER_SLOT = SHOAL_MOTE_SLOT + SHOAL_MOTES,
    SHOAL_RIPPLE_SLOT = SHOAL_WATER_SLOT + SHOAL_WATER_PATCHES,
    SHOAL_CONTROLS_SLOT,
    SHOAL_SCORE_SLOT,
    SHOAL_FAUNA_SLOT,
    SHOAL_ECO_SLOT = SHOAL_FAUNA_SLOT + SHOAL_FAUNA_OBJECTS,
    SHOAL_ALGAE_SLOT = SHOAL_ECO_SLOT + SHOAL_ECO_OBJECTS,
    SHOAL_REFLECT_SLOT = SHOAL_ALGAE_SLOT + SHOAL_ALGAE_SPOTS,
    SHOAL_DAMAGE_OBJECTS = SHOAL_REFLECT_SLOT + SHOAL_MAX_FISH
};

typedef struct {
    ShoalFootprint previous[SHOAL_DAMAGE_OBJECTS];
    double time;
    int scene, stock;
    int light_mode;
    float day_phase;
    uint8_t food_kind;
    uint8_t debug_overlay;
    bool hud_hidden;
    float cam_x, cam_y;
    bool initialized;
} ShoalDamage;

// Zero-initialize the tracker. Call once per presented state on a retained display.
unsigned shoal_damage_update(ShoalDamage *history, const Shoal *world, const ShoalAssets *assets,
                             ShoalRect out[SHOAL_DAMAGE_MAX]);
