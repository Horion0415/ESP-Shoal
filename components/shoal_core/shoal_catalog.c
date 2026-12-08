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
