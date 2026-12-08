// SPDX-License-Identifier: Apache-2.0
#include "shoal_fauna.h"
#include "shoal_optics.h"

#include <math.h>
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
    const uint8_t *pixels;
} FaunaFrame;

typedef struct {
    const FaunaFrame *frames;
    uint8_t count;
    const uint16_t *palette[3][2];
} FaunaModel;

#include "../../assets/fauna/sprites.inc"

enum {
    M_FERN, M_BAMBOO, M_TRUMPET, M_TURTLE_SIDE, M_TURTLE_OBLIQUE, M_TURTLE_FRONT, M_SHARK,
    M_ANEMONE, M_JELLYFISH, M_STINGRAY, M_SEA_TURTLE, M_CRAB
};
enum { WIDTH = 1024, HEIGHT = 600, HABITATS = 4 };
static const float tau = 6.283185307f;
static const float visit_duration = 16.0f;
static const float dive_duration = 4.8f;

typedef struct { int x, y; } Anchor;
static const Anchor fern_roots[HABITATS] = {{246, 480}, {883, 445}, {951, 488}, {226, 472}};
static const Anchor fan_perches[HABITATS] = {{668, 302}, {335, 326}, {554, 467}, {760, 412}};
static const Anchor snail_ground[HABITATS] = {{816, 546}, {330, 488}, {605, 557}, {468, 548}};

static const int8_t fauna_sine[64] = {
    0, 12, 25, 37, 49, 60, 71, 81, 90, 98, 106, 112, 117, 122, 125, 126,
    127, 126, 125, 122, 117, 112, 106, 98, 90, 81, 71, 60, 49, 37, 25, 12,
    0, -12, -25, -37, -49, -60, -71, -81, -90, -98, -106, -112, -117, -122, -125, -126,
    -127, -126, -125, -122, -117, -112, -106, -98, -90, -81, -71, -60, -49, -37, -25, -12,
};

static unsigned habitat(int scene) { return scene >= 0 && scene < HABITATS ? (unsigned)scene : 0; }
static unsigned pal_scene(unsigned sc) { return sc < 3 ? sc : 1; } // Reef uses crisp sunlit cyan palette
static int imin(int a, int b) { return a < b ? a : b; }
static int imax(int a, int b) { return a > b ? a : b; }

static float random_unit(ShoalFauna *s)
{
    uint32_t r = s->rng;
    r ^= r << 13;
    r ^= r >> 17;
    s->rng = r ^ (r << 5);
    return (s->rng >> 8) * (1.0f / 16777216.0f);
}

static void pose(ShoalFaunaPose *p, unsigned model, float animation, float x, float y,
                 float w, float h, bool flipped, bool behind)
{
    int width = (int)(w + .5f), height = (int)(h + .5f);
    *p = (ShoalFaunaPose){
        .x = (int16_t)((int)floorf(x + .5f) - width / 2),
        .y = (int16_t)((int)floorf(y + .5f) - height / 2),
        .w = (int16_t)width, .h = (int16_t)height, .model = (uint8_t)model,
        .frame = (uint8_t)((unsigned)animation % fauna_models[model].count),
        .flipped = flipped, .behind = behind,
    };
}

static void locate(const ShoalFauna *s, unsigned scene, ShoalFaunaPose out[SHOAL_FAUNA_OBJECTS])
{
    float t = s->time, cycle = tau * t / 120.f;
    if (scene == 3) {
        // Coral Reef Marine Ecosystem:
        // Left & right Rose Bubble-Tip Sea Anemones: lock smooth open frame & apply 30fps liquid wave sway (zero 2.4fps stutter!)
        pose(&out[SHOAL_FAUNA_FERN], M_ANEMONE, 0.f, 272.f, 434.f, 88.f, 82.f, false, false);
        pose(&out[SHOAL_FAUNA_BAMBOO], M_ANEMONE, 0.f, 742.f, 418.f, 94.f, 88.f, true, false);
        // Majestic flapping Green Sea Turtle gliding smoothly over the sunlit coral canyon!
        float tp = cycle * 2.2f + s->turtle_phase;
        float tx = 512.f + 330.f * sinf(tp);
        float thead = cosf(tp);
        float tnear = 0.5f + 0.5f * cosf(tp - 0.5f);
        float dive = 0.f;
        if (s->dive_age >= 0) {
            float f = s->dive_age / dive_duration;
            dive = sinf(tau * .5f * sqrtf(f));
            dive *= dive;
        }
        float ty = 158.f + 44.f * tnear + 16.f * sinf(2.f * tp) + 52.f * dive;
        float tsc = 0.72f + 0.28f * tnear - 0.14f * dive;
        pose(&out[SHOAL_FAUNA_TURTLE], M_SEA_TURTLE, t * 6.4f + 2.5f * dive, tx, ty,
             132.f * tsc, 82.f * tsc, thead < 0, tnear < 0.42f);
        // Luminous pulsing Moon Jellyfish drifting serenely with continuous flowing tentacles!
        float j2 = cycle * 1.6f + 1.4f;
        pose(&out[SHOAL_FAUNA_TRUMPET], M_JELLYFISH, t * 5.0f + 1.5f,
             535.f + 150.f * cosf(j2), 165.f + 42.f * sinf(j2 * 1.4f),
             50.f, 84.f, true, true);
        // Rare Coral Reef visitor: gliding Blue-Spotted Ribbontail Stingray!
        out[SHOAL_FAUNA_SHARK] = (ShoalFaunaPose){0};
        if (s->shark_age < 0 || s->shark_age >= visit_duration)
            return;
        float u = s->shark_age / visit_duration;
        float approach = sinf(u * tau * .5f);
        float sz = 148.f + 32.f * approach;
        float sx = -95.f + u * (WIDTH + 190.f);
        if (s->shark_direction < 0) sx = WIDTH - sx;
        float sy = 275.f + 52.f * approach + 8.f * sinf(s->shark_age * 1.9f);
        pose(&out[SHOAL_FAUNA_SHARK], M_STINGRAY, s->shark_age * 7.2f, sx, sy, sz, sz * 0.62f,
             s->shark_direction < 0, true);
        return;
    }

    Anchor a = fern_roots[scene];
    int fh = scene == 0 ? 76 : scene == 1 ? 63 : 57;
    pose(&out[SHOAL_FAUNA_FERN], M_FERN, 0.f, (float)a.x, (float)(a.y - fh / 2), fh * .82f, (float)fh, scene == 2, false);

    a = fan_perches[scene];
    float walk = sinf(cycle * 3 + (float)scene);
    pose(&out[SHOAL_FAUNA_BAMBOO], M_BAMBOO, t * 5.2f, a.x + walk * 11, a.y + walk * 1.7f - 13,
         59, 28, scene == 1, false);

    a = snail_ground[scene];
    if (scene == 0 || scene == 1) {
        // Red-Claw Stream Crab scuttling sideways across the riverbed & sand!
        float scuttle = sinf(cycle * 2.4f + s->turtle_phase);
        float pause_w = fabsf(cosf(cycle * 2.4f + s->turtle_phase));
        float cx = (scene == 1 ? 560.f : 735.f) + 58.f * scuttle;
        float cy = (scene == 1 ? 526.f : 536.f) + 5.f * sinf(cycle * 4.8f);
        pose(&out[SHOAL_FAUNA_TRUMPET], M_CRAB, t * (pause_w > 0.25f ? 6.4f : 1.8f),
             cx, cy, 48.f, 33.f, cosf(cycle * 2.4f + s->turtle_phase) < 0, false);
    } else {
        float crawl = sinf(cycle + s->turtle_phase);
        pose(&out[SHOAL_FAUNA_TRUMPET], M_TRUMPET, t * (104.f / 120.f), a.x + 25 * crawl, a.y - 10 + 3 * crawl,
             42, 23, cosf(cycle + s->turtle_phase) < 0, false);
    }

    // Organic submerged oval with periodic gentle surfacing to gulp air!
    float path = 3 * cycle + s->turtle_phase, along = sinf(path), heading = cosf(path);
    float near = .5f + .5f * cosf(path - .66f);
    float x = 512 + 342 * along;
    float y = 322 + 66 * near + 19 * sinf(2 * path + .48f);
    float breath_wave = sinf(cycle * 2.f - 0.8f);
    if (breath_wave > 0.72f && s->dive_age < 0) {
        float lift = (breath_wave - 0.72f) / 0.28f;
        y -= 130.f * lift * lift;
    }
    if (scene == 1) y -= 10;
    if (scene == 2) y += 21;
    float side = fabsf(heading);
    unsigned view = side < .25f ? M_TURTLE_FRONT : side < .64f ? M_TURTLE_OBLIQUE : M_TURTLE_SIDE;
    float dive = 0;
    if (s->dive_age >= 0) {
        float f = s->dive_age / dive_duration;
        dive = sinf(tau * .5f * sqrtf(f));
        dive *= dive;
    }
    y += 42 * dive;
    float scale = .79f + .32f * near - .17f * dive;
    float width = (65 + 42 * side) * scale, height = (55 - 3 * side) * scale;
    pose(&out[SHOAL_FAUNA_TURTLE], view, t * 7.0f + .8f * sinf(2 * cycle) + 3 * dive, x, y, width, height,
         heading < 0, near - .68f * dive < .50f);

    out[SHOAL_FAUNA_SHARK] = (ShoalFaunaPose){0};
    if (scene != 1 || s->shark_age < 0 || s->shark_age >= visit_duration) return;
    float u = s->shark_age / visit_duration;
    float approach = sinf(u * tau * .5f);
    float size = 155 + 34 * approach;
    x = -100 + u * (WIDTH + 200);
    if (s->shark_direction < 0) x = WIDTH - x;
    y = 166 + 33 * approach + 2.4f * sinf(s->shark_age * 1.55f);
    pose(&out[SHOAL_FAUNA_SHARK], M_SHARK, s->shark_age * 8.55f, x, y, size, size * .392f,
         s->shark_direction < 0, true);
}

static void refresh(ShoalFauna *s, unsigned scene)
{
    s->scene = (int)scene;
    locate(s, scene, s->objects);
}

void shoal_fauna_init(ShoalFauna *s, uint32_t seed)
{
    memset(s, 0, sizeof(*s));
    s->rng = seed ? seed : UINT32_C(0x72af03d9);
    s->turtle_phase = -.53f + .68f * random_unit(s);
    s->dive_age = -1;
    s->shark_age = -1;
    s->shark_wait = 90 + 75 * random_unit(s);
    s->shark_direction = 1;
    refresh(s, 0);
}

void shoal_fauna_startle(ShoalFauna *s, int scene, int x, int y)
{
    if (s->scene != scene)
        refresh(s, habitat(scene));
    const ShoalFaunaPose *turtle = &s->objects[SHOAL_FAUNA_TURTLE];
    if (s->dive_age < 0 && x >= turtle->x - 12 && x < turtle->x + turtle->w + 12 &&
        y >= turtle->y - 12 && y < turtle->y + turtle->h + 12)
        s->dive_age = 0;
}

bool shoal_fauna_call(ShoalFauna *s, int scene)
{
    if ((scene != 1 && scene != 3) || s->shark_age >= 0) return false;
    s->shark_age = 0;
    s->shark_wait = 120 + 100 * random_unit(s);
    s->shark_direction = -s->shark_direction;
    refresh(s, (unsigned)scene);
    return true;
}

void shoal_fauna_step(ShoalFauna *s, float dt, int scene)
{
    if (!(dt > 0)) return;
    if (s->scene != scene)
        s->dive_age = -1;
    if (s->dive_age >= 0) {
        s->dive_age += dt;
        if (s->dive_age >= dive_duration)
            s->dive_age = -1;
    }
    s->time += dt;
    if (s->time >= 120) s->time = fmodf(s->time, 120);
    if (scene != 1 && scene != 3) {
        s->shark_age = -1;
    } else if (s->shark_age >= 0) {
        s->shark_age += dt;
        if (s->shark_age >= visit_duration) s->shark_age = -1;
    } else {
        s->shark_wait -= dt;
        if (s->shark_wait <= 0) {
            shoal_fauna_call(s, scene);
            return;
        }
    }
    refresh(s, habitat(scene));
}

static const ShoalFaunaPose *poses(const ShoalFauna *s, unsigned scene, ShoalFaunaPose scratch[SHOAL_FAUNA_OBJECTS])
{
    if ((unsigned)s->scene == scene) return s->objects;
    locate(s, scene, scratch);
    return scratch;
}

static int fauna_cam_dx(const ShoalFaunaPose *p, float cam_x)
{
    if (cam_x == 0.f)
        return 0;
    float z = (p->model == M_SHARK || p->model == M_STINGRAY) ? -105.f : (p->behind ? -55.f : 32.f);
    return (int)roundf(-cam_x * (32.0f + z * 0.1067f));
}

static inline bool fauna_sways(uint8_t model)
{
    return model == M_ANEMONE || model == M_JELLYFISH;
}

static inline int fauna_row_sway(uint8_t model, int obj_idx, int row_y, int h, unsigned sway_step)
{
    if (!fauna_sways(model) || h <= 1)
        return 0;
    // Anemones & Ferns are rooted at bottom (free tips at top); Jellyfish bell at top (trailing tentacles at bottom)!
    int free_px = (model == M_JELLYFISH) ? row_y : (h - 1 - row_y);
    int frac = (free_px * free_px * 128) / (h * h); // 0..128 quadratic flex
    int amp = (model == M_ANEMONE) ? 7 : 6;
    unsigned ph = (sway_step + (unsigned)obj_idx * 19u + (unsigned)(row_y >> 2)) & 63u;
    int w = (fauna_sine[ph] * 3 + fauna_sine[((ph * 2u) + 17u) & 63u]) >> 2; // -127..127 smooth harmonic!
    return (w * amp * frac) >> 14; // Smooth ±7px fluid current wave!
}

void shoal_fauna_footprints_3d(const ShoalFauna *s, int scene, float cam_x, bool diorama_3d,
                               ShoalFootprint *out)
{
    ShoalFaunaPose scratch[SHOAL_FAUNA_OBJECTS];
    unsigned sc = habitat(scene);
    const ShoalFaunaPose *visible = poses(s, sc, scratch);
    // Smooth 15Hz continuous liquid tentacle/frond sway (6x smoother than old 2.4fps stop-motion, low dirty cost!)
    unsigned sway_step = (unsigned)(s->time * 15.0f);
    for (int i = 0; i < SHOAL_FAUNA_OBJECTS; ++i) {
        if (diorama_3d && sc != 3 && i == SHOAL_FAUNA_FERN) {
            out[i] = (ShoalFootprint){0};
            continue;
        }
        // On Reef with SHAN real-video swaying corals, hide old pixel-art M_ANEMONE sprites!
        if (diorama_3d && sc == 3 && (i == SHOAL_FAUNA_FERN || i == SHOAL_FAUNA_BAMBOO)) {
            out[i] = (ShoalFootprint){0};
            continue;
        }
        const ShoalFaunaPose *p = &visible[i];
        bool sways = p->w > 0 && fauna_sways(p->model);
        int pad = sways ? 8 : 0;
        unsigned key = p->frame | ((unsigned)p->model << 4) | ((unsigned)p->flipped << 8) |
                       ((unsigned)p->behind << 9) | (sc << 10) |
                       (sways ? ((sway_step & 0x3fffu) << 14) : 0u);
        int extra_h = (i == SHOAL_FAUNA_BAMBOO || i == SHOAL_FAUNA_TRUMPET) ? 4 : 0;
        int dx = p->w > 0 ? fauna_cam_dx(p, cam_x) : 0;
        out[i] = (ShoalFootprint){(int16_t)(p->x + dx - pad), p->y, (int16_t)(p->w + 2 * pad),
                                  (int16_t)(p->h + extra_h), key};
    }
}

void shoal_fauna_footprints(const ShoalFauna *s, int scene, ShoalFootprint *out)
{
    shoal_fauna_footprints_3d(s, scene, 0.f, false, out);
}

typedef struct { uint16_t *out; int stride, x, y, right, bottom; } FaunaClip;

static void draw_contact_shadow(const ShoalFaunaPose *p, const FaunaClip *c)
{
    int cx = p->x + p->w / 2;
    int cy = p->y + p->h - 1;
    int rx = p->w * 3 / 8;
    if (rx < 6) rx = 6;
    if (cy + 3 <= c->y || cy - 2 >= c->bottom || cx + rx < c->x || cx - rx >= c->right)
        return;
    for (int dy = -1; dy <= 2; ++dy) {
        int py = cy + dy;
        if (py < c->y || py >= c->bottom) continue;
        int half = dy ? rx * 3 / 4 : rx;
        for (int dx = -half; dx <= half; ++dx) {
            int px = cx + dx;
            if (px < c->x || px >= c->right) continue;
            uint16_t *dst = c->out + (py - c->y) * c->stride + px - c->x;
            unsigned a = (unsigned)(1 + (half - abs(dx)) * (dy ? 2 : 4) / (half + 1));
            *dst = shoal_blend565(0x0842, *dst, a);
        }
    }
}

typedef struct {
    const uint16_t *plate;
    const uint16_t *raw_pal;
    int scene, x, y;
    uint8_t r_gain, g_gain, b_gain, night_factor;
    bool valid;
    uint16_t pal[256];
} FaunaPalCache;
static FaunaPalCache s_fauna_pal_cache[SHOAL_FAUNA_OBJECTS];

static SHOAL_IRAM void draw_pose(int obj_idx, const ShoalFaunaPose *p, unsigned scene, const uint8_t *mask,
                      const uint16_t *plate, int plate_w, int src_ox, const ShoalWaterOptics *opt,
                      const ShoalLightingState *light, uint32_t tick60, unsigned sway_step, const FaunaClip *c)
{
    (void)tick60;
    bool sways = fauna_sways(p->model);
    int pad = sways ? 8 : 0;
    int left = imax(0, imax(c->x, p->x - pad)), right = imin(WIDTH, imin(c->right, p->x + p->w + pad));
    int top = imax(0, imax(c->y, p->y)), bottom = imin(HEIGHT, imin(c->bottom, p->y + p->h));
    if (left >= right || top >= bottom) return;
    const FaunaModel *model = &fauna_models[p->model];
    const FaunaFrame *frame = model->frames + p->frame;
    const uint16_t *base_colors = model->palette[pal_scene(scene)][p->behind];
    const uint16_t *colors = base_colors;
    int caustic_amp = 0;
    if (opt && light && obj_idx >= 0 && obj_idx < SHOAL_FAUNA_OBJECTS) {
        FaunaPalCache *pc = &s_fauna_pal_cache[obj_idx];
        int cx = (p->x + p->w / 2 + src_ox) & ~7, cy = (p->y + p->h / 2) & ~7;
        if (!pc->valid || pc->plate != plate || pc->raw_pal != base_colors ||
            pc->scene != (int)scene || pc->night_factor != light->night_factor ||
            pc->r_gain != light->r_gain || pc->g_gain != light->g_gain || pc->b_gain != light->b_gain ||
            pc->x != cx || pc->y != cy) {
            uint8_t env_rgb[3];
            shoal_optics_sample_env_wide(plate, plate_w, 0, cx, cy, env_rgb);
            float z_est = p->model == M_SHARK ? -115.f : (p->behind ? -55.f : 42.f);
            if (p->model == M_JELLYFISH) {
                ShoalLightingState glow_light = *light;
                if (glow_light.r_gain < 105) glow_light.r_gain = 105;
                if (glow_light.g_gain < 115) glow_light.g_gain = 115;
                if (glow_light.b_gain < 132) glow_light.b_gain = 132;
                ShoalWaterOptics soft_opt = *opt;
                soft_opt.fog_strength = 42;
                shoal_optics_bake_palette(base_colors, pc->pal, 256, &soft_opt, &glow_light, env_rgb,
                                          z_est, (float)cy, false);
            } else {
                ShoalWaterOptics soft_opt = *opt;
                soft_opt.ambient[0] = (uint8_t)((255 + (int)opt->ambient[0]) >> 1);
                soft_opt.ambient[1] = (uint8_t)((255 + (int)opt->ambient[1]) >> 1);
                soft_opt.ambient[2] = (uint8_t)((255 + (int)opt->ambient[2]) >> 1);
                soft_opt.fog_strength = (uint8_t)((int)opt->fog_strength * 3 / 4);
                shoal_optics_bake_palette(base_colors, pc->pal, 256, &soft_opt, light, env_rgb,
                                          z_est, (float)cy, false);
            }
            pc->plate = plate;
            pc->raw_pal = base_colors;
            pc->scene = (int)scene;
            pc->x = cx;
            pc->y = cy;
            pc->night_factor = light->night_factor;
            pc->r_gain = light->r_gain;
            pc->g_gain = light->g_gain;
            pc->b_gain = light->b_gain;
            pc->valid = true;
        }
        colors = pc->pal;
        if (!p->behind && (p->model == M_TURTLE_SIDE || p->model == M_TURTLE_OBLIQUE ||
                           p->model == M_TURTLE_FRONT || p->model == M_ANEMONE ||
                           p->model == M_SEA_TURTLE))
            caustic_amp = ((int)opt->caustic_power * (int)light->caustic_scale) >> 10;
    }
    // Frame-locked caustic phase prevents stationary anemones/turtles from dirtying 60 times/sec!
    uint32_t fauna_tick = (uint32_t)p->frame * 12u;
    int dorsal_y = p->y + (p->h * 3) / 5;
    unsigned xstep = (((unsigned)frame->w << 16) + (unsigned)p->w - 1) / (unsigned)p->w;
    for (int y = top; y < bottom; ++y) {
        int rshift = sways ? fauna_row_sway(p->model, obj_idx, y - p->y, p->h, sway_step) : 0;
        int px0 = p->x + rshift;
        unsigned sy = (unsigned)((y - p->y) * frame->h / p->h);
        const uint8_t *mrow = mask ? mask + y * (WIDTH / 8) : NULL;
        uint16_t *dest = c->out + (y - c->y) * c->stride;
        const uint8_t *r = frame->pixels + frame->rows[sy];
        const uint8_t *end = frame->pixels + frame->rows[sy + 1];
        while (r < end) {
            int start = *r++, tag = *r++, n = tag & 127;
            const uint8_t *idx = r, *alpha = r + n;
            r += n + ((tag & 128) ? 0 : (n + 1) / 2);
            int l = (start * p->w + frame->w - 1) / frame->w;
            int h = ((start + n) * p->w + frame->w - 1) / frame->w;
            int lo = imax(left, px0 + (p->flipped ? p->w - h : l));
            int hi = imin(right, px0 + (p->flipped ? p->w - l : h));
            if (lo >= hi) continue;
            int sx = p->flipped ? p->w - 1 - (lo - px0) : lo - px0;
            int pos = sx * (int)xstep;
            int step = p->flipped ? -(int)xstep : (int)xstep;
            for (int x = lo; x < hi; ++x, pos += step) {
                unsigned vis = 15u;
                if (mrow) {
                    unsigned mc = (mrow[x >> 3] >> (7 - (x & 7))) & 1u;
                    int lx = x > 0 ? x - 1 : 0, rx = x < WIDTH - 1 ? x + 1 : WIDTH - 1;
                    unsigned ml = (mrow[lx >> 3] >> (7 - (lx & 7))) & 1u;
                    unsigned mr = (mrow[rx >> 3] >> (7 - (rx & 7))) & 1u;
                    unsigned cov = (mc << 1) + ml + mr;
                    if (cov == 4u) continue;
                    static const uint8_t vis_lut[5] = {15, 11, 7, 3, 0};
                    vis = vis_lut[cov];
                }
                int q_rel = (pos >> 16) - start;
                int q = imax(0, imin(n - 1, q_rel));
                unsigned a = tag & 128 ? 15u : (alpha[q / 2] >> ((q & 1) * 4)) & 15u;
                uint16_t col = colors[idx[q]];
                // Sub-pixel horizontal linear interpolation removes chunky upscaled pixels on Anemones/Turtles/Jellyfish!
                unsigned frac = (unsigned)((pos >> 12) & 15);
                if (frac && q + 1 < n && q_rel >= 0) {
                    uint16_t col1 = colors[idx[q + 1]];
                    if (col1 != col)
                        col = shoal_blend565(col1, col, frac);
                    if (!(tag & 128)) {
                        unsigned a1 = (alpha[(q + 1) / 2] >> (((q + 1) & 1) * 4)) & 15u;
                        a = (a * (16u - frac) + a1 * frac + 8u) >> 4;
                    }
                }
                if (vis < 15u) {
                    a = ((a * vis + 8u) * 17u) >> 8;
                    if (!a) continue;
                }
                if (caustic_amp > 0 && y < dorsal_y) {
                    int cv = (int)shoal_optics_caustic_at(x, y, fauna_tick, opt->current_vx);
                    if (cv > 122) {
                        int gain = 128 + (((cv - 122) * caustic_amp) >> 8);
                        if (gain > 152) gain = 152;
                        col = shoal_expose565_dither(col, gain, x, y);
                    }
                }
                uint16_t *pixel = dest + x - c->x;
                if (a < 14u)
                    col = shoal_blend565(*pixel, col, a <= 7u ? 3u : 1u);
                *pixel = shoal_blend565(col, *pixel, a);
            }
        }
    }
}

void shoal_fauna_draw_3d(const ShoalFauna *s, int scene, const uint8_t *mask,
                         const uint16_t *plate, int plate_w, int src_ox,
                         const ShoalWaterOptics *opt, const ShoalLightingState *light,
                         uint32_t tick60, float cam_x, bool diorama_3d,
                         uint16_t *pixels, int stride, int x, int y, int w, int h, bool behind)
{
    if (w <= 0 || h <= 0 || y + h < 100) return;
    unsigned sc = habitat(scene);
    ShoalFaunaPose scratch[SHOAL_FAUNA_OBJECTS];
    const ShoalFaunaPose *visible = poses(s, sc, scratch);
    unsigned sway_step = (unsigned)(s->time * 15.0f);
    FaunaClip c = {pixels, stride, x, y, x + w, y + h};
    if (behind) {
        ShoalFaunaPose sp = visible[SHOAL_FAUNA_SHARK];
        if (sp.w > 0) {
            sp.x = (int16_t)(sp.x + fauna_cam_dx(&sp, cam_x));
            draw_pose(SHOAL_FAUNA_SHARK, &sp, sc, mask, plate, plate_w, src_ox, opt, light, tick60, sway_step, &c);
        }
    }
    for (int i = 0; i < SHOAL_FAUNA_SHARK; ++i) {
        if (diorama_3d && sc != 3 && i == SHOAL_FAUNA_FERN)
            continue;
        if (diorama_3d && sc == 3 && (i == SHOAL_FAUNA_FERN || i == SHOAL_FAUNA_BAMBOO))
            continue;
        if (visible[i].behind == behind && visible[i].w > 0) {
            ShoalFaunaPose sp = visible[i];
            sp.x = (int16_t)(sp.x + fauna_cam_dx(&sp, cam_x));
            if (!behind && (i == SHOAL_FAUNA_BAMBOO || i == SHOAL_FAUNA_TRUMPET))
                draw_contact_shadow(&sp, &c);
            draw_pose(i, &sp, sc, behind ? mask : NULL, plate, plate_w, src_ox, opt, light, tick60, sway_step, &c);
        }
    }
}

void shoal_fauna_draw_lit(const ShoalFauna *s, int scene, const uint8_t *mask,
                          const uint16_t *plate, const ShoalWaterOptics *opt,
                          const ShoalLightingState *light, uint32_t tick60,
                          uint16_t *pixels, int stride, int x, int y, int w, int h, bool behind)
{
    shoal_fauna_draw_3d(s, scene, mask, plate, 1024, 0, opt, light, tick60, 0.f, false,
                        pixels, stride, x, y, w, h, behind);
}

void shoal_fauna_draw(const ShoalFauna *s, int scene, const uint8_t *mask, uint16_t *pixels,
                      int stride, int x, int y, int w, int h, bool behind)
{
    shoal_fauna_draw_lit(s, scene, mask, NULL, NULL, NULL, 0, pixels, stride, x, y, w, h, behind);
}
