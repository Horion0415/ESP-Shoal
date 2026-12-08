// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "shoal.h"

// Built-in species indices (match tools/pack_fish.py order for SHL4 compatibility).
enum {
    NEON = 0,
    BRONZE_CORY = 1,
    CHERRY = 2,
    HARLEQUIN = 3,
    HONEY = 4,
    PANDA_CORY = 5,
    // Extended v2 species (loaded dynamically from SHL5 / SD pack)
    DISCUS = 6,
    ANGELFISH = 7,
    BETTA = 8,
    PLECO = 9,
    CLOWNFISH = 10,
    BLUE_TANG = 11,
    YELLOW_TANG = 12,
    ANTHIAS = 13,
    ELECTRIC_RAM = 14,
    KOI = 15,
    MOORISH_IDOL = 16,
    MANDARIN = 17
};

typedef struct {
    bool bottom;
    bool schooling;
    float cruise_factor;
    uint8_t flags;
    uint8_t preferred_layer; // 0=top, 1=upper, 2=mid, 3=lower, 4=bottom, 5=glass
    uint8_t preferred_food;  // bitmask of ShoalFoodKind
    float base_scale;
    float body_flex;
    const char *id;
    const char *name;
} ShoalSpecies;

typedef struct {
    const char *name;
    uint8_t members[8], member_count, bottom;
    bool marine;
} ShoalStock;

extern const ShoalSpecies shoal_species[SHOAL_MAX_SPECIES];
extern const ShoalStock shoal_stocks[SHOAL_MAX_STOCKS];

// Active runtime catalog helpers (fall back to built-in tables when no v2 pack overrides).
const ShoalSpecies *shoal_species_info(int species);
const ShoalStock *shoal_stock_info(int stock);
void shoal_catalog_register_species(int index, const ShoalSpeciesAsset *asset);
void shoal_catalog_register_stock(int index, const char *name, const uint8_t members[8],
                                  uint8_t member_count, uint8_t bottom, bool marine);
void shoal_catalog_reset_runtime(void);

// Mouth landmarks in atlas pixels, from the first visible lip to the front view.
enum { SHOAL_FIRST_LIP_VIEW = 3, SHOAL_SIDE_VIEW = SHOAL_ANGLES / 2 };
typedef struct { uint8_t x, y; } ShoalLip;
extern const ShoalLip shoal_lips[SHOAL_MAX_SPECIES][SHOAL_ANGLES - SHOAL_FIRST_LIP_VIEW];
ShoalLip shoal_lip_for(int species, int angle, const ShoalAssets *assets);
