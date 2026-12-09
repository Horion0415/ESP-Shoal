// SPDX-License-Identifier: Apache-2.0
#include "shoal_optics.h"
#include <math.h>
#include <stddef.h>
#ifdef ESP_PLATFORM
#include "esp_attr.h"
#define SHOAL_IRAM IRAM_ATTR
#define SHOAL_DRAM DRAM_ATTR
#else
#define SHOAL_IRAM
#define SHOAL_DRAM
#endif

enum { CAUSTIC_SIZE = 128, CAUSTIC_MASK = 127, CAUSTIC_SEEDS = 14 };

SHOAL_DRAM uint8_t shoal_caustic_lut[CAUSTIC_SIZE * CAUSTIC_SIZE];
SHOAL_DRAM uint16_t shoal_persp_scale[168];
static bool s_optics_ready;

static const ShoalWaterOptics s_presets[4] = {
    // 0: Planted Driftwood (lush emerald-warm nature aquarium)
    {
        .ambient = {228, 246, 214},
        .fog = {24, 78, 56},
        .fog_strength = 135,
        .caustic_power = 155,
        .sun_power = 148,
        .sun_dx = 12,
        .caustic_top = 460,
        .caustic_bot = 598,
        .current_vx = 10,
        .is_marine = 0,
        .diffuser_x = 92,
        .diffuser_y = 532,
    },
    // 1: White-Sand Riverbank (bright sunlit crystal stream)
    {
        .ambient = {230, 248, 255},
        .fog = {68, 146, 168},
        .fog_strength = 155,
        .caustic_power = 215,
        .sun_power = 175,
        .sun_dx = 16,
        .caustic_top = 120,
        .caustic_bot = 598,
        .current_vx = 14,
        .is_marine = 0,
        .diffuser_x = 955,
        .diffuser_y = 485,
    },
    // 2: Tannin Blackwater (warm amber-tea biotope)
    {
        .ambient = {244, 184, 114},
        .fog = {64, 42, 16},
        .fog_strength = 185,
        .caustic_power = 115,
        .sun_power = 138,
        .sun_dx = -6,
        .caustic_top = 385,
        .caustic_bot = 596,
        .current_vx = 6,
        .is_marine = 0,
        .diffuser_x = 128,
        .diffuser_y = 540,
    },
    // 3: Tropical Coral Reef (vibrant azure marine exhibit)
    {
        .ambient = {212, 242, 255},
        .fog = {16, 98, 146},
        .fog_strength = 148,
        .caustic_power = 225,
        .sun_power = 190,
        .sun_dx = 10,
        .caustic_top = 260,
        .caustic_bot = 598,
        .current_vx = 12,
        .is_marine = 1,
        .diffuser_x = 920,
        .diffuser_y = 515,
    },
};

static const uint16_t s_albino_ramp[32] = {
    0x5125, 0x5946, 0x6186, 0x71c7, 0x7a08, 0x8248, 0x8a89, 0x92ca,
    0xa30b, 0xab4c, 0xabad, 0xb3ee, 0xbc2f, 0xbc70, 0xc4b1, 0xc4d1,
    0xcd12, 0xd553, 0xd573, 0xddb4, 0xddd4, 0xe5f5, 0xe615, 0xe656,
    0xee77, 0xeeb7, 0xf6d8, 0xf6f8, 0xf719, 0xff5a, 0xff7a, 0xff9b,
};

static inline int clampi(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

void shoal_optics_init(void)
{
    if (s_optics_ready)
        return;
    // Stratified toroidal seed points produce organic, non-clumped underwater caustic filaments.
    static const uint8_t sx[CAUSTIC_SEEDS] = {
        11, 43, 79, 112, 24, 62, 96, 15, 51, 88, 119, 34, 71, 106
    };
    static const uint8_t sy[CAUSTIC_SEEDS] = {
        14, 9, 19, 27, 46, 39, 53, 78, 72, 85, 68, 108, 116, 102
    };
    for (int y = 0; y < CAUSTIC_SIZE; ++y) {
        for (int x = 0; x < CAUSTIC_SIZE; ++x) {
            float d1 = 1e9f, d2 = 1e9f;
            for (int k = 0; k < CAUSTIC_SEEDS; ++k) {
                int dx = x - sx[k];
                if (dx > 64) dx -= 128;
                else if (dx < -64) dx += 128;
                int dy = y - sy[k];
                if (dy > 64) dy -= 128;
                else if (dy < -64) dy += 128;
                float d = sqrtf((float)(dx * dx + dy * dy));
                if (d < d1) {
                    d2 = d1;
                    d1 = d;
                } else if (d < d2) {
                    d2 = d;
                }
            }
            // Voronoi cell boundaries (d2 - d1 -> 0) form crisp luminous caustic ridges.
            float edge = (d2 - d1) * (1.0f / 5.4f);
            float ridge = expf(-(edge * edge));
            // Add subtle secondary shimmer inside cells.
            float soft = expf(-((d1 * (1.0f / 22.0f)) * (d1 * (1.0f / 22.0f)))) * 0.16f;
            int val = (int)(clampf(ridge * 0.92f + soft, 0.0f, 1.0f) * 255.0f + 0.5f);
            shoal_caustic_lut[y * CAUSTIC_SIZE + x] = (uint8_t)val;
        }
    }
    // Precompute 3D perspective floor reciprocal scale (y = 432..599 -> far tight, near wide!)
    for (int ry = 0; ry < 168; ++ry) {
        float depth = 0.52f + ((float)ry / 167.0f) * 0.92f; // 0.52 (far sand) .. 1.44 (front glass sand)
        shoal_persp_scale[ry] = (uint16_t)(256.0f / depth + 0.5f);
    }
    s_optics_ready = true;
}

const ShoalWaterOptics *shoal_optics_preset(int scene)
{
    if (scene < 0 || scene >= 4)
        scene = 0;
    return &s_presets[scene];
}

static uint8_t lerp_u8(int a, int b, float t)
{
    return (uint8_t)clampi((int)(a + (b - a) * t + 0.5f), 0, 255);
}

ShoalLightingState shoal_optics_lighting(const ShoalWaterOptics *optics,
                                         ShoalLightMode mode, float day_phase)
{
    static const ShoalWaterOptics *s_copt;
    static ShoalLightMode s_cmode;
    static float s_cphase;
    static ShoalLightingState s_cout;
    static bool s_cvalid;
    if (s_cvalid && s_copt == optics && s_cmode == mode &&
        (mode != SHOAL_LIGHT_AUTO || s_cphase == day_phase))
        return s_cout;

    // Anchor keyframes (gains in Q7 where 128 = 1.0x):
    // 0: Dawn (warm rose-gold), 1: Day (neutral bright), 2: Dusk (amber-copper), 3: Night (deep moonlight blue)
    static const int k_r[4] = {134, 128, 138, 66};
    static const int k_g[4] = {118, 128, 108, 86};
    static const int k_b[4] = {104, 128, 90, 126};
    static const int k_caustic[4] = {155, 255, 145, 72};
    static const int k_night[4] = {55, 0, 75, 235};

    float phase = day_phase;
    if (mode == SHOAL_LIGHT_DAWN) phase = 0.0f;
    else if (mode == SHOAL_LIGHT_DAY) phase = 0.25f;
    else if (mode == SHOAL_LIGHT_DUSK) phase = 0.50f;
    else if (mode == SHOAL_LIGHT_NIGHT) phase = 0.75f;
    else {
        phase = fmodf(phase, 1.0f);
        if (phase < 0.0f) phase += 1.0f;
    }

    float scaled = phase * 4.0f;
    int i0 = ((int)scaled) & 3;
    int i1 = (i0 + 1) & 3;
    float f = scaled - floorf(scaled);
    // Smoothstep transition between circadian phases
    float s = f * f * (3.0f - 2.0f * f);

    ShoalLightingState out;
    out.r_gain = lerp_u8(k_r[i0], k_r[i1], s);
    out.g_gain = lerp_u8(k_g[i0], k_g[i1], s);
    out.b_gain = lerp_u8(k_b[i0], k_b[i1], s);
    out.caustic_scale = lerp_u8(k_caustic[i0], k_caustic[i1], s);
    out.night_factor = lerp_u8(k_night[i0], k_night[i1], s);

    // Modulate habitat fog color with circadian lighting
    out.fog_r = (uint8_t)clampi((optics->fog[0] * out.r_gain) >> 7, 4, 240);
    out.fog_g = (uint8_t)clampi((optics->fog[1] * out.g_gain) >> 7, 6, 240);
    out.fog_b = (uint8_t)clampi((optics->fog[2] * out.b_gain) >> 7, 8, 248);
    s_copt = optics; s_cmode = mode; s_cphase = day_phase; s_cout = out; s_cvalid = true;
    return out;
}

void shoal_optics_sample_env_wide(const uint16_t *plate, int plate_w, int src_ox,
                                  int cx, int cy, uint8_t out_rgb[3])
{
    if (!plate) {
        out_rgb[0] = 64;
        out_rgb[1] = 112;
        out_rgb[2] = 96;
        return;
    }
    if (plate_w < 1024)
        plate_w = 1024;
    static const int ox[4] = {-26, 26, 0, 0};
    static const int oy[4] = {0, 0, -18, 22};
    int sr = 0, sg = 0, sb = 0;
    for (int k = 0; k < 4; ++k) {
        int px = clampi(cx + src_ox + ox[k], 0, plate_w - 1);
        int py = clampi(cy + oy[k], 0, 599);
        uint16_t c = plate[py * plate_w + px];
        sr += ((c >> 11) & 31) << 3;
        sg += ((c >> 5) & 63) << 2;
        sb += (c & 31) << 3;
    }
    out_rgb[0] = (uint8_t)(sr >> 2);
    out_rgb[1] = (uint8_t)(sg >> 2);
    out_rgb[2] = (uint8_t)(sb >> 2);
}

void shoal_optics_sample_env(const uint16_t *plate, int cx, int cy, uint8_t out_rgb[3])
{
    shoal_optics_sample_env_wide(plate, 1024, 0, cx, cy, out_rgb);
}

static void bake_palette(const uint16_t *raw_pal, uint16_t *lit_pal, int count,
                         const ShoalWaterOptics *optics, const ShoalLightingState *light,
                         const uint8_t env_rgb[3], float z, float y, bool albino, bool fish)
{
    // Depth distance d in [0, 1]: 0 = right at front glass (z=+152), 1 = back wall (z=-152).
    float d = clampf((140.0f - z) * (1.0f / 292.0f), 0.0f, 1.0f);
    // Vertical illumination: bright overhead surface light (1.09x) tapering naturally into shaded cavities (0.83x).
    float y_norm = clampf(y * (1.0f / 600.0f), 0.0f, 1.0f);
    float v_light = 1.09f - 0.25f * y_norm * (optics->sun_power * (1.0f / 255.0f));

    // Vivid foreground-to-deep 3D optical focus & aerial-perspective separation (far markings >=50% span)!
    float front_light = fish ? (1.f - d) * (1.f - light->night_factor / 255.f) : 0.f;
    v_light *= 1.f + 0.18f * front_light - 0.06f * d * d;
    float min_veil = optics->is_marine ? 0.105f : (optics->fog_strength > 165 ? 0.145f : 0.095f);
    min_veil *= 1.f - 0.78f * front_light;
    float fog_base = d * d * 0.56f + d * 0.44f;
    float fog_amt = clampf(min_veil + fog_base * (optics->fog_strength * (1.0f / 255.0f)) * 0.54f, 0.0f, 0.64f);
    float red_abs = 1.0f - d * (optics->is_marine ? 0.30f : 0.17f);

    // Combined multiplicative channel gains in Q8 (256 = 1.0x)
    int mul_r = (int)(optics->ambient[0] * (light->r_gain * (1.0f / 128.0f)) * v_light * red_abs + 0.5f);
    int mul_g = (int)(optics->ambient[1] * (light->g_gain * (1.0f / 128.0f)) * v_light + 0.5f);
    int mul_b = (int)(optics->ambient[2] * (light->b_gain * (1.0f / 128.0f)) * v_light + 0.5f);
    mul_r = clampi(mul_r, 40, 310);
    mul_g = clampi(mul_g, 48, 310);
    mul_b = clampi(mul_b, 56, 310);

    int env_w = 12 + (int)(d * 19.0f);
    int fog_w = ((int)(fog_amt * 256.0f + 0.5f) * 5) / 8;
    int desat = 6 + (int)(d * 22.0f);
    int backdrop_luma = (env_rgb[0] + 2 * env_rgb[1] + env_rgb[2]) / 4;
    int daylight_fill = 166 - (light->night_factor * 3) / 5 + (int)(64.f * front_light);
    if (!fish) {
        // Habitat sprites are pre-tinted. Over pale sand they need less fill light.
        int headroom = 255 - backdrop_luma;
        daylight_fill = ((32 + (headroom * 7) / 8) * (255 - light->night_factor)) / 255;
    }
    int fill = (int)((1.0f - 0.30f * d) * daylight_fill);
    int sat_keep = 256 - desat;
    int keep_w = 256 - fog_w - env_w;

    int add_r = light->fog_r * fog_w + env_rgb[0] * env_w;
    int add_g = light->fog_g * fog_w + env_rgb[1] * env_w;
    int add_b = light->fog_b * fog_w + env_rgb[2] * env_w;

    for (int i = 0; i < count; ++i) {
        uint16_t c = raw_pal[i];
        if (albino) {
            unsigned lum = 2u * (c >> 11) + 2u * ((c >> 5) & 63u) + (c & 31u);
            c = s_albino_ramp[(lum * 37u) >> 8]; // Exact fast /7 for lum in 0..220
        }
        int r5 = (c >> 11) & 31;
        int g6 = (c >> 5) & 63;
        int b5 = c & 31;
        int r = (r5 << 3) | (r5 >> 2);
        int g = (g6 << 2) | (g6 >> 4);
        int b = (b5 << 3) | (b5 >> 2);

        int lum = (r * 77 + g * 150 + b * 29) >> 8;
        r = (r * sat_keep + lum * desat) >> 8;
        g = (g * sat_keep + lum * desat) >> 8;
        b = (b * sat_keep + lum * desat) >> 8;

        // Keep dark shell bands and leaf edges in silhouette on brighter substrate.
        int lift = fill;
        if (!fish) {
            int contrast_weight = clampi(128 + 3 * (lum - backdrop_luma), 0, 256);
            lift = (fill * contrast_weight) >> 8;
        }
        r += (r * (255 - r) * lift) >> 16;
        g += (g * (255 - g) * lift) >> 16;
        b += (b * (255 - b) * lift) >> 16;

        // Apply water ambient + circadian light
        r = (r * mul_r) >> 8;
        g = (g * mul_g) >> 8;
        b = (b * mul_b) >> 8;

        // Mix with underwater depth fog (black-level veil) and local ambient bounce
        r = (r * keep_w + add_r + 128) >> 8;
        g = (g * keep_w + add_g + 128) >> 8;
        b = (b * keep_w + add_b + 128) >> 8;

        if ((unsigned)r > 255u) r = r < 0 ? 0 : 255;
        if ((unsigned)g > 255u) g = g < 0 ? 0 : 255;
        if ((unsigned)b > 255u) b = b < 0 ? 0 : 255;
        lit_pal[i] = (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
    }
}

void shoal_optics_bake_palette(const uint16_t *raw_pal, uint16_t *lit_pal, int count,
                               const ShoalWaterOptics *optics,
                               const ShoalLightingState *light,
                               const uint8_t env_rgb[3],
                               float z, float y, bool albino)
{
    bake_palette(raw_pal, lit_pal, count, optics, light, env_rgb, z, y, albino, false);
}

void shoal_optics_bake_fish_palette(const uint16_t *raw_pal, uint16_t *lit_pal, int count,
                                    const ShoalWaterOptics *optics, const ShoalLightingState *light,
                                    const uint8_t env_rgb[3], float z, float y, bool albino)
{
    bake_palette(raw_pal, lit_pal, count, optics, light, env_rgb, z, y, albino, true);
}

SHOAL_IRAM void shoal_optics_grade_plate_rows_wide(const uint16_t *raw_plate, int plate_w, int src_ox,
                                                   uint16_t *lit_plate, int y0, int y1,
                                                   const ShoalLightingState *light)
{
    if (!raw_plate || !lit_plate)
        return;
    if (plate_w < 1024)
        plate_w = 1024;
    if (src_ox < 0) src_ox = 0;
    if (src_ox > plate_w - 1024) src_ox = plate_w - 1024;
    if (y0 < 0) y0 = 0;
    if (y1 > 600) y1 = 600;
    if (y0 >= y1)
        return;

    // Fast 32/64-entry channel LUTs avoid any per-pixel multiply!
    uint16_t r_lut[32], g_lut[64], b_lut[32];
    int rg = light->r_gain, gg = light->g_gain, bg = light->b_gain;
    // At night, add subtle deep moonlight lift to dark blues so tank stays luminous and moody.
    int night_b_lift = light->night_factor >> 5;
    for (int i = 0; i < 32; ++i) {
        int rv = clampi((i * rg + 64) >> 7, 0, 31);
        int bv = clampi(((i * bg + 64) >> 7) + ((i < 16 ? night_b_lift * i / 16 : night_b_lift) >> 2), 0, 31);
        r_lut[i] = (uint16_t)(rv << 11);
        b_lut[i] = (uint16_t)bv;
    }
    for (int i = 0; i < 64; ++i) {
        int gv = clampi((i * gg + 64) >> 7, 0, 63);
        g_lut[i] = (uint16_t)(gv << 5);
    }

    for (int y = y0; y < y1; ++y) {
        const uint16_t *src = raw_plate + (size_t)y * (size_t)plate_w + src_ox;
        uint16_t *dst = lit_plate + (size_t)y * 1024;
        for (int x = 0; x < 1024; ++x) {
            uint16_t c = src[x];
            dst[x] = r_lut[c >> 11] | g_lut[(c >> 5) & 63] | b_lut[c & 31];
        }
    }
}

SHOAL_IRAM void shoal_optics_grade_plate_rows(const uint16_t *raw_plate, uint16_t *lit_plate,
                                              int y0, int y1, const ShoalLightingState *light)
{
    shoal_optics_grade_plate_rows_wide(raw_plate, 1024, 0, lit_plate, y0, y1, light);
}
