// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "shoal.h"

void shoal_feeding_release(Shoal *world);
bool shoal_feeding_step(Shoal *world, float dt);
bool shoal_feeding_approach(Shoal *world, unsigned fish, float dt, bool has_food, float *dx, float *dy,
                            float *dz, float *speed);
