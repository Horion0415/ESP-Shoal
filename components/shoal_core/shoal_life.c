// SPDX-License-Identifier: Apache-2.0
#include "shoal_life.h"
#include "shoal_optics.h"

#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_attr.h"
#define SHOAL_IRAM IRAM_ATTR
#else
#define SHOAL_IRAM
#endif

typedef struct {
    uint8_t w, h;
    const uint16_t *rows;
    const uint8_t *data;
} LifeSprite;

#include "../../assets/life/sprites.inc"

typedef struct {
    uint16_t *pixels;
    int stride, left, top, right, bottom;
} LifeClip;

typedef struct {
    int x, y;
} Point;

enum { HABITATS = 4 };
static const float pi = 3.14159265f;

// These paths follow the wood, stone, leaf and reef contours of the four rich habitats.
static const Point snail_paths[HABITATS][SHOAL_SNAILS][4] = {
    {{{591,265},{653,287},{702,298},{753,292}},{{392,550},{456,547},{522,552},{573,557}}},
    {{{218,270},{276,278},{324,292},{381,309}},{{614,525},{675,531},{728,536},{792,543}}},
    {{{243,371},{298,350},{364,357},{423,360}},{{645,533},{696,540},{735,548},{788,552}}},
    {{{142,350},{198,365},{244,378},{296,388}},{{430,545},{500,552},{575,548},{645,542}}},
};

// Rear clumps use smaller leaves and a slower current; foreground clump overlaps midwater fish.
static const Point grass_roots[HABITATS][3] = {
    {{291,470},{884,457},{144,549}},
    {{931,438},{589,464},{832,540}},
    {{864,453},{185,514},{939,563}},
    {{275,456},{742,448},{890,542}},
};
static const float shrimp_stations[SHOAL_SHRIMP] = {150, 391, 612, 838};

static float clampf(float x, float lo, float hi)
{
    return fmaxf(lo, fminf(x, hi));
}

static float random_unit(ShoalLife *s)
{
    uint32_t r = s->rng;
    r ^= r << 13;
    r ^= r >> 17;
    s->rng = r ^ (r << 5);
    return (s->rng >> 8) * (1.0f / 16777216.0f);
}

static int habitat(int scene)
{
    return scene >= 0 && scene < HABITATS ? scene : 0;
}

static int pal_scene(int scene)
{
    return scene >= 0 && scene < 3 ? scene : 1;
}

static void update_leaves(ShoalLife *life, float dt, int scene)
{
    if (scene == 3) return;  // The reef has no freshwater ribbon grass.
    float flow = life->current_speed;
    float strength = fminf(1.7f, fabsf(flow) * .075f);
    // Integer harmonics share a wrap point, so leaves do not jump when the clock cycles.
    life->time += dt * (.36f + .64f * strength);
    if (life->time >= 64.f * pi) life->time = fmodf(life->time, 64.f * pi);
    float angle = life->time / 32.f;
    static const uint8_t cadence[3] = {29, 37, 19};
    for (int i = 0; i < 3; ++i) {
        float swell = sinf(angle * (cadence[scene] + i * 3) + 2.2f * i);
        float eddy = sinf(angle * (cadence[scene] + 13 - i * 2) + 1.f + 2.4f * i);
        float depth = i == 2 ? 1.f : .65f;
        float bend = depth * (.32f * flow + strength * (5.f * swell + 1.6f * eddy));
        life->leaf_bend[i] = (int8_t)lroundf(clampf(bend, -18.f, 18.f));
        life->leaf_twist[i] = (int8_t)lroundf(2.f * depth * strength * eddy);
    }
}

void shoal_life_init(ShoalLife *life, uint32_t seed)
{
    memset(life, 0, sizeof(*life));
    life->rng = seed ? seed : 0xb4a7905du;
    life->current_scene = -1;
    life->current_speed = shoal_optics_preset(0)->current_vx;
    update_leaves(life, 0.f, 0);
    for (int i = 0; i < SHOAL_SHRIMP; ++i) {
        ShoalShrimp *a = &life->shrimp[i];
        a->x = shrimp_stations[i] + (random_unit(life) - .5f) * 48;
        a->y = 512 + random_unit(life) * 46;
        a->target_x = a->x;
        a->target_y = a->y;
        a->phase = random_unit(life) * 4;
        a->facing = i % 2 ? -1 : 1;
        a->wait = .3f + random_unit(life) * 2;
    }
    for (int i = 0; i < SHOAL_SNAILS; ++i) {
        life->snail[i].distance = random_unit(life) * 6;
        life->snail[i].phase = random_unit(life) * 4;
    }
}

static void advance_shrimp(ShoalLife *life, int i, float dt, float food_x, float food_y, bool food)
{
    ShoalShrimp *a = &life->shrimp[i];
    a->feeding = fmaxf(0, a->feeding - dt);
    if (a->escape > 0) {
        a->x = clampf(a->x + a->escape_vx * dt * a->escape / .65f, 40, 984);
        a->escape = fmaxf(0, a->escape - dt);
        a->target_x = a->x;
        a->target_y = a->y;
        return;
    }
    float to_food = food_x - a->x;
    bool seeking = food && food_y >= 465 && fabsf(to_food) < 320 && a->feeding <= 0;
    if (seeking) {
        if (fabsf(to_food) > 14) a->facing = to_food < 0 ? -1 : 1;
        a->target_x = clampf(food_x - 9 * a->facing, 28, 996);
        a->target_y = clampf(food_y + 5, 473, 574);
        a->wait = .5f;
    } else if (a->wait > 0) {
        a->wait -= dt;
    } else if (fabsf(a->target_x - a->x) < 2 && fabsf(a->target_y - a->y) < 2) {
        a->target_x = clampf(.55f * a->x + .45f * shrimp_stations[i] +
                             (random_unit(life) - .5f) * 160, 42, 982);
        a->target_y = 505 + random_unit(life) * 62;
        a->wait = .8f + random_unit(life) * 2.3f;
        a->facing = a->target_x < a->x ? -1 : 1;
    }
    float dx = a->target_x - a->x, dy = a->target_y - a->y;
    float distance = sqrtf(dx * dx + dy * dy);
    float speed = seeking ? 40.0f + i * 2 : 10.0f + i * 1.3f;
    if (a->feeding <= 0 && (seeking || a->wait <= 0) && distance > .01f) {
        float fraction = fminf(1.0f, speed * dt / distance);
        a->x += dx * fraction;
        a->y += dy * fraction;
    }
    a->phase += dt * (a->feeding > 0 ? 9.0f : seeking ? 7.2f : 3.7f + i * .4f);
    if (a->phase >= 4) a->phase = fmodf(a->phase, 4);
}

void shoal_life_step(ShoalLife *life, float dt, int scene, float food_x, float food_y, bool food_active)
{
    if (!(dt > 0)) return;
    scene = habitat(scene);
    if (life->scene != scene) {
        memset(life->brush, 0, sizeof(life->brush));
        memset(life->brush_velocity, 0, sizeof(life->brush_velocity));
        life->scene = scene;
    }
    update_leaves(life, dt, scene);
    // Implicit midpoint integration of a damped blade, stable at coarse frame rates.
    float half = .5f * dt, stiffness = 23.f, drag = 5.4f;
    float inv = 1.f / (1.f + half * drag + half * half * stiffness);
    for (int i = 0; i < 3; ++i) {
        float x = life->brush[i], v = life->brush_velocity[i];
        if (fabsf(x) < .01f && fabsf(v) < .025f) {
            life->brush[i] = life->brush_velocity[i] = 0.f;
            continue;
        }
        float mid_v = (v - half * stiffness * x) * inv;
        life->brush[i] = clampf(x + dt * mid_v, -12.f, 12.f);
        life->brush_velocity[i] = 2.f * mid_v - v;
    }
    for (int i = 0; i < SHOAL_SHRIMP; ++i)
        advance_shrimp(life, i, dt, food_x, food_y, food_active);
    for (int i = 0; i < SHOAL_SNAILS; ++i) {
        ShoalSnail *a = &life->snail[i];
        a->distance = fmodf(a->distance + dt * (.038f + i * .011f), 6);
        a->phase = fmodf(a->phase + dt * (1.35f + i * .43f), 4);
    }
}

void shoal_life_root(int scene, unsigned clump, int *x, int *y)
{
    Point root = grass_roots[habitat(scene)][clump % 3];
    *x = root.x;
    *y = root.y;
}

void shoal_life_brush(ShoalLife *life, float x, float y, float depth, float vx, float dt)
{
    if (life->scene == 3) return;
    for (int i = 0; i < 3; ++i) {
        Point root = grass_roots[life->scene][i];
        const LifeSprite *leaves = i == 2 ? grass_0 : grass_1;
        float dx = fabsf(x - root.x), height = root.y - y;
        float reach = leaves->w * .5f;
        if (dx >= reach || height <= 0 || height >= leaves->h ||
            fabsf(depth - (i == 2 ? 85.f : -22.f)) >= 42.f) continue;
        float push = vx * dt * (1.f - dx / reach) * (.25f + .75f * height / leaves->h);
        life->brush[i] = clampf(life->brush[i] + .72f * push, -12.f, 12.f);
        life->brush_velocity[i] = clampf(life->brush_velocity[i] + 4.f * push, -57.f, 57.f);
    }
}

void shoal_life_startle(ShoalLife *life, int x, int y)
{
    if (life->scene < 3) {
        for (int i = 0; i < 3; ++i) {
            Point root = grass_roots[life->scene][i];
            const LifeSprite *leaves = i == 2 ? grass_0 : grass_1;
            float dx = root.x - x, dy = root.y - .64f * leaves->h - y;
            float distance2 = dx * dx + dy * dy;
            if (distance2 >= 110.f * 110.f) continue;
            float impulse = (dx < 0.f ? -44.f : 44.f) * (1.f - distance2 / (110.f * 110.f));
            life->brush_velocity[i] = clampf(life->brush_velocity[i] + impulse, -57.f, 57.f);
        }
    }
    for (int i = 0; i < SHOAL_SHRIMP; ++i) {
        ShoalShrimp *a = &life->shrimp[i];
        float dx = a->x - x, dy = a->y - y;
        if (dx * dx + dy * dy > 230.0f * 230.0f) continue;
        int away = dx < 0 ? -1 : 1;
        if (a->x < 100) away = 1;
        if (a->x > 924) away = -1;
        a->escape = .65f;
        a->escape_vx = away * (158.0f + 9 * i);
        a->facing = -away;
        a->wait = .5f + random_unit(life);
        a->feeding = 0;
    }
}

bool shoal_life_graze(ShoalLife *life, int food_x, int food_y)
{
    for (int i = 0; i < SHOAL_SHRIMP; ++i) {
        ShoalShrimp *a = &life->shrimp[i];
        float dx = a->x + a->facing * 9 - food_x;
        float dy = a->y - 5 - food_y;
        if (a->escape <= 0 && a->feeding <= 0 && dx * dx + dy * dy < 11 * 11) {
            a->feeding = .9f;
            a->wait = 1.1f;
            a->target_x = a->x;
            a->target_y = a->y;
            return true;
        }
    }
    return false;
}

static SHOAL_IRAM void sprite(const LifeClip *clip, const LifeSprite *s, const uint16_t *palette,
                   int left, int top, int facing, int bend, int twist, int slope)
{
    int margin = abs(bend) + abs(twist);
    int tilt = (s->w * (slope < 0 ? -slope : slope) >> 9) + 1;
    if (left + s->w + margin <= clip->left || left - margin >= clip->right ||
        top + s->h + tilt <= clip->top || top - tilt >= clip->bottom) return;

    int y0 = clip->top - top - tilt, y1 = clip->bottom - top + tilt;
    if (y0 < 0) y0 = 0;
    if (y1 > s->h) y1 = s->h;
    for (int y = y0; y < y1; ++y) {
        int free_length = s->h - 1 - y;
        int shift = bend ? (bend * free_length * free_length) / (s->h * s->h) : 0;
        int twist_shift = twist ? (twist * free_length * free_length) / (s->h * s->h) : 0;
        const uint8_t *run = s->data + s->rows[y];
        const uint8_t *end = s->data + s->rows[y + 1];
        while (run < end) {
            int start = *run++, count = *run++;
            int blade_shift = shift;
            if (twist_shift) {
                int center = 2 * start + count;
                if (center < s->w * 2 / 3) blade_shift -= twist_shift;
                if (center > s->w * 4 / 3) blade_shift += twist_shift;
            }
            int x = left + blade_shift + (facing > 0 ? start : s->w - 1 - start);
            for (int i = 0; i < count; ++i, x += facing, run += 2) {
                int py = top + y + (slope ? (x - left - s->w / 2) * slope / 256 : 0);
                if (x < clip->left || x >= clip->right || py < clip->top || py >= clip->bottom) continue;
                uint16_t *dst = clip->pixels + (py - clip->top) * clip->stride + x - clip->left;
                uint16_t col = palette[run[0]];
                unsigned a = run[1];
                if (a < 14u)
                    col = shoal_blend565(*dst, col, a <= 7u ? 3u : 1u);
                *dst = shoal_blend565(col, *dst, a);
            }
        }
    }
}

static void contact_shadow(const LifeClip *c, int x, int y, int rx)
{
    if (y + 3 <= c->top || y - 2 >= c->bottom || x + rx < c->left || x - rx >= c->right) return;
    for (int dy = -1; dy <= 2; ++dy) {
        int py = y + dy;
        if (py < c->top || py >= c->bottom) continue;
        int half = dy ? rx * 3 / 4 : rx;
        for (int dx = -half; dx <= half; ++dx) {
            int px = x + dx;
            if (px < c->left || px >= c->right) continue;
            uint16_t *dst = c->pixels + (py - c->top) * c->stride + px - c->left;
            unsigned a = (unsigned)(1 + (half - abs(dx)) * (dy ? 2 : 4) / (half + 1));
            *dst = shoal_blend565(0x0842, *dst, a);
        }
    }
}

typedef struct {
    const LifeSprite *sprite;
    const uint16_t *palette;
    int left, top, facing, bend, twist, slope, frame;
    int shadow_y, shadow_radius;
} LifePose;

static bool grass_pose(const ShoalLife *life, int scene, int i, const LifeClip *clip, LifePose *pose)
{
    if (scene == 3) // Coral Reef uses swaying Sea Anemones instead of freshwater ribbon grass
        return false;
    const Point p = grass_roots[scene][i];
    const LifeSprite *s = i == 2 ? grass_0 : grass_1;
    if (clip && (p.y <= clip->top || p.y - s->h >= clip->bottom ||
                 p.x + s->w / 2 + 34 <= clip->left || p.x - s->w / 2 - 34 >= clip->right)) {
        return false;
    }
    int bend = life->leaf_bend[i] + (int)lroundf(life->brush[i]);
    *pose = (LifePose){.sprite = s, .palette = grass_palettes[pal_scene(scene)],
                       .left = p.x - s->w / 2, .top = p.y - s->h,
                       .facing = i == 1 ? -1 : 1, .bend = bend, .twist = life->leaf_twist[i]};
    return true;
}

static LifePose snail_pose(const ShoalLife *life, int scene, int i)
{
    const ShoalSnail *snail = &life->snail[i];
    float t = snail->distance < 3 ? snail->distance : 6 - snail->distance;
    int k = (int)t;
    if (k > 2) k = 2;
    float s = t - k;
    Point a = snail_paths[scene][i][k], b = snail_paths[scene][i][k + 1];
    int x = (int)(a.x + (b.x - a.x) * s), y = (int)(a.y + (b.y - a.y) * s);
    int frame = (int)snail->phase % 4;
    const LifeSprite *image = (i ? snail_1 : snail_0) + frame;
    return (LifePose){.sprite = image, .palette = snail_palettes[pal_scene(scene)], .frame = frame,
                      .left = x - image->w / 2, .top = y - image->h + 8,
                      .facing = snail->distance < 3 ? 1 : -1,
                      .slope = (b.y - a.y) * 256 / (b.x - a.x), .shadow_y = y, .shadow_radius = 12};
}

static LifePose shrimp_pose(const ShoalLife *life, int scene, int i)
{
    const ShoalShrimp *a = &life->shrimp[i];
    int frame = a->escape > 0 ? 4 + (a->escape < .32f) : (int)a->phase % 4;
    const LifeSprite *image = (i % 2 ? shrimp_1 : shrimp_0) + frame;
    int floor = (int)a->y;
    int lift = a->escape > 0 ? (int)(27 * sinf(pi * a->escape / .65f)) : 0;
    return (LifePose){.sprite = image, .palette = shrimp_palettes[pal_scene(scene)], .frame = frame,
                      .left = (int)a->x - image->w / 2, .top = floor - lift - image->h + 8,
                      .facing = a->facing, .shadow_y = floor, .shadow_radius = lift > 8 ? 7 : 15};
}

static bool life_pose(const ShoalLife *life, int scene, int i, const LifeClip *clip, LifePose *pose)
{
    if (i < 2 || i == SHOAL_LIFE_OBJECTS - 1) {
        return grass_pose(life, scene, i < 2 ? i : 2, clip, pose);
    }
    i -= 2;
    *pose = i < SHOAL_SNAILS ? snail_pose(life, scene, i) : shrimp_pose(life, scene, i - SHOAL_SNAILS);
    return true;
}

static ShoalFootprint footprint(const LifePose *p, unsigned scene)
{
    const LifeSprite *s = p->sprite;
    int shift = p->bend * (s->h - 1) * (s->h - 1) / (s->h * s->h);
    int left = p->left + (shift < 0 ? shift : 0) - abs(p->twist);
    int right = p->left + s->w + (shift > 0 ? shift : 0) + abs(p->twist);
    int tilt = s->w / 2 * abs(p->slope) / 256;
    int top = p->top - tilt, bottom = p->top + s->h + tilt;
    unsigned shadow_offset = 0;
    if (p->shadow_radius) {
        int cx = p->left + s->w / 2;
        if (left > cx - p->shadow_radius) left = cx - p->shadow_radius;
        if (right < cx + p->shadow_radius + 1) right = cx + p->shadow_radius + 1;
        if (top > p->shadow_y - 2) top = p->shadow_y - 2;
        if (bottom < p->shadow_y + 3) bottom = p->shadow_y + 3;
        shadow_offset = (unsigned)(p->shadow_y - p->top);
    }
    uint32_t key = (unsigned)p->frame | ((unsigned)(p->facing < 0) << 3) |
                   ((unsigned)(p->bend + 32) << 4) | ((unsigned)(p->slope + 256) << 10) |
                   (shadow_offset << 20) | (scene << 26) | ((unsigned)(p->twist + 4) << 28);
    return (ShoalFootprint){(int16_t)left, (int16_t)top, (int16_t)(right - left),
                            (int16_t)(bottom - top), key};
}

static int life_cam_dx(float cam_x, int i)
{
    if (cam_x == 0.f)
        return 0;
    float z = (i == SHOAL_LIFE_OBJECTS - 1) ? 90.f : (i < 2 ? -25.f : 38.f);
    return (int)roundf(-cam_x * (32.0f + z * 0.1067f));
}

void shoal_life_footprints_3d(const ShoalLife *life, int scene, float cam_x, bool diorama_3d,
                              ShoalFootprint out[SHOAL_LIFE_OBJECTS])
{
    scene = habitat(scene);
    for (int i = 0; i < SHOAL_LIFE_OBJECTS; ++i) {
        if (diorama_3d && (i < 2 || i == SHOAL_LIFE_OBJECTS - 1)) {
            out[i] = (ShoalFootprint){0};
            continue;
        }
        LifePose p;
        if (life_pose(life, scene, i, NULL, &p)) {
            p.left += life_cam_dx(cam_x, i);
            out[i] = footprint(&p, (unsigned)scene);
        } else {
            out[i] = (ShoalFootprint){0};
        }
    }
}

void shoal_life_footprints(const ShoalLife *life, int scene, ShoalFootprint out[SHOAL_LIFE_OBJECTS])
{
    shoal_life_footprints_3d(life, scene, 0.f, false, out);
}

typedef struct {
    const uint16_t *plate;
    const uint16_t *raw_pal;
    int scene, cx, cy;
    uint8_t r_gain, g_gain, b_gain, night_factor;
    bool valid;
    uint16_t pal[128];
} LifePalCache;
static LifePalCache s_life_pal_cache[SHOAL_LIFE_OBJECTS];

void shoal_life_draw_3d(const ShoalLife *life, int scene, const uint16_t *plate,
                        int plate_w, int src_ox,
                        const ShoalWaterOptics *opt, const ShoalLightingState *light,
                        float cam_x, bool diorama_3d,
                        uint16_t *pixels, int stride, int x, int y, int w, int h, bool front)
{
    if (w <= 0 || h <= 0 || y + h < 180) return;
    if (diorama_3d && front) return; // Foreground grass tuft hidden on photorealistic 3D glass tanks
    scene = habitat(scene);
    LifeClip clip = {pixels, stride, x, y, x + w, y + h};
    for (int i = front ? SHOAL_LIFE_OBJECTS - 1 : 0; i < SHOAL_LIFE_OBJECTS - !front; ++i) {
        if (diorama_3d && (i < 2 || i == SHOAL_LIFE_OBJECTS - 1)) continue;
        LifePose p;
        int dx = life_cam_dx(cam_x, i);
        LifeClip shifted_clip = {pixels, stride, x - dx, y, x + w - dx, y + h};
        if (!life_pose(life, scene, i, &shifted_clip, &p)) continue;
        p.left += dx;
        if (p.shadow_radius)
            contact_shadow(&clip, p.left + p.sprite->w / 2, p.shadow_y, p.shadow_radius);
        const uint16_t *pal = p.palette;
        if (opt && light) {
            LifePalCache *pc = &s_life_pal_cache[i];
            int cx = (p.left + p.sprite->w / 2 + src_ox) & ~7, cy = (p.top + p.sprite->h / 2) & ~7;
            if (!pc->valid || pc->plate != plate || pc->raw_pal != p.palette ||
                pc->scene != scene || pc->night_factor != light->night_factor ||
                pc->r_gain != light->r_gain || pc->g_gain != light->g_gain || pc->b_gain != light->b_gain ||
                pc->cx != cx || pc->cy != cy) {
                uint8_t env_rgb[3];
                shoal_optics_sample_env_wide(plate, plate_w, 0, cx, cy, env_rgb);
                ShoalWaterOptics soft_opt = *opt;
                soft_opt.ambient[0] = (uint8_t)((255 + (int)opt->ambient[0]) >> 1);
                soft_opt.ambient[1] = (uint8_t)((255 + (int)opt->ambient[1]) >> 1);
                soft_opt.ambient[2] = (uint8_t)((255 + (int)opt->ambient[2]) >> 1);
                soft_opt.fog_strength = (uint8_t)((int)opt->fog_strength / 2);
                float z_est = front ? 90.f : (p.shadow_radius ? 40.f : -35.f);
                shoal_optics_bake_palette(p.palette, pc->pal, 128, &soft_opt, light, env_rgb,
                                          z_est, (float)cy, false);
                pc->plate = plate;
                pc->raw_pal = p.palette;
                pc->scene = scene;
                pc->cx = cx;
                pc->cy = cy;
                pc->night_factor = light->night_factor;
                pc->r_gain = light->r_gain;
                pc->g_gain = light->g_gain;
                pc->b_gain = light->b_gain;
                pc->valid = true;
            }
            pal = pc->pal;
        }
        sprite(&clip, p.sprite, pal, p.left, p.top, p.facing, p.bend, p.twist, p.slope);
    }
}

void shoal_life_draw_lit(const ShoalLife *life, int scene, const uint16_t *plate,
                         const ShoalWaterOptics *opt, const ShoalLightingState *light,
                         uint16_t *pixels, int stride, int x, int y, int w, int h, bool front)
{
    shoal_life_draw_3d(life, scene, plate, 1024, 0, opt, light, 0.f, false, pixels, stride, x, y, w, h, front);
}

void shoal_life_draw_layer(const ShoalLife *life, int scene, uint16_t *pixels,
                           int stride, int x, int y, int w, int h, bool front)
{
    shoal_life_draw_lit(life, scene, NULL, NULL, NULL, pixels, stride, x, y, w, h, front);
}

void shoal_life_draw(const ShoalLife *life, int scene, uint16_t *pixels,
                     int stride, int x, int y, int w, int h)
{
    shoal_life_draw_layer(life, scene, pixels, stride, x, y, w, h, false);
    shoal_life_draw_layer(life, scene, pixels, stride, x, y, w, h, true);
}
