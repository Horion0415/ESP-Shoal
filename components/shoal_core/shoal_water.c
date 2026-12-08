// SPDX-License-Identifier: Apache-2.0
#include "shoal_water.h"
#include "shoal_optics.h"

#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_attr.h"
#define SHOAL_IRAM IRAM_ATTR
#else
#define SHOAL_IRAM
#endif

typedef struct {
    int16_t x, y, w, h;
    uint32_t offset;
} LeafPose;

typedef struct {
    int16_t x, y, w, h;
    const uint16_t *rows;
    const uint8_t *map;
} LightMap;

#include "shoal_water_data.inc"

static const int8_t sine[256] = {
    0, 3, 6, 9, 12, 16, 19, 22, 25, 28, 31, 34, 37, 40, 43, 46,
    49, 51, 54, 57, 60, 63, 65, 68, 71, 73, 76, 78, 81, 83, 85, 88,
    90, 92, 94, 96, 98, 100, 102, 104, 106, 107, 109, 111, 112, 113, 115, 116,
    117, 118, 120, 121, 122, 122, 123, 124, 125, 125, 126, 126, 126, 127, 127, 127,
    127, 127, 127, 127, 126, 126, 126, 125, 125, 124, 123, 122, 122, 121, 120, 118,
    117, 116, 115, 113, 112, 111, 109, 107, 106, 104, 102, 100, 98, 96, 94, 92,
    90, 88, 85, 83, 81, 78, 76, 73, 71, 68, 65, 63, 60, 57, 54, 51,
    49, 46, 43, 40, 37, 34, 31, 28, 25, 22, 19, 16, 12, 9, 6, 3,
    0, -3, -6, -9, -12, -16, -19, -22, -25, -28, -31, -34, -37, -40, -43, -46,
    -49, -51, -54, -57, -60, -63, -65, -68, -71, -73, -76, -78, -81, -83, -85, -88,
    -90, -92, -94, -96, -98, -100, -102, -104, -106, -107, -109, -111, -112, -113, -115, -116,
    -117, -118, -120, -121, -122, -122, -123, -124, -125, -125, -126, -126, -126, -127, -127, -127,
    -127, -127, -127, -127, -126, -126, -126, -125, -125, -124, -123, -122, -122, -121, -120, -118,
    -117, -116, -115, -113, -112, -111, -109, -107, -106, -104, -102, -100, -98, -96, -94, -92,
    -90, -88, -85, -83, -81, -78, -76, -73, -71, -68, -65, -63, -60, -57, -54, -51,
    -49, -46, -43, -40, -37, -34, -31, -28, -25, -22, -19, -16, -12, -9, -6, -3,
};

typedef struct {
    uint16_t *out;
    int stride, left, top, right, bottom;
} WaterClip;

typedef struct {
    int a, b, c;
} LightLevels;

static int imin(int a, int b) { return a < b ? a : b; }
static int imax(int a, int b) { return a > b ? a : b; }

static unsigned water_tick(const Shoal *s)
{
    return (unsigned)(uint64_t)(s->time * 60.0 + .5);
}

// Smooth 60Hz continuous wave phase (eliminates the 15Hz turnaround stutter from v1).
static unsigned phase_smooth(unsigned tick, unsigned i, unsigned scene, float current_scale)
{
    unsigned scaled = (unsigned)(tick * (current_scale > 0.1f ? current_scale : 1.0f));
    return (scaled >> 1) + 43u * i + 29u * scene;
}

static int wave(unsigned t)
{
    return sine[t & 255];
}

// A damped disturbance reaches nearby leaves and illuminated surfaces at different times.
static int ripple_at(const Shoal *s, int x, int y)
{
    if (s->ripple_age >= 2.4f) return 0;
    int dx = (int)s->ripple_x - x, dy = (int)s->ripple_y - y;
    dx = imax(dx, -dx);
    dy = imax(dy, -dy);
    int distance = imax(dx, dy) + 3 * imin(dx, dy) / 8;
    if (distance >= 320) return 0;
    int t = (int)(s->ripple_age * 30) - distance / 8;
    if (t <= 0 || t >= 32) return 0;
    return wave((unsigned)t * 13) * (32 - t) * (320 - distance) / (32 * 320);
}

static int leaf_frame(const Shoal *s, unsigned i, unsigned p)
{
    if (s->scene >= SHOAL_SCENES)
        return 6;
    // Slow primary current + secondary tip harmonic at smooth 30/60Hz cadence.
    int bend = 5 * wave((p * 3) >> 1) + wave(((p * 5) >> 1) + 57);
    if (s->ripple_age < 2.4f) {
        const LeafPose *blade = &leaf_poses[s->scene][i][12];
        bend += 3 * ripple_at(s, blade->x + blade->w / 2, blade->y + blade->h / 2);
    }
    return imax(0, imin(12, 6 + (bend + (bend < 0 ? -63 : 63)) / 127));
}

static LightLevels light_levels(const Shoal *s, unsigned p, unsigned i)
{
    unsigned scene = (unsigned)s->scene;
    int strength = scene == 1 ? 18 : scene == 0 ? 14 : scene == 3 ? 20 : 12;
    if (i == 5 && scene != 1) strength -= 2;
    const ShoalWaterOptics *opt = shoal_optics_preset(s->scene);
    ShoalLightingState ls = shoal_optics_lighting(opt, s->light_mode, s->day_phase);
    strength = (strength * (int)ls.caustic_scale + 128) >> 8;
    if (strength < 4) strength = 4;

    LightLevels l;
    l.a = (3 * wave(p + 17) + wave(((p * 3) >> 1) + 81)) * strength / 508;
    l.b = (3 * wave(p - 61) + wave(((p * 3) >> 1) + 31)) * strength / 508;
    l.c = (3 * wave(p - 124) + wave(((p * 3) >> 1) - 35)) * strength / 508;
    if (s->ripple_age < 2.4f && scene < SHOAL_SCENES) {
        const LightMap *m = &material_lights[scene][i - 3];
        int y = m->y + m->h / 2;
        l.a += ripple_at(s, m->x, y) / 8;
        l.b += ripple_at(s, m->x + m->w / 2, y) / 8;
        l.c += ripple_at(s, m->x + m->w, y) / 8;
    }
    return l;
}

static uint32_t light_key(LightLevels l, unsigned tick_step)
{
    return (unsigned)(l.a + 32) | ((unsigned)(l.b + 32) << 6) |
           ((unsigned)(l.c + 32) << 12) | ((tick_step & 0x3fffu) << 18);
}

// Reef and custom habitats use three compact sunlit sand & meniscus caustic zones (low dirty bandwidth!).
static const struct { int16_t x, y, w, h; } s_custom_light_boxes[3] = {
    {310, 468, 380, 118}, // Central sunlit coral sand canyon
    {220, 0, 580, 44},    // Overhead turquoise surface wave meniscus
    {380, 382, 240, 86},  // Mid-canyon bright sand corridor
};

void shoal_water_footprints(const Shoal *s, ShoalFootprint out[SHOAL_WATER_PATCHES])
{
    unsigned tick = water_tick(s);
    // Stagger caustic updates across 9 ticks (1 zone every 3 frames) for low dirty-area bandwidth!
    if (s->scene >= SHOAL_SCENES) {
        for (unsigned i = 0; i < 3; ++i)
            out[i] = (ShoalFootprint){0};
        for (unsigned i = 3; i < SHOAL_WATER_PATCHES; ++i) {
            unsigned cstep = (tick + (i - 3) * 3u) / 9u;
            unsigned p = phase_smooth(cstep * 9u, i, (unsigned)s->scene, s->current_scale);
            out[i] = (ShoalFootprint){
                s_custom_light_boxes[i - 3].x, s_custom_light_boxes[i - 3].y,
                s_custom_light_boxes[i - 3].w, s_custom_light_boxes[i - 3].h,
                light_key(light_levels(s, p, i), cstep)
            };
        }
        return;
    }
    for (unsigned i = 0; i < SHOAL_WATER_PATCHES; ++i) {
        if (i < 3) {
            unsigned ltick = tick & ~1u; // Smooth 30Hz leaf motion
            unsigned p = phase_smooth(ltick, i, (unsigned)s->scene, s->current_scale);
            int frame = leaf_frame(s, i, p);
            const LeafPose *leaf = &leaf_poses[s->scene][i][frame];
            out[i] = (ShoalFootprint){leaf->x, leaf->y, leaf->w, leaf->h, (unsigned)frame};
        } else {
            unsigned cstep = (tick + (i - 3) * 3u) / 9u;
            unsigned p = phase_smooth(cstep * 9u, i, (unsigned)s->scene, s->current_scale);
            const LightMap *m = &material_lights[s->scene][i - 3];
            out[i] = (ShoalFootprint){m->x, m->y, m->w, m->h,
                                      light_key(light_levels(s, p, i), cstep)};
        }
    }
}

static bool intersects(const WaterClip *c, int x, int y, int w, int h)
{
    return w && h && x < c->right && x + w > c->left && y < c->bottom && y + h > c->top;
}

static void draw_leaf(const WaterClip *c, const LeafPose *pose, const ShoalLightingState *light)
{
    if (!intersects(c, pose->x, pose->y, pose->w, pose->h)) return;
    bool graded = (light->r_gain != 128 || light->g_gain != 128 || light->b_gain != 128);
    const uint16_t *data = leaf_pixels + pose->offset;
    while (*data != UINT16_MAX) {
        unsigned row = *data++;
        int y = pose->y + (int)(row >> 8);
        if (y >= c->bottom) return;
        for (unsigned i = 0; i < (row & 255); ++i) {
            unsigned run = *data++;
            int x = pose->x + (int)(run >> 8), n = (int)(run & 255);
            int left = imax(x, c->left), right = imin(x + n, c->right);
            if (y >= c->top && left < right) {
                uint16_t *dst = c->out + (y - c->top) * c->stride + left - c->left;
                const uint16_t *src = data + left - x;
                int len = right - left;
                if (!graded) {
                    memcpy(dst, src, (size_t)len * sizeof(uint16_t));
                } else {
                    int rg = light->r_gain, gg = light->g_gain, bg = light->b_gain;
                    for (int k = 0; k < len; ++k) {
                        uint16_t px = src[k];
                        int r = imin(31, (((px >> 11) & 31) * rg + 64) >> 7);
                        int g = imin(63, (((px >> 5) & 63) * gg + 64) >> 7);
                        int b = imin(31, ((px & 31) * bg + 64) >> 7);
                        dst[k] = (uint16_t)((r << 11) | (g << 5) | b);
                    }
                }
            }
            data += n;
        }
    }
}

static int light_gain(LightLevels l, int u, unsigned weight)
{
    u = imax(0, imin(511, u));
    int a = u < 256 ? l.a : l.b, b = u < 256 ? l.b : l.c;
    int delta = a * 256 + (b - a) * (u & 255);
    return 128 + (delta * (int)weight) / (256 * 15);
}

static SHOAL_IRAM void draw_light(const WaterClip *c, const uint16_t *src, const LightMap *m,
                                  LightLevels levels, uint32_t tick60, int current_vx, int caustic_strength)
{
    if (!intersects(c, m->x, m->y, m->w, m->h)) return;
    int top = imax(m->y, c->top), bottom = imin(m->y + m->h, c->bottom);
    int xstep = 131072 / m->w;
    for (int y = top; y < bottom; ++y) {
        int row = (y - m->y) / 2;
        int skew = wave((unsigned)(row * 3 + levels.b * 3)) / 5
                   + wave((unsigned)(row * 7 - levels.c * 2)) / 10;
        const uint8_t *map = m->map + m->rows[row];
        const uint8_t *end = m->map + m->rows[row + 1];
        while (map < end) {
            int x0 = m->x + (map[0] + map[1] * 256) * 2;
            int samples = map[2];
            map += 3;
            int left = imax(c->left, x0), right = imin(c->right, x0 + samples * 2);
            if (left < right) {
                int k = (left - x0) / 2;
                int u = (x0 + 2 * k - m->x) * xstep;
                while (left < right) {
                    int stop = imin(right, x0 + 2 * k + 2);
                    unsigned weight = (map[k / 2] >> ((k & 1) * 4)) & 15;
                    int gain = light_gain(levels, (u >> 8) + skew, weight);
                    // Layer continuous dual-wave Voronoi scrolling caustics cleanly onto lit ridges!
                    // Only modulates luminance (exposure), preserving 100% of photographed rock/sand texture.
                    if (caustic_strength > 0 && weight >= 3) {
                        int cv = (int)shoal_optics_caustic_at(x0 + 2 * k, y, tick60, current_vx) - 82;
                        gain += (cv * caustic_strength * (int)weight) >> 14;
                    }
                    if (gain < 126 || gain > 130) {
                        if (gain < 92) gain = 92;
                        if (gain > 176) gain = 176;
                        uint16_t *dst = c->out + (y - c->top) * c->stride + left - c->left;
                        const uint16_t *base = src + y * SHOAL_WIDTH + left;
                        for (int x = left; x < stop; ++x)
                            *dst++ = shoal_expose565(*base++, gain);
                    }
                    left = stop;
                    ++k;
                    u += 2 * xstep;
                }
            }
            map += (samples + 1) / 2;
        }
    }
}

static SHOAL_IRAM void draw_procedural_caustics(const WaterClip *c, const uint16_t *src, int patch_idx,
                                                uint32_t tick60, int current_vx, int caustic_strength)
{
    int bx = s_custom_light_boxes[patch_idx].x;
    int by = s_custom_light_boxes[patch_idx].y;
    int bw = s_custom_light_boxes[patch_idx].w;
    int bh = s_custom_light_boxes[patch_idx].h;
    if (!intersects(c, bx, by, bw, bh) || caustic_strength <= 0)
        return;
    int x0 = imax(bx, c->left), x1 = imin(bx + bw, c->right);
    int y0 = imax(by, c->top), y1 = imin(by + bh, c->bottom);
    int cx = bx + bw / 2, cy = by + bh / 2;
    int rx = bw / 2, ry = bh / 2;
    int inv_rx = (16 << 12) / (rx > 0 ? rx : 1);
    int inv_ry = (16 << 12) / (ry > 0 ? ry : 1);

    // Zero-division, 2-pixel clip-exact caustic shimmer (8x faster than per-pixel division!).
    for (int y = y0; y < y1; ++y) {
        int dy = ((y - cy) * inv_ry) >> 12;
        int wy = 256 - dy * dy;
        if (wy <= 0) continue;
        uint16_t *dst = c->out + (y - c->top) * c->stride + x0 - c->left;
        const uint16_t *base = src + y * SHOAL_WIDTH + x0;
        int x = x0;
        while (x < x1) {
            int gx = x & ~1;
            int dx = ((gx - cx) * inv_rx) >> 12;
            int w = wy - dx * dx;
            int stop = imin(x1, gx + 2);
            if (w > 0) {
                int cv = (int)shoal_optics_caustic_at(gx, y, tick60, current_vx) - 86;
                int gain = 128 + ((cv * caustic_strength * w) >> 17);
                if (gain < 126 || gain > 130) {
                    if (gain < 96) gain = 96;
                    if (gain > 174) gain = 174;
                    for (; x < stop; ++x, ++dst, ++base)
                        *dst = shoal_expose565(*base, gain);
                    continue;
                }
            }
            int skip = stop - x;
            dst += skip;
            base += skip;
            x = stop;
        }
    }
}

static SHOAL_IRAM void draw_surface_meniscus(const WaterClip *c, const uint16_t *src,
                                             int bx, int bw, uint32_t tick60, int current_vx,
                                             int caustic_strength)
{
    enum { SURF_H = 38 };
    if (c->top >= SURF_H || bw <= 0)
        return;
    int y0 = imax(0, c->top), y1 = imin(SURF_H, c->bottom);
    int x0 = imax(bx, c->left), x1 = imin(bx + bw, c->right);
    if (x0 >= x1 || y0 >= y1)
        return;
    unsigned t_wave = (tick60 * 3u) >> 2;
    for (int y = y0; y < y1; ++y) {
        int env = SURF_H - y; // Tapers smoothly to 0 at y = 38 -> zero boundary seam!
        uint16_t *dst = c->out + (y - c->top) * c->stride + x0 - c->left;
        const uint16_t *row = src + y * SHOAL_WIDTH;
        for (int x = x0; x < x1; ++x, ++dst) {
            int w1 = wave((unsigned)((x >> 2) + y * 5 + t_wave));
            int w2 = wave((unsigned)((x >> 3) * 3 - y * 7 - ((t_wave * 3u) >> 2)));
            int dx = ((w1 + (w2 >> 1)) * env) >> 11;
            int sx = x + dx;
            if (sx < 0) sx = 0;
            else if (sx >= SHOAL_WIDTH) sx = SHOAL_WIDTH - 1;
            uint16_t px = row[sx];
            if (caustic_strength > 0) {
                // Smooth liquid wave-crest specular shimmer (never harsh pool-floor honeycomb on top surface!)
                int shimmer = (w1 + w2) >> 1; // -127..127 smooth wave crest
                int gain = 128 + ((shimmer * caustic_strength * env) >> 15);
                if (gain < 126 || gain > 130) {
                    if (gain < 112) gain = 112;
                    if (gain > 152) gain = 152;
                    px = shoal_expose565(px, gain);
                }
            }
            *dst = px;
        }
    }
}

void shoal_water_draw(const Shoal *s, const ShoalBackdrop *bg, uint16_t *out,
                      int stride, int x, int y, int w, int h)
{
    if (w <= 0 || h <= 0) return;
    WaterClip clip = {out, stride, x, y, x + w, y + h};
    unsigned tick = water_tick(s);
    const ShoalWaterOptics *opt = bg->spec ? &bg->spec->optics : shoal_optics_preset(s->scene);
    ShoalLightingState light = shoal_optics_lighting(opt, s->light_mode, s->day_phase);
    const uint16_t *plate = bg->lit_pixels ? bg->lit_pixels : bg->pixels;
    int caustic_str = ((int)opt->caustic_power * (int)light.caustic_scale) >> 8;

    if (s->scene >= SHOAL_SCENES) {
        if (bg->spec) {
            unsigned stick = ((tick + 3u) / 9u) * 9u;
            draw_surface_meniscus(&clip, plate, s_custom_light_boxes[1].x, s_custom_light_boxes[1].w,
                                  stick, opt->current_vx, caustic_str);
        }
        for (unsigned i = 0; i < 3; ++i) {
            unsigned ctick = ((tick + i * 3u) / 9u) * 9u;
            draw_procedural_caustics(&clip, plate, (int)i, ctick, opt->current_vx, caustic_str);
        }
        return;
    }

    if (bg->spec) {
        unsigned stick = ((tick + 6u) / 9u) * 9u;
        const LightMap *top_m = &material_lights[s->scene][2];
        draw_surface_meniscus(&clip, plate, top_m->x, top_m->w, stick, opt->current_vx, caustic_str);
    }

    for (unsigned i = 0; i < SHOAL_WATER_PATCHES; ++i) {
        if (i < 3) {
            unsigned ltick = tick & ~1u;
            unsigned p = phase_smooth(ltick, i, (unsigned)s->scene, s->current_scale);
            draw_leaf(&clip, &leaf_poses[s->scene][i][leaf_frame(s, i, p)], &light);
        } else {
            unsigned ctick = ((tick + (i - 3) * 3u) / 9u) * 9u;
            unsigned p = phase_smooth(ctick, i, (unsigned)s->scene, s->current_scale);
            const LightMap *m = &material_lights[s->scene][i - 3];
            if (intersects(&clip, m->x, m->y, m->w, m->h))
                draw_light(&clip, plate, m, light_levels(s, p, i), ctick, opt->current_vx, caustic_str);
        }
    }
}
