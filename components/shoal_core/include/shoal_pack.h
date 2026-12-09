// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "shoal.h"

typedef void *(*ShoalAllocFn)(size_t bytes, bool prefer_psram);
typedef void (*ShoalFreeFn)(void *ptr);

typedef struct {
    char id[16];
    char label[12];
    char dir[48];
} ShoalPackHabitatEntry;

typedef struct {
    char id[16];
    char name[16];
    char file[64];
} ShoalPackSpeciesEntry;

typedef struct {
    char name[12];
    uint8_t members[8];
    uint8_t member_count;
    uint8_t bottom;
    uint8_t marine;
} ShoalPackStockEntry;

typedef struct {
    char root_dir[160];
    ShoalAllocFn alloc_fn;
    ShoalFreeFn free_fn;
    bool cache_all;     // true on P4/PC (keep loaded assets), false on S31 (active-only budget)
    bool loaded_v2;
    int active_scene;
    int habitat_count;
    int species_count;
    int stock_count;
    ShoalPackHabitatEntry habitats[SHOAL_MAX_SCENES];
    ShoalPackSpeciesEntry species_entries[SHOAL_MAX_SPECIES];
    ShoalPackStockEntry stocks[SHOAL_MAX_STOCKS];
    ShoalHabitatSpec habitat_specs[SHOAL_MAX_SCENES];
    uint8_t *occ_tiles[SHOAL_MAX_SCENES]; // Optional 32x20 fine occlusion max-layer tiles (640B) per loaded scene
    uint16_t *lit_buffer; // Shared active circadian-graded 1024x600 RGB565 plate
    int lit_scene;
    int lit_cam_ox;
    int lit_row_cursor;
    ShoalLightingState lit_state;
    bool lit_valid;
    ShoalAssets assets;
} ShoalPack;

// Parse SHL5 single-species binary buffer into a ShoalSpeciesAsset descriptor.
bool shoal_pack_parse_shl5(const uint8_t *blob, size_t size, ShoalSpeciesAsset *out);

// Parse SHLY RLE diorama layer buffer into a ShoalLayer descriptor.
bool shoal_pack_parse_shly(const uint8_t *blob, size_t size, ShoalLayer *out);

// Parse SHAN real-video cinemagraph patch animation buffer into a ShoalAnim descriptor.
bool shoal_pack_parse_shan(const uint8_t *blob, size_t size, ShoalAnim *out);

// Parse SHH2 habitat binary config into ShoalHabitatSpec.
bool shoal_pack_parse_habitat(const uint8_t *blob, size_t size, ShoalHabitatSpec *out);

// Open a v2 pack directory (or fall back cleanly to legacy v1 files in root_dir).
// Works identically on POSIX desktop (--assets-dir) and ESP-IDF VFS (/sdcard/shoal).
bool shoal_pack_open(ShoalPack *pack, const char *root_dir,
                     ShoalAllocFn alloc_fn, ShoalFreeFn free_fn, bool cache_all);

// Ensure the requested scene's plate, depth map, and optics are loaded into PSRAM/RAM.
bool shoal_pack_select_scene(ShoalPack *pack, int scene);

// Ensure all species used by `world` are resident in PSRAM/RAM (evicts unused species if !cache_all).
bool shoal_pack_sync_species(ShoalPack *pack, const Shoal *world);

// Incrementally update circadian-graded backdrop rows (rows_per_call <= 0 grades all 600 rows).
// Returns true if the lit backdrop changed this call.
bool shoal_pack_update_lighting(ShoalPack *pack, const Shoal *world, int rows_per_call);

// Restore this pack's traits and stock definitions after examining another pack.
void shoal_pack_activate_catalog(const ShoalPack *pack);

// Release all dynamically allocated pack buffers.
void shoal_pack_close(ShoalPack *pack);

// Persistent ecosystem save/load (<root_dir>/aquarium.sav).
bool shoal_pack_save_state(const ShoalPack *pack, const Shoal *world);
bool shoal_pack_load_state(const ShoalPack *pack, Shoal *world);
