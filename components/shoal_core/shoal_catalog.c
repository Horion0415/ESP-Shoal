// SPDX-License-Identifier: Apache-2.0
#include "shoal_catalog.h"

const ShoalSpecies shoal_species[SHOAL_SPECIES] = {
    [NEON] = {.schooling = true, .cruise_factor = 1.f},
    [BRONZE_CORY] = {.bottom = true, .cruise_factor = 1.f},
    [CHERRY] = {.schooling = true, .cruise_factor = 1.12f},
    [HARLEQUIN] = {.schooling = true, .cruise_factor = 1.f},
    [HONEY] = {.cruise_factor = .63f},
    [PANDA_CORY] = {.bottom = true, .cruise_factor = 1.f},
};

const ShoalStock shoal_stocks[SHOAL_STOCKS] = {
    {"MIXED",
     {NEON, HARLEQUIN, CHERRY, NEON, PANDA_CORY, HONEY, HARLEQUIN, CHERRY},
     8,
     BRONZE_CORY},
    {"NEON", {NEON}, 1, PANDA_CORY},
    {"CHERRY", {CHERRY}, 1, BRONZE_CORY},
    {"RASBORA", {HARLEQUIN}, 1, PANDA_CORY},
    {"HONEY", {HONEY, HARLEQUIN, HARLEQUIN}, 3, BRONZE_CORY},
    {"BRONZE", {BRONZE_CORY, HARLEQUIN}, 2, BRONZE_CORY},
    {"PANDA", {PANDA_CORY, NEON}, 2, PANDA_CORY},
};

const ShoalLip shoal_lips[SHOAL_SPECIES][SHOAL_ANGLES - SHOAL_FIRST_LIP_VIEW] = {
    {{102, 37}, {109, 37}, {112, 36}, {109, 36}, {101, 36}, {88, 35}, {64, 36}, {60, 37}},
    {{97, 40}, {102, 40}, {105, 40}, {103, 40}, {97, 40}, {83, 43}, {64, 43}, {60, 43}},
    {{100, 35}, {109, 35}, {112, 35}, {110, 35}, {100, 35}, {88, 37}, {64, 36}, {60, 37}},
    {{100, 34}, {107, 34}, {110, 34}, {107, 34}, {100, 34}, {81, 37}, {63, 36}, {60, 36}},
    {{91, 21}, {100, 21}, {102, 21}, {100, 21}, {92, 21}, {82, 27}, {66, 28}, {60, 29}},
    {{99, 43}, {106, 43}, {108, 43}, {105, 43}, {98, 43}, {83, 44}, {63, 43}, {60, 44}},
};
