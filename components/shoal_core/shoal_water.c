// SPDX-License-Identifier: Apache-2.0
#include "shoal_water.h"

#include <string.h>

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

static unsigned phase(unsigned tick, unsigned i, unsigned scene)
{
    static const uint8_t stagger[] = {0, 2, 1, 3, 0, 2};
    return ((tick + stagger[i]) >> 2) + 31 * i + 19 * scene;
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
    // A slow current bends the midrib; the short harmonic perturbs the tip.
    int bend = 5 * wave(3 * p) + wave(5 * p + 57);
    if (s->ripple_age < 2.4f) {
        const LeafPose *blade = &leaf_poses[s->scene][i][12];
        bend += 3 * ripple_at(s, blade->x + blade->w/2, blade->y + blade->h/2);
    }
    return imax(0, imin(12, 6 + (bend + (bend < 0 ? -63 : 63)) / 127));
}

static LightLevels light_levels(const Shoal *s, unsigned p, unsigned i)
{
    unsigned scene = (unsigned)s->scene;
    int strength = scene == 1 ? 16 : scene == 0 ? 12 : 10;
    if (i == 5 && scene != 1) strength -= 2;
    LightLevels l;
    l.a = (3 * wave(2 * p + 17) + wave(3 * p + 81)) * strength / 508;
    l.b = (3 * wave(2 * p - 61) + wave(3 * p + 31)) * strength / 508;
    l.c = (3 * wave(2 * p - 124) + wave(3 * p - 35)) * strength / 508;
    if (s->ripple_age < 2.4f) {
        const LightMap *m = &material_lights[scene][i - 3];
        int y = m->y + m->h/2;
        l.a += ripple_at(s, m->x, y) / 8;
        l.b += ripple_at(s, m->x + m->w/2, y) / 8;
        l.c += ripple_at(s, m->x + m->w, y) / 8;
    }
    return l;
}

static uint32_t light_key(LightLevels l)
{
    return (unsigned)(l.a + 32) | ((unsigned)(l.b + 32) << 6) | ((unsigned)(l.c + 32) << 12);
}

void shoal_water_footprints(const Shoal *s, ShoalFootprint out[SHOAL_WATER_PATCHES])
{
    unsigned tick = water_tick(s);
    for (unsigned i = 0; i < SHOAL_WATER_PATCHES; ++i) {
        unsigned p = phase(tick, i, (unsigned)s->scene);
        if (i < 3) {
            int frame = leaf_frame(s, i, p);
            const LeafPose *leaf = &leaf_poses[s->scene][i][frame];
            out[i] = (ShoalFootprint){leaf->x, leaf->y, leaf->w, leaf->h, (unsigned)frame};
        } else {
            const LightMap *m = &material_lights[s->scene][i-3];
            out[i] = (ShoalFootprint){m->x, m->y, m->w, m->h,
                                      light_key(light_levels(s, p, i))};
        }
    }
}

static bool intersects(const WaterClip *c, int x, int y, int w, int h)
{
    return w && h && x < c->right && x+w > c->left && y < c->bottom && y+h > c->top;
}

// Only the photographed blade and its swept silhouette have stored pixels.
static void draw_leaf(const WaterClip *c, const LeafPose *pose)
{
    if (!intersects(c, pose->x, pose->y, pose->w, pose->h)) return;
    const uint16_t *data = leaf_pixels + pose->offset;
    while (*data != UINT16_MAX) {
        unsigned row = *data++;
        int y = pose->y + (int)(row >> 8);
        if (y >= c->bottom) return;
        for (unsigned i = 0; i < (row & 255); ++i) {
            unsigned run = *data++;
            int x = pose->x + (int)(run >> 8), n = (int)(run & 255);
            int left = imax(x, c->left), right = imin(x+n, c->right);
            if (y >= c->top && left < right) {
                memcpy(c->out + (y-c->top)*c->stride + left-c->left,
                       data + left-x, (size_t)(right-left) * sizeof(uint16_t));
            }
            data += n;
        }
    }
}

static uint16_t expose(uint16_t base, int gain)
{
    // Preserve channel ratios and chromatic edges as the incident light changes.
    int r = imin(31, ((base >> 11) * gain + 64) >> 7);
    int g = imin(63, (((base >> 5) & 63) * gain + 64) >> 7);
    int b = imin(31, ((base & 31) * gain + 64) >> 7);
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static int light_gain(LightLevels l, int u, unsigned weight)
{
    u = imax(0, imin(511, u));
    int a = u < 256 ? l.a : l.b, b = u < 256 ? l.b : l.c;
    int delta = a*256 + (b-a)*(u & 255);
    return 128 + (delta * (int)weight) / (256 * 15);
}

static void draw_light(const WaterClip *c, const uint16_t *src, const LightMap *m, LightLevels levels)
{
    if (!intersects(c, m->x, m->y, m->w, m->h)) return;
    if (!(levels.a || levels.b || levels.c)) return;
    int top = imax(m->y, c->top), bottom = imin(m->y+m->h, c->bottom);
    int xstep = 131072 / m->w;
    for (int y = top; y < bottom; ++y) {
        int row = (y-m->y)/2;
        // Refraction varies across the surface as well as along the light band.
        int skew = wave((unsigned)(row*3 + levels.b*3)) / 5
                   + wave((unsigned)(row*7 - levels.c*2)) / 10;
        const uint8_t *map = m->map + m->rows[row];
        const uint8_t *end = m->map + m->rows[row+1];
        while (map < end) {
            int x0 = m->x + (map[0] + map[1]*256)*2;
            int samples = map[2];
            map += 3;
            int left = imax(c->left, x0), right = imin(c->right, x0 + samples*2);
            if (left < right) {
                int k = (left-x0)/2;
                int u = (x0+2*k-m->x)*xstep;
                while (left < right) {
                    int stop = imin(right, x0+2*k+2);
                    unsigned weight = (map[k/2] >> ((k & 1)*4)) & 15;
                    int gain = light_gain(levels, (u >> 8) + skew, weight);
                    if (gain != 128) {
                        uint16_t *dst = c->out + (y-c->top)*c->stride + left-c->left;
                        const uint16_t *base = src + y*SHOAL_WIDTH + left;
                        for (int x = left; x < stop; ++x) *dst++ = expose(*base++, gain);
                    }
                    left = stop;
                    ++k;
                    u += 2*xstep;
                }
            }
            map += (samples+1)/2;
        }
    }
}

void shoal_water_draw(const Shoal *s, const ShoalBackdrop *bg, uint16_t *out,
                      int stride, int x, int y, int w, int h)
{
    if (w <= 0 || h <= 0) return;
    WaterClip clip = {out, stride, x, y, x+w, y+h};
    unsigned tick = water_tick(s);
    for (unsigned i = 0; i < SHOAL_WATER_PATCHES; ++i) {
        unsigned p = phase(tick, i, (unsigned)s->scene);
        if (i < 3) draw_leaf(&clip, &leaf_poses[s->scene][i][leaf_frame(s, i, p)]);
        else {
            const LightMap *m = &material_lights[s->scene][i-3];
            if (intersects(&clip, m->x, m->y, m->w, m->h))
                draw_light(&clip, bg->pixels, m, light_levels(s, p, i));
        }
    }
}
