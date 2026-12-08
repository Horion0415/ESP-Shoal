// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "shoal_life.h"
#include "shoal_fauna.h"

enum {
    SHOAL_WIDTH = 1024,
    SHOAL_HEIGHT = 600,
    SHOAL_MAX_FISH = 16,
    SHOAL_MAX_FOOD = 16,
    SHOAL_MOTES = 22,
    SHOAL_ATLAS_W = 120,
    SHOAL_ATLAS_H = 64,
    SHOAL_ANGLES = 11,
    SHOAL_PHASES = 8,
    SHOAL_SPECIES = 6,
    SHOAL_SCENES = 3,
    SHOAL_STOCKS = 7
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
    bool female, albino;
    double next_goal;
    float goal_x, goal_y, goal_z;
    int species;
} ShoalFish;
typedef struct {
    float x, y, z, age;
    bool active;
    uint8_t eater; // One-based fish index while the pellet is drawn into its mouth.
} ShoalFood;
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
    ShoalNursery nurseries[SHOAL_SCENES];
    float sand_age, sand_rest, sand_x, sand_y;
    double last_knock;
    unsigned sifts, sand_fish, knocks;
} ShoalEcology;
typedef struct {
    ShoalConfig config;
    ShoalEcology ecology;
    ShoalFauna fauna;
    ShoalLife life;
    ShoalFish fish[SHOAL_MAX_FISH];
    ShoalFood food[SHOAL_MAX_FOOD];
    struct { int16_t x, y; } motes[SHOAL_MOTES];
    double time, next_school_goal;
    float school_x, school_y, school_z;
    float ripple_x, ripple_y, ripple_age;
    unsigned count, meals, rng;
    int scene, stock, mode;
    float scare_x, scare_y, scare_age, challenge_left;
    unsigned challenge_meals;
} Shoal;
typedef struct {
    const uint16_t *pixels;
    const uint8_t *mask;
} ShoalBackdrop;

typedef struct {
    ShoalBackdrop scenes[SHOAL_SCENES];
    const uint8_t *atlas;
} ShoalAssets;
void shoal_init(Shoal *world, uint32_t seed, const ShoalConfig *config);
// Fixed step in seconds; both frontends use 1/60.
void shoal_step(Shoal *world, float dt);
bool shoal_atlas_valid(const uint8_t *bytes, size_t size);
void shoal_cycle_scene(Shoal *world);
void shoal_cycle_stock(Shoal *world);
void shoal_cycle_mode(Shoal *world);
void shoal_startle(Shoal *world, int x, int y);
void shoal_tap(Shoal *world, int x, int y);
void shoal_feed(Shoal *world, int screen_x, int screen_y);
// RGB565. pixels already points to the clip's top left; stride is in pixels.
void shoal_render(const Shoal *world, const ShoalAssets *assets, uint16_t *pixels, int stride,
                  int x, int y, int w, int h);
// Draw onto a clip already filled with the current scene's RGB565 background.
void shoal_render_overlays(const Shoal *world, const ShoalAssets *assets, uint16_t *pixels,
                           int stride, int x, int y, int w, int h);
