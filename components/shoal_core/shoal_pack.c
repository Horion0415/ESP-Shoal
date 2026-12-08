// SPDX-License-Identifier: Apache-2.0
#include "shoal_pack.h"
#include "shoal_catalog.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint16_t le16(const uint8_t *p)
{
    return (uint16_t)((unsigned)p[0] | ((unsigned)p[1] << 8));
}

static int16_t le16s(const uint8_t *p)
{
    return (int16_t)le16(p);
}

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void *default_alloc(size_t bytes, bool prefer_psram)
{
    (void)prefer_psram;
    return malloc(bytes);
}

static void default_free(void *ptr)
{
    free(ptr);
}

static void *read_file_alloc(const char *path, size_t expected_size, size_t max_size,
                             ShoalAllocFn alloc_fn, ShoalFreeFn free_fn, bool prefer_psram,
                             size_t *out_size)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }
    long len = ftell(f);
    if (len <= 0 || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return NULL;
    }
    size_t sz = (size_t)len;
    if ((expected_size && sz != expected_size) || (max_size && sz > max_size)) {
        fclose(f);
        return NULL;
    }
    void *buf = alloc_fn(sz, prefer_psram);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    if (fread(buf, 1, sz, f) != sz) {
        free_fn(buf);
        fclose(f);
        return NULL;
    }
    fclose(f);
    if (out_size)
        *out_size = sz;
    return buf;
}

bool shoal_pack_parse_shl5(const uint8_t *blob, size_t size, ShoalSpeciesAsset *out)
{
    enum { HEADER_BYTES = 68, PALETTE_BYTES = 512 };
    if (!blob || size < HEADER_BYTES + PALETTE_BYTES + 8 || memcmp(blob, "SHL5", 4) != 0)
        return false;
    uint16_t tw = le16(blob + 4);
    uint16_t th = le16(blob + 6);
    uint8_t angles = blob[8];
    uint8_t phases = blob[9];
    uint8_t centers = blob[10];
    if (tw < 16 || tw > 192 || th < 16 || th > 128 || angles != SHOAL_ANGLES ||
        phases < 4 || phases > 16 || (centers != 0 && centers != 9))
        return false;
    size_t frames = (size_t)angles * phases;
    size_t dir_off = HEADER_BYTES + PALETTE_BYTES;
    size_t data_start = dir_off + (frames + 1) * 4;
    if (size < data_start)
        return false;
    const uint8_t *dir = blob + dir_off;
    if (le32(dir) != data_start)
        return false;
    for (size_t i = 0; i < frames; ++i) {
        size_t off = le32(dir + 4 * i);
        size_t end = le32(dir + 4 * (i + 1));
        if (off < data_start || off > size - 4 || end > size || end < off + 4 + centers)
            return false;
        const uint8_t *r = blob + off;
        if (!r[2] || !r[3] || (unsigned)r[0] + r[2] > tw || (unsigned)r[1] + r[3] > th)
            return false;
        size_t expected_end = off + 4 + centers + (3u * (size_t)r[2] * r[3] + 1u) / 2u;
        if (end != expected_end)
            return false;
        for (uint8_t k = 0; k < centers; ++k) {
            if (r[4 + k] < 2u * r[1] || r[4 + k] >= 2u * (r[1] + r[3]))
                return false;
        }
    }
    if (le32(dir + 4 * frames) != size)
        return false;

    if (out) {
        memset(out, 0, sizeof(*out));
        out->blob = blob;
        out->blob_size = size;
        out->palette = (const uint16_t *)(blob + HEADER_BYTES);
        out->offsets = (const uint32_t *)(blob + dir_off);
        out->tile_w = tw;
        out->tile_h = th;
        out->angles = angles;
        out->phases = phases;
        out->centers = centers;
        out->flags = blob[11];
        out->preferred_layer = blob[12];
        out->preferred_food = blob[13];
        out->cruise_factor = (float)le16(blob + 14) / 256.0f;
        out->base_scale = (float)le16(blob + 16) / 256.0f;
        out->body_flex = (float)le16(blob + 18) / 256.0f;
        memcpy(out->id, blob + 20, 15);
        out->id[15] = '\0';
        memcpy(out->name, blob + 36, 15);
        out->name[15] = '\0';
        for (int k = 0; k < SHOAL_ANGLES - 3; ++k) {
            out->lips[k].x = blob[52 + 2 * k];
            out->lips[k].y = blob[52 + 2 * k + 1];
        }
        out->loaded = true;
    }
    return true;
}

bool shoal_species_valid(const uint8_t *bytes, size_t size)
{
    return shoal_pack_parse_shl5(bytes, size, NULL);
}

bool shoal_pack_parse_habitat(const uint8_t *blob, size_t size, ShoalHabitatSpec *out)
{
    if (!blob || size < 178 || memcmp(blob, "SHH2", 4) != 0)
        return false;
    if (!out)
        return true;
    memset(out, 0, sizeof(*out));
    memcpy(out->id, blob + 4, 15);
    out->id[15] = '\0';
    memcpy(out->label, blob + 20, 11);
    out->label[11] = '\0';
    out->optics.ambient[0] = blob[32];
    out->optics.ambient[1] = blob[33];
    out->optics.ambient[2] = blob[34];
    out->optics.fog[0] = blob[35];
    out->optics.fog[1] = blob[36];
    out->optics.fog[2] = blob[37];
    out->optics.fog_strength = blob[38];
    out->optics.caustic_power = blob[39];
    out->optics.sun_power = blob[40];
    out->optics.sun_dx = (int8_t)blob[41];
    out->optics.caustic_top = le16(blob + 42);
    out->optics.caustic_bot = le16(blob + 44);
    out->optics.current_vx = (int8_t)blob[46];
    out->optics.is_marine = blob[47];
    out->optics.diffuser_x = le16s(blob + 48);
    out->optics.diffuser_y = le16s(blob + 50);
    for (int i = 0; i < 9; ++i)
        out->substrate_y[i] = le16s(blob + 52 + 2 * i);
    out->obstacle_count = blob[70] > 4 ? 4 : blob[70];
    out->plant_count = blob[71] > 6 ? 6 : blob[71];
    out->default_stock = blob[72];
    out->fauna_flags = blob[73];
    for (int i = 0; i < 4; ++i) {
        const uint8_t *o = blob + 74 + i * 14;
        out->obstacles[i] = (ShoalObstacle){
            .x0 = le16s(o + 0), .x1 = le16s(o + 2),
            .y0 = le16s(o + 4), .y1 = le16s(o + 6),
            .z_center = le16s(o + 8), .z_half = le16s(o + 10),
            .slope_q8 = le16s(o + 12),
        };
    }
    for (int i = 0; i < 6; ++i) {
        const uint8_t *p = blob + 130 + i * 8;
        out->plants[i] = (ShoalPlantSpot){
            .x = le16s(p + 0), .y = le16s(p + 2), .z = le16s(p + 4),
            .plant_kind = p[6], .scale_q6 = p[7],
        };
    }
    return true;
}

static void free_scene_buffers(ShoalPack *pack, int scene)
{
    if (scene < 0 || scene >= SHOAL_MAX_SCENES)
        return;
    ShoalBackdrop *b = &pack->assets.scenes[scene];
    if (b->pixels) {
        pack->free_fn((void *)b->pixels);
        b->pixels = NULL;
    }
    if (b->mask) {
        pack->free_fn((void *)b->mask);
        b->mask = NULL;
    }
    if (b->depth_map) {
        pack->free_fn((void *)b->depth_map);
        b->depth_map = NULL;
    }
    b->lit_pixels = NULL;
}

static void free_species_buffer(ShoalPack *pack, int idx)
{
    if (idx < 0 || idx >= SHOAL_MAX_SPECIES)
        return;
    if (pack->assets.species[idx].blob) {
        pack->free_fn((void *)pack->assets.species[idx].blob);
        memset(&pack->assets.species[idx], 0, sizeof(pack->assets.species[idx]));
    }
}

static void build_occ_tiles(const uint8_t *depth_map, uint8_t tiles[160])
{
    memset(tiles, 0, 160);
    if (!depth_map)
        return;
    for (int ty = 0; ty < 10; ++ty) {
        int y0 = ty * 60, y1 = y0 + 60;
        for (int y = y0; y < y1; y += 2) {
            const uint8_t *row = depth_map + y * SHOAL_WIDTH;
            for (int tx = 0; tx < 16; ++tx) {
                uint8_t mx = tiles[ty * 16 + tx];
                const uint8_t *p = row + tx * 64;
                for (int x = 0; x < 64; x += 2) {
                    uint8_t v = p[x];
                    if (v & 15u) {
                        uint8_t lay = v >> 4;
                        if (lay > mx) mx = lay;
                    }
                }
                tiles[ty * 16 + tx] = mx;
            }
        }
    }
}

static bool load_v2_scene(ShoalPack *pack, int scene)
{
    if (scene < 0 || scene >= pack->habitat_count)
        return false;
    ShoalBackdrop *b = &pack->assets.scenes[scene];
    if (b->pixels && (b->depth_map || b->mask))
        return true;

    const size_t plate_bytes = (size_t)SHOAL_WIDTH * SHOAL_HEIGHT * sizeof(uint16_t);
    const size_t depth_bytes = (size_t)SHOAL_WIDTH * SHOAL_HEIGHT;
    const size_t mask_bytes = (size_t)SHOAL_WIDTH * SHOAL_HEIGHT / 8;
    char path[256];

    snprintf(path, sizeof(path), "%s/%s/habitat.bin", pack->root_dir, pack->habitats[scene].dir);
    size_t cfg_sz = 0;
    uint8_t *cfg_buf = read_file_alloc(path, 0, 4096, pack->alloc_fn, pack->free_fn, false, &cfg_sz);
    if (cfg_buf) {
        if (shoal_pack_parse_habitat(cfg_buf, cfg_sz, &pack->habitat_specs[scene]))
            b->spec = &pack->habitat_specs[scene];
        pack->free_fn(cfg_buf);
    }

    snprintf(path, sizeof(path), "%s/%s/plate.rgb565", pack->root_dir, pack->habitats[scene].dir);
    b->pixels = read_file_alloc(path, plate_bytes, plate_bytes, pack->alloc_fn, pack->free_fn, true, NULL);
    if (!b->pixels)
        return false;

    snprintf(path, sizeof(path), "%s/%s/depth.bin", pack->root_dir, pack->habitats[scene].dir);
    b->depth_map = read_file_alloc(path, depth_bytes, depth_bytes, pack->alloc_fn, pack->free_fn, true, NULL);
    if (b->depth_map) {
        build_occ_tiles(b->depth_map, pack->occ_tiles[scene]);
        b->occ_tiles = pack->occ_tiles[scene];
    } else {
        b->occ_tiles = NULL;
    }

    snprintf(path, sizeof(path), "%s/%s/mask.bin", pack->root_dir, pack->habitats[scene].dir);
    b->mask = read_file_alloc(path, mask_bytes, mask_bytes, pack->alloc_fn, pack->free_fn, true, NULL);
    if (!b->depth_map && !b->mask) {
        free_scene_buffers(pack, scene);
        return false;
    }
    return true;
}

static bool load_v2_species(ShoalPack *pack, int idx)
{
    if (idx < 0 || idx >= pack->species_count)
        return false;
    if (pack->assets.species[idx].loaded)
        return true;
    char path[256];
    snprintf(path, sizeof(path), "%s/%s", pack->root_dir, pack->species_entries[idx].file);
    size_t sz = 0;
    uint8_t *blob = read_file_alloc(path, 0, 4 * 1024 * 1024, pack->alloc_fn, pack->free_fn, true, &sz);
    if (!blob)
        return false;
    if (!shoal_pack_parse_shl5(blob, sz, &pack->assets.species[idx])) {
        pack->free_fn(blob);
        return false;
    }
    shoal_catalog_register_species(idx, &pack->assets.species[idx]);
    return true;
}

static bool load_legacy_v1(ShoalPack *pack)
{
    static const char *const plates[SHOAL_SCENES] = {
        "habitat.rgb565", "riverbank.rgb565", "blackwater.rgb565"
    };
    static const char *const masks[SHOAL_SCENES] = {
        "habitat-mask.bin", "riverbank-mask.bin", "blackwater-mask.bin"
    };
    static const char *const depths[SHOAL_SCENES] = {
        "habitat-depth.bin", "riverbank-depth.bin", "blackwater-depth.bin"
    };
    const size_t plate_bytes = (size_t)SHOAL_WIDTH * SHOAL_HEIGHT * sizeof(uint16_t);
    const size_t mask_bytes = (size_t)SHOAL_WIDTH * SHOAL_HEIGHT / 8;
    const size_t depth_bytes = (size_t)SHOAL_WIDTH * SHOAL_HEIGHT;
    char path[256];

    for (int i = 0; i < SHOAL_SCENES; ++i) {
        snprintf(path, sizeof(path), "%s/%s", pack->root_dir, plates[i]);
        pack->assets.scenes[i].pixels =
            read_file_alloc(path, plate_bytes, plate_bytes, pack->alloc_fn, pack->free_fn, true, NULL);
        snprintf(path, sizeof(path), "%s/%s", pack->root_dir, masks[i]);
        pack->assets.scenes[i].mask =
            read_file_alloc(path, mask_bytes, mask_bytes, pack->alloc_fn, pack->free_fn, true, NULL);
        snprintf(path, sizeof(path), "%s/%s", pack->root_dir, depths[i]);
        pack->assets.scenes[i].depth_map =
            read_file_alloc(path, depth_bytes, depth_bytes, pack->alloc_fn, pack->free_fn, true, NULL);
        if (!pack->assets.scenes[i].pixels || !pack->assets.scenes[i].mask)
            return false;
    }

    snprintf(path, sizeof(path), "%s/fish-atlas.bin", pack->root_dir);
    size_t atlas_sz = 0;
    pack->assets.atlas = read_file_alloc(path, 0, 8 * 1024 * 1024, pack->alloc_fn, pack->free_fn, true, &atlas_sz);
    if (!shoal_atlas_valid(pack->assets.atlas, atlas_sz))
        return false;

    pack->habitat_count = SHOAL_SCENES;
    pack->species_count = SHOAL_SPECIES;
    pack->stock_count = SHOAL_STOCKS;
    pack->assets.scene_count = SHOAL_SCENES;
    pack->assets.species_count = SHOAL_SPECIES;
    pack->assets.stock_count = SHOAL_STOCKS;
    pack->assets.has_v2_pack = false;
    pack->loaded_v2 = false;
    pack->active_scene = 0;
    return true;
}

bool shoal_pack_open(ShoalPack *pack, const char *root_dir,
                     ShoalAllocFn alloc_fn, ShoalFreeFn free_fn, bool cache_all)
{
    if (!pack || !root_dir)
        return false;
    memset(pack, 0, sizeof(*pack));
    snprintf(pack->root_dir, sizeof(pack->root_dir), "%s", root_dir);
    pack->alloc_fn = alloc_fn ? alloc_fn : default_alloc;
    pack->free_fn = free_fn ? free_fn : default_free;
    pack->cache_all = cache_all;
    pack->active_scene = -1;
    pack->lit_scene = -1;

    shoal_optics_init();
    shoal_catalog_reset_runtime();

    char index_path[256];
    snprintf(index_path, sizeof(index_path), "%s/pack.bin", pack->root_dir);
    size_t idx_sz = 0;
    uint8_t *idx = read_file_alloc(index_path, 0, 65536, pack->alloc_fn, pack->free_fn, false, &idx_sz);
    if (!idx) {
        if (!load_legacy_v1(pack)) {
            shoal_pack_close(pack);
            return false;
        }
        pack->lit_buffer = pack->alloc_fn((size_t)SHOAL_WIDTH * SHOAL_HEIGHT * sizeof(uint16_t), true);
        return true;
    }

    if (idx_sz < 8 || memcmp(idx, "SHP2", 4) != 0) {
        pack->free_fn(idx);
        shoal_pack_close(pack);
        return false;
    }
    int hc = idx[4], sc = idx[5], kc = idx[6];
    if (hc < 1 || hc > SHOAL_MAX_SCENES || sc < 1 || sc > SHOAL_MAX_SPECIES ||
        kc < 1 || kc > SHOAL_MAX_STOCKS) {
        pack->free_fn(idx);
        shoal_pack_close(pack);
        return false;
    }
    size_t expected = 8u + (size_t)hc * 76u + (size_t)sc * 96u + (size_t)kc * 23u;
    if (idx_sz != expected) {
        pack->free_fn(idx);
        shoal_pack_close(pack);
        return false;
    }
    const uint8_t *p = idx + 8;
    for (int i = 0; i < hc; ++i, p += 76) {
        memcpy(pack->habitats[i].id, p, 15);
        memcpy(pack->habitats[i].label, p + 16, 11);
        memcpy(pack->habitats[i].dir, p + 28, 47);
    }
    for (int i = 0; i < sc; ++i, p += 96) {
        memcpy(pack->species_entries[i].id, p, 15);
        memcpy(pack->species_entries[i].name, p + 16, 15);
        memcpy(pack->species_entries[i].file, p + 32, 63);
    }
    for (int i = 0; i < kc; ++i, p += 23) {
        memcpy(pack->stocks[i].name, p, 11);
        memcpy(pack->stocks[i].members, p + 12, 8);
        pack->stocks[i].member_count = p[20];
        pack->stocks[i].bottom = p[21];
        pack->stocks[i].marine = p[22];
        shoal_catalog_register_stock(i, pack->stocks[i].name, pack->stocks[i].members,
                                     pack->stocks[i].member_count, pack->stocks[i].bottom,
                                     pack->stocks[i].marine != 0);
    }
    pack->free_fn(idx);

    pack->habitat_count = hc;
    pack->species_count = sc;
    pack->stock_count = kc;
    pack->assets.scene_count = hc;
    pack->assets.species_count = sc;
    pack->assets.stock_count = kc;
    pack->assets.has_v2_pack = true;
    pack->loaded_v2 = true;

    // Optional legacy atlas as fallback if any species slot uses it
    char atlas_path[256];
    snprintf(atlas_path, sizeof(atlas_path), "%s/fish-atlas.bin", pack->root_dir);
    size_t atlas_sz = 0;
    uint8_t *atlas = read_file_alloc(atlas_path, 0, 8 * 1024 * 1024, pack->alloc_fn, pack->free_fn, true, &atlas_sz);
    if (atlas) {
        if (shoal_atlas_valid(atlas, atlas_sz))
            pack->assets.atlas = atlas;
        else
            pack->free_fn(atlas);
    }

    pack->lit_buffer = pack->alloc_fn((size_t)SHOAL_WIDTH * SHOAL_HEIGHT * sizeof(uint16_t), true);

    if (!shoal_pack_select_scene(pack, 0)) {
        shoal_pack_close(pack);
        return false;
    }
    if (cache_all) {
        for (int i = 0; i < sc; ++i)
            load_v2_species(pack, i);
    } else {
        // Load species required by the initial stock immediately.
        const ShoalPackStockEntry *st = &pack->stocks[0];
        for (uint8_t k = 0; k < st->member_count && k < 8; ++k)
            load_v2_species(pack, st->members[k]);
        load_v2_species(pack, st->bottom);
    }
    return true;
}

bool shoal_pack_select_scene(ShoalPack *pack, int scene)
{
    if (!pack || scene < 0 || scene >= pack->habitat_count)
        return false;
    if (!pack->loaded_v2) {
        pack->active_scene = scene;
        pack->lit_valid = false;
        return true;
    }
    if (!pack->cache_all && pack->active_scene >= 0 && pack->active_scene != scene) {
        free_scene_buffers(pack, pack->active_scene);
    }
    if (!load_v2_scene(pack, scene))
        return false;
    pack->active_scene = scene;
    pack->lit_valid = false;
    return true;
}

bool shoal_pack_sync_species(ShoalPack *pack, const Shoal *world)
{
    if (!pack || !world || !pack->loaded_v2)
        return true;
    bool needed[SHOAL_MAX_SPECIES] = {0};
    for (unsigned i = 0; i < world->count && i < SHOAL_MAX_FISH; ++i) {
        int sp = world->fish[i].species;
        if (sp >= 0 && sp < pack->species_count)
            needed[sp] = true;
    }
    // Always keep Neon Tetra resident if breeding nurseries exist
    if (pack->species_count > 0)
        needed[0] = true;

    if (!pack->cache_all) {
        for (int i = 0; i < pack->species_count; ++i) {
            if (!needed[i] && pack->assets.species[i].loaded)
                free_species_buffer(pack, i);
        }
    }
    bool ok = true;
    for (int i = 0; i < pack->species_count; ++i) {
        if (needed[i] && !pack->assets.species[i].loaded)
            ok &= load_v2_species(pack, i);
    }
    return ok;
}

bool shoal_pack_update_lighting(ShoalPack *pack, const Shoal *world, int rows_per_call)
{
    if (!pack || !world || !pack->lit_buffer)
        return false;
    int sc = world->scene;
    if (sc < 0 || sc >= SHOAL_MAX_SCENES || !pack->assets.scenes[sc].pixels)
        return false;

    const ShoalWaterOptics *optics =
        pack->assets.scenes[sc].spec ? &pack->assets.scenes[sc].spec->optics : shoal_optics_preset(sc);
    ShoalLightingState target = shoal_optics_lighting(optics, world->light_mode, world->day_phase);

    bool neutral = (target.r_gain == 128 && target.g_gain == 128 && target.b_gain == 128 &&
                    target.night_factor == 0);
    if (neutral) {
        bool had = pack->assets.scenes[sc].lit_pixels != NULL;
        pack->assets.scenes[sc].lit_pixels = NULL;
        pack->lit_valid = true;
        pack->lit_scene = sc;
        pack->lit_state = target;
        return had;
    }

    bool changed = !pack->lit_valid || pack->lit_scene != sc ||
                   abs((int)target.r_gain - (int)pack->lit_state.r_gain) >= 2 ||
                   abs((int)target.g_gain - (int)pack->lit_state.g_gain) >= 2 ||
                   abs((int)target.b_gain - (int)pack->lit_state.b_gain) >= 2 ||
                   abs((int)target.night_factor - (int)pack->lit_state.night_factor) >= 4;
    if (changed) {
        pack->lit_scene = sc;
        pack->lit_state = target;
        pack->lit_row_cursor = 0;
        pack->lit_valid = false;
    }
    if (!pack->lit_valid) {
        int step = rows_per_call <= 0 ? SHOAL_HEIGHT : rows_per_call;
        int y0 = pack->lit_row_cursor;
        int y1 = y0 + step;
        if (y1 > SHOAL_HEIGHT) y1 = SHOAL_HEIGHT;
        shoal_optics_grade_plate_rows(pack->assets.scenes[sc].pixels, pack->lit_buffer, y0, y1, &pack->lit_state);
        pack->lit_row_cursor = y1;
        if (y1 >= SHOAL_HEIGHT) {
            pack->lit_valid = true;
            pack->assets.scenes[sc].lit_pixels = pack->lit_buffer;
            return true;
        }
    }
    return false;
}

void shoal_pack_close(ShoalPack *pack)
{
    if (!pack)
        return;
    for (int i = 0; i < SHOAL_MAX_SCENES; ++i)
        free_scene_buffers(pack, i);
    for (int i = 0; i < SHOAL_MAX_SPECIES; ++i)
        free_species_buffer(pack, i);
    if (pack->assets.atlas) {
        pack->free_fn((void *)pack->assets.atlas);
        pack->assets.atlas = NULL;
    }
    if (pack->lit_buffer) {
        pack->free_fn(pack->lit_buffer);
        pack->lit_buffer = NULL;
    }
    shoal_catalog_reset_runtime();
    memset(pack, 0, sizeof(*pack));
}

// Simple CRC32 for save-file integrity check.
static uint32_t crc32_bytes(const uint8_t *data, size_t n)
{
    uint32_t crc = 0xffffffffu;
    for (size_t i = 0; i < n; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b)
            crc = (crc >> 1) ^ (0xedb88320u & -(crc & 1u));
    }
    return ~crc;
}

typedef struct {
    char magic[4]; // "SHSV"
    uint32_t version;
    uint32_t crc;
    int32_t scene, stock, mode;
    uint32_t meals;
    uint8_t light_mode, food_kind, diffuser_on, algae_enabled;
    float day_phase, current_scale;
    uint32_t fish_count;
    struct {
        int32_t species;
        float size;
        uint8_t female, albino;
    } fish[SHOAL_MAX_FISH];
} ShoalSaveBlob;

bool shoal_pack_save_state(const ShoalPack *pack, const Shoal *world)
{
    if (!pack || !world || !pack->root_dir[0])
        return false;
    ShoalSaveBlob blob;
    memset(&blob, 0, sizeof(blob));
    memcpy(blob.magic, "SHSV", 4);
    blob.version = 1;
    blob.scene = world->scene;
    blob.stock = world->stock;
    blob.mode = world->mode;
    blob.meals = world->meals;
    blob.light_mode = (uint8_t)world->light_mode;
    blob.food_kind = world->food_kind;
    blob.diffuser_on = world->diffuser_on ? 1 : 0;
    blob.algae_enabled = world->algae_enabled ? 1 : 0;
    blob.day_phase = world->day_phase;
    blob.current_scale = world->current_scale;
    blob.fish_count = world->count < SHOAL_MAX_FISH ? world->count : SHOAL_MAX_FISH;
    for (uint32_t i = 0; i < blob.fish_count; ++i) {
        blob.fish[i].species = world->fish[i].species;
        blob.fish[i].size = world->fish[i].size;
        blob.fish[i].female = world->fish[i].female ? 1 : 0;
        blob.fish[i].albino = world->fish[i].albino ? 1 : 0;
    }
    blob.crc = crc32_bytes((const uint8_t *)&blob + 12, sizeof(blob) - 12);

    char path[256];
    snprintf(path, sizeof(path), "%s/aquarium.sav", pack->root_dir);
    FILE *f = fopen(path, "wb");
    if (!f)
        return false;
    bool ok = fwrite(&blob, 1, sizeof(blob), f) == sizeof(blob);
    fclose(f);
    return ok;
}

bool shoal_pack_load_state(const ShoalPack *pack, Shoal *world)
{
    if (!pack || !world || !pack->root_dir[0])
        return false;
    char path[256];
    snprintf(path, sizeof(path), "%s/aquarium.sav", pack->root_dir);
    FILE *f = fopen(path, "rb");
    if (!f)
        return false;
    ShoalSaveBlob blob;
    bool ok = fread(&blob, 1, sizeof(blob), f) == sizeof(blob);
    fclose(f);
    if (!ok || memcmp(blob.magic, "SHSV", 4) != 0 || blob.version != 1)
        return false;
    if (blob.crc != crc32_bytes((const uint8_t *)&blob + 12, sizeof(blob) - 12))
        return false;

    if (blob.scene >= 0 && blob.scene < world->scene_count)
        shoal_set_scene(world, blob.scene);
    if (blob.stock >= 0 && blob.stock < world->stock_count)
        shoal_set_stock(world, blob.stock);
    world->mode = blob.mode % 3;
    world->meals = blob.meals;
    world->light_mode = (ShoalLightMode)(blob.light_mode % SHOAL_LIGHT_MODES);
    world->food_kind = blob.food_kind % SHOAL_FOOD_KINDS;
    world->diffuser_on = blob.diffuser_on != 0;
    world->algae_enabled = blob.algae_enabled != 0;
    world->day_phase = blob.day_phase;
    world->current_scale = blob.current_scale >= 0.0f && blob.current_scale <= 2.5f ? blob.current_scale : 1.0f;

    if (blob.fish_count > 0 && blob.fish_count <= SHOAL_MAX_FISH) {
        while (world->count > blob.fish_count)
            shoal_remove_fish(world, world->count - 1);
        for (uint32_t i = 0; i < blob.fish_count; ++i) {
            int sp = blob.fish[i].species;
            if (sp < 0 || sp >= world->species_count)
                sp = 0;
            if (i >= world->count) {
                if (!shoal_spawn_fish(world, sp))
                    break;
            } else {
                world->fish[i].species = sp;
            }
            world->fish[i].size = blob.fish[i].size > 0.2f ? blob.fish[i].size : 0.9f;
            world->fish[i].female = blob.fish[i].female != 0;
            world->fish[i].albino = blob.fish[i].albino != 0;
        }
    }
    return true;
}
