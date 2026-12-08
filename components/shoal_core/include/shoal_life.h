// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "shoal_optics.h"

enum { SHOAL_SHRIMP = 4, SHOAL_SNAILS = 2 };
enum { SHOAL_LIFE_OBJECTS = SHOAL_SHRIMP + SHOAL_SNAILS + 3 };

typedef struct {
    int16_t x, y, w, h;
    uint32_t pose;
} ShoalFootprint;

typedef struct {
    float x, y; // Body centre and ground-contact height, in screen pixels.
    float target_x, target_y, wait, phase, escape, escape_vx, feeding;
    int facing;
} ShoalShrimp;

typedef struct {
    float distance, phase;
} ShoalSnail;

typedef struct {
    ShoalShrimp shrimp[SHOAL_SHRIMP];
    ShoalSnail snail[SHOAL_SNAILS];
    uint32_t rng;
    float time, brush[3], brush_velocity[3];
    float current_speed, current_travel;
    uint32_t mote_tick;
    int8_t current_scene, current_vx, leaf_bend[3], leaf_twist[3];
    int scene;
} ShoalLife;

void shoal_life_init(ShoalLife *life, uint32_t seed);
void shoal_life_step(ShoalLife *life, float dt, int scene, float food_x, float food_y, bool food_active);
void shoal_life_root(int scene, unsigned clump, int *x, int *y);
void shoal_life_brush(ShoalLife *life, float x, float y, float depth, float vx, float dt);
void shoal_life_draw_layer(const ShoalLife *life, int scene, uint16_t *pixels,
                           int stride, int x, int y, int w, int h, bool front);
void shoal_life_draw_lit(const ShoalLife *life, int scene, const uint16_t *plate,
                         const ShoalWaterOptics *opt, const ShoalLightingState *light,
                         uint16_t *pixels, int stride, int x, int y, int w, int h, bool front);
void shoal_life_draw_3d(const ShoalLife *life, int scene, const uint16_t *plate,
                        int plate_w, int src_ox,
                        const ShoalWaterOptics *opt, const ShoalLightingState *light,
                        float cam_x, bool diorama_3d,
                        uint16_t *pixels, int stride, int x, int y, int w, int h, bool front);
void shoal_life_startle(ShoalLife *life, int x, int y);
bool shoal_life_graze(ShoalLife *life, int food_x, int food_y);
// Stable painter order. Each rectangle includes bent leaves, tilt and contact shadow.
void shoal_life_footprints(const ShoalLife *life, int scene, ShoalFootprint out[SHOAL_LIFE_OBJECTS]);
void shoal_life_footprints_3d(const ShoalLife *life, int scene, float cam_x, bool diorama_3d,
                              ShoalFootprint out[SHOAL_LIFE_OBJECTS]);
// pixels points to the clip origin. Stride is measured in RGB565 pixels.
void shoal_life_draw(const ShoalLife *life, int scene, uint16_t *pixels,
                     int stride, int x, int y, int w, int h);
