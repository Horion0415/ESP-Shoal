// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "shoal_life.h"
#include "shoal_fauna.h"
#include "shoal_optics.h"

enum {
    SHOAL_WIDTH = 1024,
    SHOAL_HEIGHT = 600,
    SHOAL_OCC_TILE_W = 32,
    SHOAL_OCC_TILE_H = 30,
    SHOAL_OCC_COLS = (SHOAL_WIDTH + SHOAL_OCC_TILE_W - 1) / SHOAL_OCC_TILE_W,
    SHOAL_OCC_ROWS = (SHOAL_HEIGHT + SHOAL_OCC_TILE_H - 1) / SHOAL_OCC_TILE_H,
    SHOAL_MAX_FISH = 24,
    SHOAL_MAX_FOOD = 24,
    SHOAL_MAX_BUBBLES = 10,
    SHOAL_MOTES = 16,
    SHOAL_ALGAE_SPOTS = 12,
    SHOAL_ATLAS_W = 120,
    SHOAL_ATLAS_H = 64,
    SHOAL_ANGLES = 11,
    SHOAL_PHASES = 8,
    SHOAL_SPECIES = 6,
    SHOAL_MAX_SPECIES = 20,
    SHOAL_SCENES = 3,
    SHOAL_MAX_SCENES = 8,
    SHOAL_STOCKS = 7,
    SHOAL_MAX_STOCKS = 16
};

// Behavioral flags stored in species descriptors and SHL5 headers.
enum {
    SHOAL_SP_BOTTOM           = 1u << 0,
    SHOAL_SP_SCHOOLING        = 1u << 1,
    SHOAL_SP_MARINE           = 1u << 2,
    SHOAL_SP_SURFACE_BREATHER = 1u << 3,
    SHOAL_SP_GLASS_GRAZER     = 1u << 4,
    SHOAL_SP_ANEMONE_HOST     = 1u << 5,
    SHOAL_SP_CENTERPIECE      = 1u << 6,
    SHOAL_SP_CAN_BREED        = 1u << 7
};

typedef enum {
    SHOAL_FOOD_PELLET = 0,
    SHOAL_FOOD_FLAKE  = 1,
    SHOAL_FOOD_WAFER  = 2,
    SHOAL_FOOD_LIVE   = 3,
    SHOAL_FOOD_KINDS
} ShoalFoodKind;

typedef enum {
    SHOAL_FISH_CRUISE = 0,
    SHOAL_FISH_FORAGE,
    SHOAL_FISH_BREATHE,
    SHOAL_FISH_GRAZE,
    SHOAL_FISH_HOST,
    SHOAL_FISH_COURT,
    SHOAL_FISH_FLEE,
    SHOAL_FISH_LURE
} ShoalFishState;

// Debug overlay bits (primarily used by the Studio simulator).
enum {
    SHOAL_DBG_DEPTH     = 1u << 0,
    SHOAL_DBG_TERRAIN   = 1u << 1,
    SHOAL_DBG_VECTORS   = 1u << 2,
    SHOAL_DBG_DIRTY     = 1u << 3
};

typedef struct {
    int school_size;    // Base population; one additional bottom feeder is added.
    float cruise_speed; // Simulation units per second.
} ShoalConfig;
extern const ShoalConfig shoal_default_config;

typedef struct {
    float x, y, z, heading, lift, speed, phase, size, temperament;
    float turn_rate;
    float gape, swallow_left; // Jaw opening (0..1) and recovery time in seconds.
    float bend, pitch, effort; // Continuous spine curvature (-1..1), pitch, swim thrust.
    float breath_timer, graze_timer;
    float home_x, home_y, home_z;
    bool female, albino, holding;
    uint8_t state, resume_state;
    double next_goal;
    float goal_x, goal_y, goal_z;
    int species;
} ShoalFish;

typedef struct {
    float x, y, z, age;
    bool active;
    uint8_t eater; // One-based fish index while the pellet is drawn into its mouth.
    uint8_t kind;  // ShoalFoodKind
} ShoalFood;

typedef struct {
    float x, y, z, vy, radius;
    union { float phase; float surface_age; }; // Rise wobble or time since the film broke.
    float age;
    uint8_t kind;  // 0=diffuser, 1=plant pearling, 2=mouth bubble
    bool active, surfaced;
} ShoalBubble;

typedef struct {
    int16_t x, y;
    uint8_t density; // 0..255 glass micro-algae thickness
} ShoalAlgae;

enum { SHOAL_RECRUITS = 4, SHOAL_FRY_COUNT = 2, SHOAL_ECO_OBJECTS = 3 };
typedef enum {
    SHOAL_NEST_IDLE, SHOAL_NEST_COURT, SHOAL_NEST_EGGS, SHOAL_NEST_LARVAE, SHOAL_NEST_FRY
} ShoalNestStage;

typedef struct {
    ShoalFish residents[SHOAL_RECRUITS];
    ShoalNestStage stage;
    float age, together, cooldown;
    unsigned fed, parent[2], brood_size, resident_count;
} ShoalNursery;

typedef struct {
    ShoalNursery nurseries[SHOAL_MAX_SCENES];
    float sand_age, sand_rest, sand_x, sand_y;
    double last_knock;
    unsigned sifts, sand_fish, knocks;
    ShoalAlgae algae[SHOAL_ALGAE_SPOTS];
    unsigned algae_cleaned;
} ShoalEcology;

typedef struct {
    int16_t x0, x1, y0, y1;
    int16_t z_center, z_half;
    int16_t slope_q8; // Optional Y slope per pixel X (Q8)
} ShoalObstacle;

typedef struct {
    int16_t x, y, z;
    uint8_t plant_kind; // 0=ribbon grass, 1=java fern, 2=anemone, 3=sea fan
    uint8_t scale_q6;   // 64 = 1.0x
} ShoalPlantSpot;

typedef struct {
    char id[16];
    char label[12];
    ShoalWaterOptics optics;
    int16_t substrate_y[9]; // 9 height control points across X = 0..1024
    ShoalObstacle obstacles[4];
    uint8_t obstacle_count;
    ShoalPlantSpot plants[6];
    uint8_t plant_count;
    uint8_t default_stock;
    uint8_t fauna_flags;    // Bitmask of habitat-native wildlife
} ShoalHabitatSpec;

typedef struct {
    const uint8_t *blob;    // Raw SHL5 bytes
    size_t blob_size;
    const uint16_t *palette;
    const uint32_t *offsets;
    uint16_t tile_w, tile_h;
    uint8_t angles, phases, centers, flags;
    uint8_t preferred_layer, preferred_food;
    float cruise_factor, base_scale, body_flex;
    char id[16];
    char name[16];
    struct { uint8_t x, y; } lips[SHOAL_ANGLES - 3];
    bool loaded;
} ShoalSpeciesAsset;

enum { SHOAL_MAX_ANIM_PATCHES = 4 };

typedef struct {
    int16_t x, y, w, h;
    uint16_t frame_count;
    uint16_t flags;
    const uint8_t *palette; // 256 little-endian RGB565 words; patch payloads need not be aligned.
    const uint8_t *frames;   // frame_count * w * h 8-bit indices
} ShoalAnimPatch;

typedef struct {
    const uint8_t *blob;
    size_t blob_size;
    uint8_t patch_count;
    uint8_t fps_hz;
    ShoalAnimPatch patches[SHOAL_MAX_ANIM_PATCHES];
} ShoalAnim;

typedef struct {
    int16_t x, y, w, h;
    uint16_t frame_count;
} ShoalAnimPatchMeta;

typedef struct {
    uint8_t patch_count;
    uint8_t fps_hz;
    ShoalAnimPatchMeta patches[SHOAL_MAX_ANIM_PATCHES];
} ShoalAnimMeta;

typedef struct {
    ShoalConfig config;
    ShoalEcology ecology;
    ShoalFauna fauna;
    ShoalLife life;
    ShoalFish fish[SHOAL_MAX_FISH];
    ShoalFood food[SHOAL_MAX_FOOD];
    ShoalBubble bubbles[SHOAL_MAX_BUBBLES];
    struct { int16_t x, y; } motes[SHOAL_MOTES];
    double time, next_school_goal;
    float school_x, school_y, school_z;
    float group_x[SHOAL_MAX_SPECIES], group_y[SHOAL_MAX_SPECIES], group_z[SHOAL_MAX_SPECIES];
    double group_next_goal[SHOAL_MAX_SPECIES];
    float ripple_x, ripple_y, ripple_age;
    unsigned count, meals, rng;
    int scene, stock, mode;
    int scene_count, stock_count, species_count;
    float scare_x, scare_y, scare_age, challenge_left;
    unsigned challenge_meals;
    // v2 ecological & interactive controls
    ShoalLightMode light_mode;
    float day_phase;
    float current_scale;
    uint8_t food_kind;
    bool diffuser_on;
    bool algae_enabled;
    bool lure_active;
    float lure_x, lure_y;
    uint8_t debug_overlay;
    bool hud_hidden;
    bool v2_optics;       // Enabled for full v2 underwater fusion; legacy tests stay deterministic
    bool diorama_3d;      // True when 3-layer 3D glass aquarium dioramas (mid.lay + fore.lay) are active
    float cam_x, cam_y;   // Smoothed 3D parallax camera angle in [-1, +1] (0 = dead center)
    float cam_target_x, cam_target_y;
    bool parallax_auto;   // Continuous smooth 3D camera sway (off = max-FPS retained mode)
    ShoalAnimMeta anim_meta[SHOAL_MAX_SCENES]; // Metadata for loaded SHAN real-video cinemagraph patches
} Shoal;

typedef struct {
    const uint8_t *blob;          // Raw SHLY RLE layer bytes
    size_t blob_size;
    const uint8_t *row_offsets;   // height + 1 little-endian 32-bit stream offsets
    const uint8_t *stream;        // RLE span stream
    uint16_t width;
    uint16_t height;
    int16_t z_plane;              // World Z depth of this physical diorama plane (0=mid, +105=fore)
    uint8_t tile_mask[28];        // 22 x 10 tiles cover the maximum 1408 x 600 layer.
} ShoalLayer;

typedef struct {
    const uint16_t *pixels;       // Raw 1024x600 or wide 1120x600 RGB565 far backdrop plate
    const uint8_t *mask;          // Legacy 1-bit foreground mask (optional if depth_map/layers present)
    const uint8_t *depth_map;     // v2 1024x600 soft depth+alpha map: hi4=layer(0..15), lo4=alpha(0..15)
    const uint16_t *lit_pixels;   // Optional circadian-graded 1024x600 RGB565 far viewport plate
    const ShoalHabitatSpec *spec; // Optional v2/v3 habitat metadata & optics
    const uint8_t *occ_tiles;     // Optional maximum occluding layer per tile, in row-major order.
    uint16_t plate_w;             // 0 or 1024 = standard; 1120 = wide 3D parallax plate
    ShoalLayer mid_layer;         // v3 physical midground hardscape (z = 0, SHLY RLE)
    ShoalLayer fore_layer;        // v3 physical foreground glass frame (z = +105, SHLY RLE)
    ShoalAnim anim;               // Real-video cinemagraph looping patches (anim.shn, SHAN)
} ShoalBackdrop;

typedef struct {
    ShoalBackdrop scenes[SHOAL_MAX_SCENES];
    const uint8_t *atlas; // Legacy SHL3/SHL4 multi-species atlas (fallback/compat)
    ShoalSpeciesAsset species[SHOAL_MAX_SPECIES];
    int scene_count;
    int species_count;
    int stock_count;
    bool has_v2_pack;
} ShoalAssets;

void shoal_init(Shoal *world, uint32_t seed, const ShoalConfig *config);
// Bind loaded v2 asset pack metadata (scenes, species, stocks, optics) to world state.
void shoal_bind_assets(Shoal *world, const ShoalAssets *assets);
// Fixed step in seconds; both frontends use 1/60.
void shoal_step(Shoal *world, float dt);
bool shoal_atlas_valid(const uint8_t *bytes, size_t size);
bool shoal_species_valid(const uint8_t *bytes, size_t size);
void shoal_cycle_scene(Shoal *world);
void shoal_set_scene(Shoal *world, int scene);
void shoal_cycle_stock(Shoal *world);
void shoal_set_stock(Shoal *world, int stock);
void shoal_cycle_mode(Shoal *world);
void shoal_set_mode(Shoal *world, int mode);
void shoal_cycle_food_kind(Shoal *world);
void shoal_cycle_light_mode(Shoal *world);
void shoal_startle(Shoal *world, int x, int y);
void shoal_tap(Shoal *world, int x, int y);
void shoal_pointer_lure(Shoal *world, int x, int y, bool active);
void shoal_fish_screen_position(const Shoal *world, const ShoalFish *fish, int *x, int *y);
void shoal_set_camera(Shoal *world, float cam_x, float cam_y);
void shoal_set_parallax_auto(Shoal *world, bool enabled);
void shoal_feed(Shoal *world, int screen_x, int screen_y);
void shoal_feed_kind(Shoal *world, int screen_x, int screen_y, ShoalFoodKind kind);
bool shoal_spawn_fish(Shoal *world, int species);
bool shoal_remove_fish(Shoal *world, unsigned index);
bool shoal_trigger_breed(Shoal *world);
void shoal_emit_bubble(Shoal *world, float x, float y, float z, float radius, uint8_t kind);
// RGB565. pixels already points to the clip's top left; stride is in pixels.
void shoal_render(const Shoal *world, const ShoalAssets *assets, uint16_t *pixels, int stride,
                  int x, int y, int w, int h);
// Draw onto a clip already filled with the current scene's RGB565 background.
void shoal_render_overlays(const Shoal *world, const ShoalAssets *assets, uint16_t *pixels,
                           int stride, int x, int y, int w, int h);
