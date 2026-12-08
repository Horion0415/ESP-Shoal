// SPDX-License-Identifier: Apache-2.0
#include "shoal_catalog.h"
#include <stdio.h>
#include <string.h>

const ShoalSpecies shoal_species[SHOAL_MAX_SPECIES] = {
    [NEON] = {
        .bottom = false, .schooling = true, .cruise_factor = 1.0f,
        .flags = SHOAL_SP_SCHOOLING | SHOAL_SP_CAN_BREED,
        .preferred_layer = 2, .preferred_food = 0x0B, .base_scale = 0.78f, .body_flex = 1.0f,
        .id = "neon-tetra", .name = "NEON",
    },
    [BRONZE_CORY] = {
        .bottom = true, .schooling = false, .cruise_factor = 1.0f,
        .flags = SHOAL_SP_BOTTOM | SHOAL_SP_SURFACE_BREATHER,
        .preferred_layer = 4, .preferred_food = 0x0D, .base_scale = 1.10f, .body_flex = 0.85f,
        .id = "bronze-cory", .name = "BRONZE",
    },
    [CHERRY] = {
        .bottom = false, .schooling = true, .cruise_factor = 1.12f,
        .flags = SHOAL_SP_SCHOOLING,
        .preferred_layer = 2, .preferred_food = 0x0B, .base_scale = 0.80f, .body_flex = 1.05f,
        .id = "cherry-barb", .name = "CHERRY",
    },
    [HARLEQUIN] = {
        .bottom = false, .schooling = true, .cruise_factor = 1.0f,
        .flags = SHOAL_SP_SCHOOLING,
        .preferred_layer = 1, .preferred_food = 0x0B, .base_scale = 0.82f, .body_flex = 1.0f,
        .id = "harlequin", .name = "RASBORA",
    },
    [HONEY] = {
        .bottom = false, .schooling = false, .cruise_factor = 0.63f,
        .flags = SHOAL_SP_SURFACE_BREATHER | SHOAL_SP_CENTERPIECE,
        .preferred_layer = 1, .preferred_food = 0x0B, .base_scale = 1.14f, .body_flex = 0.90f,
        .id = "honey-gourami", .name = "HONEY",
    },
    [PANDA_CORY] = {
        .bottom = true, .schooling = false, .cruise_factor = 1.0f,
        .flags = SHOAL_SP_BOTTOM | SHOAL_SP_SURFACE_BREATHER,
        .preferred_layer = 4, .preferred_food = 0x0D, .base_scale = 1.08f, .body_flex = 0.85f,
        .id = "panda-cory", .name = "PANDA",
    },
    [DISCUS] = {
        .bottom = false, .schooling = false, .cruise_factor = 0.56f,
        .flags = SHOAL_SP_CENTERPIECE | SHOAL_SP_CAN_BREED,
        .preferred_layer = 2, .preferred_food = 0x0B, .base_scale = 1.24f, .body_flex = 0.68f,
        .id = "discus", .name = "DISCUS",
    },
    [ANGELFISH] = {
        .bottom = false, .schooling = false, .cruise_factor = 0.60f,
        .flags = SHOAL_SP_CENTERPIECE,
        .preferred_layer = 1, .preferred_food = 0x0B, .base_scale = 1.22f, .body_flex = 0.72f,
        .id = "angelfish", .name = "ANGEL",
    },
    [BETTA] = {
        .bottom = false, .schooling = false, .cruise_factor = 0.54f,
        .flags = SHOAL_SP_SURFACE_BREATHER | SHOAL_SP_CENTERPIECE,
        .preferred_layer = 0, .preferred_food = 0x0B, .base_scale = 1.16f, .body_flex = 1.28f,
        .id = "betta", .name = "BETTA",
    },
    [PLECO] = {
        .bottom = true, .schooling = false, .cruise_factor = 0.72f,
        .flags = SHOAL_SP_BOTTOM | SHOAL_SP_GLASS_GRAZER,
        .preferred_layer = 4, .preferred_food = 0x05, .base_scale = 1.18f, .body_flex = 0.70f,
        .id = "pleco", .name = "PLECO",
    },
    [CLOWNFISH] = {
        .bottom = false, .schooling = false, .cruise_factor = 0.84f,
        .flags = SHOAL_SP_MARINE | SHOAL_SP_ANEMONE_HOST | SHOAL_SP_CAN_BREED,
        .preferred_layer = 3, .preferred_food = 0x0F, .base_scale = 0.96f, .body_flex = 1.18f,
        .id = "clownfish", .name = "CLOWN",
    },
    [BLUE_TANG] = {
        .bottom = false, .schooling = true, .cruise_factor = 1.08f,
        .flags = SHOAL_SP_MARINE | SHOAL_SP_SCHOOLING | SHOAL_SP_CENTERPIECE,
        .preferred_layer = 1, .preferred_food = 0x0F, .base_scale = 1.18f, .body_flex = 0.92f,
        .id = "blue-tang", .name = "BTANG",
    },
    [YELLOW_TANG] = {
        .bottom = false, .schooling = true, .cruise_factor = 1.02f,
        .flags = SHOAL_SP_MARINE | SHOAL_SP_SCHOOLING | SHOAL_SP_CENTERPIECE,
        .preferred_layer = 2, .preferred_food = 0x0F, .base_scale = 1.14f, .body_flex = 0.90f,
        .id = "yellow-tang", .name = "YTANG",
    },
    [ANTHIAS] = {
        .bottom = false, .schooling = true, .cruise_factor = 1.14f,
        .flags = SHOAL_SP_MARINE | SHOAL_SP_SCHOOLING,
        .preferred_layer = 1, .preferred_food = 0x0B, .base_scale = 0.86f, .body_flex = 1.08f,
        .id = "anthias", .name = "ANTHIAS",
    },
    [ELECTRIC_RAM] = {
        .bottom = false, .schooling = false, .cruise_factor = 0.78f,
        .flags = SHOAL_SP_CENTERPIECE | SHOAL_SP_CAN_BREED,
        .preferred_layer = 3, .preferred_food = 0x0F, .base_scale = 0.98f, .body_flex = 0.96f,
        .id = "electric-ram", .name = "RAM",
    },
    [KOI] = {
        .bottom = false, .schooling = false, .cruise_factor = 0.72f,
        .flags = SHOAL_SP_CENTERPIECE | SHOAL_SP_SURFACE_BREATHER,
        .preferred_layer = 1, .preferred_food = 0x0F, .base_scale = 1.24f, .body_flex = 1.10f,
        .id = "koi", .name = "KOI",
    },
    [MOORISH_IDOL] = {
        .bottom = false, .schooling = false, .cruise_factor = 0.68f,
        .flags = SHOAL_SP_MARINE | SHOAL_SP_CENTERPIECE,
        .preferred_layer = 1, .preferred_food = 0x0F, .base_scale = 1.22f, .body_flex = 0.78f,
        .id = "moorish-idol", .name = "IDOL",
    },
    [MANDARIN] = {
        .bottom = true, .schooling = false, .cruise_factor = 0.56f,
        .flags = SHOAL_SP_MARINE | SHOAL_SP_BOTTOM,
        .preferred_layer = 4, .preferred_food = 0x0D, .base_scale = 0.92f, .body_flex = 1.05f,
        .id = "mandarin", .name = "MANDARIN",
    },
};

const ShoalStock shoal_stocks[SHOAL_MAX_STOCKS] = {
    {"MIXED", {NEON, HARLEQUIN, CHERRY, NEON, PANDA_CORY, HONEY, HARLEQUIN, CHERRY}, 8, BRONZE_CORY, false},
    {"NEON", {NEON}, 1, PANDA_CORY, false},
    {"CHERRY", {CHERRY}, 1, BRONZE_CORY, false},
    {"RASBORA", {HARLEQUIN}, 1, PANDA_CORY, false},
    {"HONEY", {HONEY, HARLEQUIN, HARLEQUIN}, 3, BRONZE_CORY, false},
    {"BRONZE", {BRONZE_CORY, HARLEQUIN}, 2, BRONZE_CORY, false},
    {"PANDA", {PANDA_CORY, NEON}, 2, PANDA_CORY, false},
    // Extended v2/v3 stocks
    {"EXOTIC", {DISCUS, ANGELFISH, ELECTRIC_RAM, NEON, NEON, BETTA, HARLEQUIN, PANDA_CORY}, 8, PLECO, false},
    {"KOI", {KOI, KOI, ELECTRIC_RAM, NEON, NEON, CHERRY}, 6, PLECO, false},
    {"DISCUS", {DISCUS, DISCUS, ELECTRIC_RAM, NEON, NEON, PANDA_CORY}, 6, PLECO, false},
    {"BETTA", {BETTA, ELECTRIC_RAM, HARLEQUIN, CHERRY, NEON, PANDA_CORY}, 6, PLECO, false},
    {"REEF", {CLOWNFISH, CLOWNFISH, MOORISH_IDOL, BLUE_TANG, YELLOW_TANG, ANTHIAS, ANTHIAS, YELLOW_TANG}, 8, MANDARIN, true},
    {"TANGS", {BLUE_TANG, YELLOW_TANG, MOORISH_IDOL, ANTHIAS, CLOWNFISH}, 5, MANDARIN, true},
};

const ShoalLip shoal_lips[SHOAL_MAX_SPECIES][SHOAL_ANGLES - SHOAL_FIRST_LIP_VIEW] = {
    [NEON]        = {{102, 37}, {109, 37}, {112, 36}, {109, 36}, {101, 36}, {88, 35}, {64, 36}, {60, 37}},
    [BRONZE_CORY] = {{97, 40},  {102, 40}, {105, 40}, {103, 40}, {97, 40},  {83, 43}, {64, 43}, {60, 43}},
    [CHERRY]      = {{100, 35}, {109, 35}, {112, 35}, {110, 35}, {100, 35}, {88, 37}, {64, 36}, {60, 37}},
    [HARLEQUIN]   = {{100, 34}, {107, 34}, {110, 34}, {107, 34}, {100, 34}, {81, 37}, {63, 36}, {60, 36}},
    [HONEY]       = {{91, 21},  {100, 21}, {102, 21}, {100, 21}, {92, 21},  {82, 27}, {66, 28}, {60, 29}},
    [PANDA_CORY]  = {{99, 43},  {106, 43}, {108, 43}, {105, 43}, {98, 43},  {83, 44}, {63, 43}, {60, 44}},
    // Sensible defaults for extended species (overridden by SHL5 header lips when loaded)
    [DISCUS]      = {{122, 52}, {131, 52}, {136, 52}, {131, 52}, {122, 52}, {106, 52}, {82, 52}, {76, 52}},
    [ANGELFISH]   = {{122, 54}, {131, 54}, {136, 54}, {131, 54}, {122, 54}, {106, 54}, {82, 54}, {76, 54}},
    [BETTA]       = {{122, 42}, {131, 42}, {136, 42}, {131, 42}, {122, 42}, {106, 42}, {82, 42}, {76, 42}},
    [PLECO]       = {{118, 56}, {126, 56}, {130, 56}, {126, 56}, {118, 56}, {102, 58}, {80, 58}, {76, 58}},
    [CLOWNFISH]   = {{102, 36}, {109, 36}, {112, 36}, {109, 36}, {101, 36}, {88, 36},  {64, 36}, {60, 36}},
    [BLUE_TANG]   = {{122, 46}, {131, 46}, {136, 46}, {131, 46}, {122, 46}, {106, 46}, {82, 46}, {76, 46}},
    [YELLOW_TANG] = {{124, 50}, {133, 50}, {138, 50}, {133, 50}, {124, 50}, {108, 50}, {82, 50}, {76, 50}},
    [ANTHIAS]     = {{102, 35}, {109, 35}, {112, 35}, {109, 35}, {101, 35}, {88, 35},  {64, 35}, {60, 35}},
};

static ShoalSpecies s_runtime_species[SHOAL_MAX_SPECIES];
static bool s_has_runtime_species[SHOAL_MAX_SPECIES];
static char s_runtime_sp_id[SHOAL_MAX_SPECIES][16];
static char s_runtime_sp_name[SHOAL_MAX_SPECIES][16];

static ShoalStock s_runtime_stocks[SHOAL_MAX_STOCKS];
static bool s_has_runtime_stock[SHOAL_MAX_STOCKS];
static char s_runtime_stock_name[SHOAL_MAX_STOCKS][12];

void shoal_catalog_reset_runtime(void)
{
    memset(s_has_runtime_species, 0, sizeof(s_has_runtime_species));
    memset(s_has_runtime_stock, 0, sizeof(s_has_runtime_stock));
}

void shoal_catalog_register_species(int index, const ShoalSpeciesAsset *asset)
{
    if (index < 0 || index >= SHOAL_MAX_SPECIES || !asset)
        return;
    snprintf(s_runtime_sp_id[index], sizeof(s_runtime_sp_id[index]), "%s", asset->id);
    snprintf(s_runtime_sp_name[index], sizeof(s_runtime_sp_name[index]), "%s", asset->name);
    s_runtime_species[index] = (ShoalSpecies){
        .bottom = (asset->flags & SHOAL_SP_BOTTOM) != 0,
        .schooling = (asset->flags & SHOAL_SP_SCHOOLING) != 0,
        .cruise_factor = asset->cruise_factor > 0.1f ? asset->cruise_factor : 1.0f,
        .flags = asset->flags,
        .preferred_layer = asset->preferred_layer,
        .preferred_food = asset->preferred_food ? asset->preferred_food : 0x0F,
        .base_scale = asset->base_scale > 0.2f ? asset->base_scale : 1.0f,
        .body_flex = asset->body_flex > 0.1f ? asset->body_flex : 1.0f,
        .id = s_runtime_sp_id[index],
        .name = s_runtime_sp_name[index],
    };
    s_has_runtime_species[index] = true;
}

void shoal_catalog_register_stock(int index, const char *name, const uint8_t members[8],
                                  uint8_t member_count, uint8_t bottom, bool marine)
{
    if (index < 0 || index >= SHOAL_MAX_STOCKS || !name || member_count == 0)
        return;
    snprintf(s_runtime_stock_name[index], sizeof(s_runtime_stock_name[index]), "%s", name);
    ShoalStock st = {
        .name = s_runtime_stock_name[index],
        .member_count = member_count > 8 ? 8 : member_count,
        .bottom = bottom,
        .marine = marine,
    };
    memcpy(st.members, members, sizeof(st.members));
    s_runtime_stocks[index] = st;
    s_has_runtime_stock[index] = true;
}

const ShoalSpecies *shoal_species_info(int species)
{
    if (species < 0 || species >= SHOAL_MAX_SPECIES)
        species = 0;
    if (s_has_runtime_species[species])
        return &s_runtime_species[species];
    return &shoal_species[species];
}

const ShoalStock *shoal_stock_info(int stock)
{
    if (stock < 0 || stock >= SHOAL_MAX_STOCKS)
        stock = 0;
    if (s_has_runtime_stock[stock])
        return &s_runtime_stocks[stock];
    return &shoal_stocks[stock];
}

ShoalLip shoal_lip_for(int species, int angle, const ShoalAssets *assets)
{
    if (species < 0 || species >= SHOAL_MAX_SPECIES)
        species = 0;
    int idx = angle - SHOAL_FIRST_LIP_VIEW;
    if (idx < 0) idx = 0;
    if (idx >= SHOAL_ANGLES - SHOAL_FIRST_LIP_VIEW)
        idx = SHOAL_ANGLES - SHOAL_FIRST_LIP_VIEW - 1;
    if (assets && assets->species[species].loaded) {
        ShoalLip lip = {assets->species[species].lips[idx].x, assets->species[species].lips[idx].y};
        return lip;
    }
    return shoal_lips[species][idx];
}
