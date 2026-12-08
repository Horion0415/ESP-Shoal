// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    SHOAL_LIGHT_AUTO = 0,
    SHOAL_LIGHT_DAWN,
    SHOAL_LIGHT_DAY,
    SHOAL_LIGHT_DUSK,
    SHOAL_LIGHT_NIGHT,
    SHOAL_LIGHT_MODES
} ShoalLightMode;

typedef struct {
    uint8_t ambient[3];     // Water transmission tint (0..255, 255 = neutral)
    uint8_t fog[3];         // Deep water scattering color (RGB888)
    uint8_t fog_strength;   // 0..255 depth haze multiplier
    uint8_t caustic_power;  // 0..255 underwater caustic intensity
    uint8_t sun_power;      // 0..255 overhead light gradient strength
    int8_t sun_dx;          // Shadow horizontal offset per 64px height (-32..32)
    uint16_t caustic_top;   // Upper Y of substrate/rock caustic zone
    uint16_t caustic_bot;   // Lower Y of substrate/rock caustic zone
    int8_t current_vx;      // Prevailing water current (-32..32)
    uint8_t is_marine;      // 0 = freshwater, 1 = marine coral reef
    int16_t diffuser_x;     // Air stone / bubble stream anchor X (<=0 disables)
    int16_t diffuser_y;     // Air stone / bubble stream anchor Y
} ShoalWaterOptics;

typedef struct {
    uint8_t r_gain;         // 0..255 circadian channel gain (128 = 1.0x)
    uint8_t g_gain;
    uint8_t b_gain;
    uint8_t fog_r, fog_g, fog_b;
    uint8_t caustic_scale;  // 0..255 (dim at night, vivid at noon)
    uint8_t night_factor;   // 0..255 (0 = day, 255 = deep moonlight)
} ShoalLightingState;

// Initialize the deterministic 128x128 seamless Voronoi caustic network table.
void shoal_optics_init(void);

// Built-in optics profiles for stock habitats (0=wood, 1=river, 2=blackwater, 3=reef).
const ShoalWaterOptics *shoal_optics_preset(int scene);

// Evaluate smooth circadian lighting state from mode and normalized day_phase [0, 1).
ShoalLightingState shoal_optics_lighting(const ShoalWaterOptics *optics,
                                         ShoalLightMode mode, float day_phase);

// Sample local background RGB888 bounce color around (cx, cy) from a 1024x600 RGB565 plate.
void shoal_optics_sample_env(const uint16_t *plate, int cx, int cy, uint8_t out_rgb[3]);

// Bake a 256-color (or smaller) RGB565 sprite palette into SRAM with full water physics:
// ambient transmission, Beer-Lambert red-first absorption, depth fog, local bounce coupling,
// vertical illumination gradient, circadian color temperature, and optional albino morph.
void shoal_optics_bake_palette(const uint16_t *raw_pal, uint16_t *lit_pal, int count,
                               const ShoalWaterOptics *optics,
                               const ShoalLightingState *light,
                               const uint8_t env_rgb[3],
                               float z, float y, bool albino);

// Fast SWAR RGB565 blend (alpha 0..15; 0=bg, 15=fg).
static inline uint16_t shoal_blend565(uint16_t fg, uint16_t bg, unsigned a)
{
    if (a >= 15)
        return fg;
    if (a == 0)
        return bg;
    uint32_t f = ((uint32_t)fg | ((uint32_t)fg << 16)) & 0x07e0f81fu;
    uint32_t b = ((uint32_t)bg | ((uint32_t)bg << 16)) & 0x07e0f81fu;
    uint32_t res = ((f * a + b * (16u - a)) >> 4) & 0x07e0f81fu;
    return (uint16_t)(res | (res >> 16));
}

// Fast RGB565 brightness/exposure scaling (gain in Q7: 128 = 1.0x, >128 brightens, <128 darkens).
static inline uint16_t shoal_expose565(uint16_t base, int gain)
{
    int r = (((base >> 11) & 31) * gain + 64) >> 7;
    int g = (((base >> 5) & 63) * gain + 64) >> 7;
    int b = ((base & 31) * gain + 64) >> 7;
    if (r > 31) r = 31;
    if (g > 63) g = 63;
    if (b > 31) b = 31;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

// Soft tinted underwater shadow darkening (strength 0..15; preserves underlying sand texture).
static inline uint16_t shoal_shadow565(uint16_t dst, unsigned strength, uint16_t tint)
{
    if (!strength)
        return dst;
    return shoal_blend565(tint, dst, strength);
}

// Exposed 128x128 seamless Voronoi caustic LUT (resides in internal DRAM on ESP32).
extern uint8_t shoal_caustic_lut[128 * 128];

// Evaluate dual-layer scrolling underwater caustic intensity (0..255) at screen (x, y) & time_tick (60Hz).
// Static inline eliminates cross-TU function-call overhead in pixel inner loops; 100% clip-exact.
static inline uint8_t shoal_optics_caustic_at(int x, int y, uint32_t tick60, int current_vx)
{
    int drift = (int)((tick60 * (uint32_t)(current_vx > 0 ? current_vx + 10 : 12)) >> 5);
    int drift2 = (int)((tick60 * 11u) >> 5);
    int u1 = ((x >> 1) + drift + (y >> 3)) & 127;
    int v1 = (y + (drift2 >> 1)) & 127;
    int u2 = (((x * 3) >> 2) - drift2 - (y >> 2)) & 127;
    int v2 = (((y * 5) >> 2) + (drift >> 1)) & 127;
    unsigned a = shoal_caustic_lut[(v1 << 7) | u1];
    unsigned b = shoal_caustic_lut[(v2 << 7) | u2];
    unsigned combined = ((a * b) >> 7) + ((a + b) >> 2);
    return (uint8_t)(combined > 255u ? 255u : combined);
}

// Fast inline volumetric underwater God-Ray shaft intensity (0..255) at screen (x, y) & 60Hz tick.
// Used both on water volume and on swimming fish so creatures visibly glow as they cross sunbeams!
static inline uint8_t shoal_optics_godray_at(int x, int y, uint32_t tick60, int scene)
{
    if (y > 460)
        return 0;
    // Gentle diagonal sunbeam angle per habitat; sways slowly in sync with surface waves
    int slope = (scene == 2) ? 32 : 84; // Q8 horizontal skew per pixel Y
    int sway = (int)shoal_caustic_lut[((tick60 >> 2) & 127u)] >> 3; // 0..31 slow organic drift
    int u = x - ((y * slope) >> 8) - sway;
    // Three spaced overhead sunlight beams across the tank
    int d0 = u - 260; if (d0 < 0) d0 = -d0;
    int d1 = u - 540; if (d1 < 0) d1 = -d1;
    int d2 = u - 800; if (d2 < 0) d2 = -d2;
    int d = d0 < d1 ? d0 : d1;
    if (d2 < d) d = d2;
    if (d >= 72)
        return 0;
    int beam = (72 - d) * 3; // 0..216
    int vfade = (460 - y) * 256 / 460;
    int val = (beam * vfade) >> 8;
    return (uint8_t)(val > 255 ? 255 : val);
}

// Grade a row range [y0, y1) of raw 1024x600 RGB565 plate into lit_plate using circadian lighting.
// Can be run incrementally (e.g., 30 rows/frame) for zero frame spikes on S31/P4.
void shoal_optics_grade_plate_rows(const uint16_t *raw_plate, uint16_t *lit_plate,
                                   int y0, int y1, const ShoalLightingState *light);
