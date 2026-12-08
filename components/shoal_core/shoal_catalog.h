// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "shoal.h"

// Match the atlas row order in tools/pack_fish.py.
enum { NEON, BRONZE_CORY, CHERRY, HARLEQUIN, HONEY, PANDA_CORY };
typedef struct {
    bool bottom;
    bool schooling;
    float cruise_factor;
} ShoalSpecies;
typedef struct {
    const char *name;
    uint8_t members[8], member_count, bottom;
} ShoalStock;
extern const ShoalSpecies shoal_species[SHOAL_SPECIES];
extern const ShoalStock shoal_stocks[SHOAL_STOCKS];
// Mouth landmarks in atlas pixels, from the first visible lip to the front view.
enum { SHOAL_FIRST_LIP_VIEW = 3, SHOAL_SIDE_VIEW = SHOAL_ANGLES / 2 };
typedef struct { uint8_t x, y; } ShoalLip;
extern const ShoalLip shoal_lips[SHOAL_SPECIES][SHOAL_ANGLES - SHOAL_FIRST_LIP_VIEW];
