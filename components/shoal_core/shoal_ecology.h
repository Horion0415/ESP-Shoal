// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "shoal.h"

void shoal_ecology_fry(const Shoal *world, unsigned index, ShoalFish *fish);
void shoal_ecology_leave(Shoal *world);
void shoal_ecology_enter(Shoal *world);
void shoal_ecology_step(Shoal *world, float dt);
void shoal_ecology_restock(Shoal *world);
void shoal_ecology_feed(Shoal *world, unsigned eater);
void shoal_ecology_knock(Shoal *world, int x, int y);
void shoal_ecology_target(const Shoal *world, unsigned fish, float *dx, float *dy, float *dz);
// Ground height in world coordinates. Increasing depth moves the visible bed forward.
float shoal_substrate_height(int scene, float x, float z);
void shoal_ecology_sift(Shoal *world, const ShoalFish *fish, float mouth_x, float screen_y);
void shoal_ecology_footprints(const Shoal *world, ShoalFootprint out[SHOAL_ECO_OBJECTS]);
void shoal_ecology_draw(const Shoal *world, uint16_t *pixels, int stride, int x, int y, int w, int h);
bool shoal_ecology_announces_recruits(const ShoalNursery *nursery);
const char *shoal_ecology_label(ShoalNestStage stage);
