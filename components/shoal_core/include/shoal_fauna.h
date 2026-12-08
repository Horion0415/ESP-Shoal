// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "shoal_life.h"

enum { SHOAL_FAUNA_OBJECTS = 5 };

typedef struct {
    int16_t x, y, w, h;
    uint8_t model, frame;
    bool flipped, behind;
} ShoalFaunaPose;

typedef struct {
    ShoalFaunaPose objects[SHOAL_FAUNA_OBJECTS];
    float time, turtle_phase, shark_age, shark_wait;
    uint32_t rng;
    int shark_direction, scene;
} ShoalFauna;

void shoal_fauna_init(ShoalFauna *fauna, uint32_t seed);
void shoal_fauna_step(ShoalFauna *fauna, float dt, int scene);
bool shoal_fauna_call(ShoalFauna *fauna, int scene);
void shoal_fauna_draw(const ShoalFauna *fauna, int scene, const uint8_t *foreground_mask,
                      uint16_t *pixels, int stride, int x, int y, int w, int h, bool behind);
void shoal_fauna_footprints(const ShoalFauna *fauna, int scene, ShoalFootprint *out);
