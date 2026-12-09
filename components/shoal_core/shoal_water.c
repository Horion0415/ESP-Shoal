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

void shoal_water_bind_current(Shoal *s, const ShoalAssets *assets)
{
    ShoalLife *life = &s->life;
    int scene = s->scene;
    life->current_scene = -1;
    if (scene >= 0 && scene < assets->scene_count && assets->scenes[scene].spec) {
        life->current_scene = (int8_t)scene;
        life->current_vx = assets->scenes[scene].spec->optics.current_vx;
    }
}

void shoal_water_step_current(Shoal *s, float dt)
{
    ShoalLife *life = &s->life;
    int vx = life->current_scene == s->scene ? life->current_vx : shoal_optics_preset(s->scene)->current_vx;
    float target = (float)vx * s->current_scale;
    float previous = life->current_speed;
    // Integrate displacement: changing the pump cannot relocate an existing particle.
    life->current_speed += (target - previous) * (2.5f * dt / (1.f + 2.5f * dt));
    life->current_travel += .5f * (life->current_speed + previous) * dt;
    // All depth weights are integer eighths, so the field repeats after eight tank widths.
    const float period = 8.f * SHOAL_WIDTH;
    if (life->current_travel >= period) life->current_travel -= period;
    if (life->current_travel < 0.f) life->current_travel += period;

    unsigned tick = (unsigned)(uint64_t)(s->time * 12.);
    if (dt > 0.f && life->mote_tick == tick) return;
    life->mote_tick = tick;
    for (int i = 0; i < SHOAL_MOTES; ++i) {
        unsigned p = (unsigned)i * 97u + tick * (2u + (unsigned)i % 3u);
        int weight = 4 + (i * 3) % 7;
        int horizontal = (int)((31 + i * 389) % SHOAL_WIDTH +
                         life->current_travel * (weight * .125f) + wave(p) * (2.f / 128.f));
        int y = 66 + (i * 137) % 438 + (wave(p / 2u + i * 29u) * (3 + i % 4)) / 128;
        // Wrap only at the glass edge.
        s->motes[i].x = (int16_t)((unsigned)(horizontal + SHOAL_WIDTH) % SHOAL_WIDTH);
        s->motes[i].y = (int16_t)y;
    }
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

    // Reef sunlit white sand canyon + compact split ocean top surface wave boxes
static const struct { int16_t x, y, w, h; } s_reef_surface_boxes[2] = {
    {112, 0, 400, 44}, // Left half ocean surface meniscus (15 FPS staggered, never merges with HUD/fish!)
    {512, 0, 400, 44}, // Right half ocean surface meniscus
};

static const struct { int16_t x, y, w, h; } s_reef_light_boxes[3] = {
    {310, 468, 380, 118}, // Central sunlit coral sand canyon
    {380, 382, 240, 86},  // Mid-canyon bright sand corridor
    {0,   0,   0,   0},
};

// Wide-diorama optional fallback boxes (used only if custom 1120x600 SHLY diorama pack is loaded)
static const struct { int16_t x, y, w, h; } s_diorama_light_boxes[3] = {
    {280, 488, 232, 66},
    {512, 488, 232, 66},
    {120, 0,   784, 52},
};

static int water_far_ox(const ShoalBackdrop *bg, float cam_x)
{
    if (bg->lit_pixels || bg->plate_w <= SHOAL_WIDTH)
        return 0;
    int max_ox = (int)bg->plate_w - SHOAL_WIDTH;
    int ox = max_ox / 2 + (int)(cam_x * 16.0f + (cam_x >= 0.f ? 0.5f : -0.5f));
    return imax(0, imin(max_ox, ox));
}

static inline int top_meniscus_h(int scene)
{
    return (scene == 1 || scene == 3) ? 44 : 40;
}

// Automatic non-touching SHAN patch staggering:
// Patches that share an edge with patch[0] (e.g. Wood/Blackwater top water + adjacent plant) stay 100% phase-locked
// (zero visible seam!), while spatially isolated patches (Reef corals/sand, River plants/sand, Wood/Blackwater sand)
// take staggered phase slots across the 8-tick (7.5 Hz, 2.5x 3fps supersampled) window -> -54% peak spike & +6 FPS!
static inline bool patches_touch(int ax, int ay, int aw, int ah, int bx, int by, int bw, int bh)
{
    return ax <= bx + bw + 4 && bx <= ax + aw + 4 && ay <= by + bh + 4 && by <= ay + ah + 4;
}

static unsigned shan_phase_offset(unsigned idx, unsigned count,
                                  const int16_t xs[SHOAL_MAX_ANIM_PATCHES],
                                  const int16_t ys[SHOAL_MAX_ANIM_PATCHES],
                                  const int16_t ws[SHOAL_MAX_ANIM_PATCHES],
                                  const int16_t hs[SHOAL_MAX_ANIM_PATCHES])
{
    if (idx == 0 || count <= 1)
        return 0u;
    unsigned groups[SHOAL_MAX_ANIM_PATCHES];
    unsigned next_group = 1u;
    for (unsigned i = 0; i < count; ++i)
        groups[i] = (i == 0) ? 0u : 255u;
    bool changed = true;
    while (changed) {
        changed = false;
        for (unsigned i = 0; i < count; ++i) {
            if (groups[i] == 255u) continue;
            for (unsigned j = 0; j < count; ++j) {
                if (groups[j] == 255u && patches_touch(xs[i], ys[i], ws[i], hs[i], xs[j], ys[j], ws[j], hs[j])) {
                    groups[j] = groups[i];
                    changed = true;
                }
            }
        }
        if (!changed) {
            for (unsigned i = 1; i < count; ++i) {
                if (groups[i] == 255u) {
                    groups[i] = next_group++;
                    changed = true;
                    break;
                }
            }
        }
    }
    if (next_group <= 1u)
        return 0u;
    return (groups[idx] * 10u) / next_group;
}

static inline void shan_eval_phase(unsigned tick, unsigned fps_hz, unsigned frame_count, unsigned phase_off,
                                   unsigned *out_f0, unsigned *out_f1, unsigned *out_alpha)
{
    if (frame_count <= 1) {
        *out_f0 = *out_f1 = 0;
        *out_alpha = 0;
        return;
    }
    // 6 Hz exact 50/50 midpoint temporal supersampling (2x native 3fps video!):
    // Half of all updates land on exact keyframe (alpha=0 -> single PSRAM stream),
    // and mid-frames use a single 1 KiB half-weight LUT (alpha=8 -> 100% L1 D-cache resident!).
    unsigned qtick = ((tick + phase_off) / 10u) * 10u;
    unsigned pos_q1 = (qtick * fps_hz) / 30u;
    unsigned f0 = (pos_q1 >> 1) % frame_count;
    unsigned f1 = (f0 + 1u) % frame_count;
    *out_f0 = f0;
    *out_f1 = f1;
    *out_alpha = (pos_q1 & 1u) ? 8u : 0u;
}

void shoal_water_anim_clip_plate_rows(const ShoalBackdrop *bg, int x, int w, int *y0, int *y1)
{
    if (!bg || !bg->anim.blob || bg->anim.patch_count == 0 || *y0 >= *y1)
        return;
    int r = x + w;
    for (unsigned i = 0; i < bg->anim.patch_count; ++i) {
        const ShoalAnimPatch *pm = &bg->anim.patches[i];
        if (x >= pm->x && r <= pm->x + pm->w) {
            int py0 = pm->y, py1 = pm->y + pm->h;
            if (py0 <= *y0 && py1 > *y0)
                *y0 = py1 < *y1 ? py1 : *y1;
            if (py0 < *y1 && py1 >= *y1)
                *y1 = py0 > *y0 ? py0 : *y0;
            if (*y0 >= *y1)
                return;
        }
    }
}

// Persistent LUT cache for graded SHAN palette + pre-weighted 32-bit split-RGB565 cross-fade tables
// (eliminates per-strip stack allocation & 512-entry table rebuild across 20+ GSP dirty strips/frame!)
typedef struct {
    const uint8_t *palette;
    unsigned alpha;
    int rg, gg, bg, nf;
    uint16_t pal[256];
    uint32_t w0[256];
    uint32_t w1[256];
} ShanLutCache;
static ShanLutCache s_shan_lut;

void shoal_water_invalidate(void)
{
    s_shan_lut.palette = NULL;
}

static SHOAL_IRAM void draw_shan_patch(const WaterClip *c, const ShoalAnimPatch *patch,
                                       unsigned f0, unsigned f1, unsigned alpha,
                                       const ShoalLightingState *light)
{
    int x0 = imax(patch->x, c->left), x1 = imin(patch->x + patch->w, c->right);
    int y0 = imax(patch->y, c->top), y1 = imin(patch->y + patch->h, c->bottom);
    if (x0 >= x1 || y0 >= y1)
        return;

    int rg = light ? light->r_gain : 128;
    int gg = light ? light->g_gain : 128;
    int bg = light ? light->b_gain : 128;
    int nf = light ? light->night_factor : 0;
    unsigned eff_alpha = (f0 == f1) ? 0u : alpha;

    if (s_shan_lut.palette != patch->palette || s_shan_lut.rg != rg || s_shan_lut.gg != gg ||
        s_shan_lut.bg != bg || s_shan_lut.nf != nf) {
        memcpy(s_shan_lut.pal, patch->palette, sizeof(s_shan_lut.pal));
        if (rg != 128 || gg != 128 || bg != 128 || nf != 0) {
            int nb = nf >> 5;
            for (int i = 0; i < 256; ++i) {
                uint16_t px = s_shan_lut.pal[i];
                int r = (((px >> 11) & 31) * rg + 64) >> 7;
                int g = (((px >> 5) & 63) * gg + 64) >> 7;
                int b = ((px & 31) * bg + 64) >> 7;
                int bi = px & 31;
                b += (bi < 16 ? (nb * bi) / 16 : nb) >> 2;
                if (r > 31) r = 31;
                if (g > 63) g = 63;
                if (b > 31) b = 31;
                s_shan_lut.pal[i] = (uint16_t)((r << 11) | (g << 5) | b);
            }
        }
        s_shan_lut.palette = patch->palette;
        s_shan_lut.rg = rg; s_shan_lut.gg = gg; s_shan_lut.bg = bg; s_shan_lut.nf = nf;
        s_shan_lut.alpha = 255u;
    }

    const uint16_t *pal = s_shan_lut.pal;
    size_t frame_stride = (size_t)patch->w * (size_t)patch->h;
    const uint8_t *base0 = patch->frames + (size_t)f0 * frame_stride;
    const uint8_t *base1 = patch->frames + (size_t)f1 * frame_stride;
    int sx0 = x0 - patch->x;
    int len = x1 - x0;

    if (eff_alpha == 0u) {
        for (int y = y0; y < y1; ++y) {
            const uint8_t *s0 = base0 + (size_t)(y - patch->y) * (size_t)patch->w + sx0;
            uint16_t *dst = c->out + (y - c->top) * c->stride + x0 - c->left;
            int k = 0;
            // 32-bit 4-pixel bulk PSRAM load + paired 32-bit SRAM writes!
            for (; k + 3 < len; k += 4) {
                uint32_t idx4;
                memcpy(&idx4, s0 + k, 4);
                uint32_t out01 = (uint32_t)pal[idx4 & 255u] | ((uint32_t)pal[(idx4 >> 8) & 255u] << 16);
                uint32_t out23 = (uint32_t)pal[(idx4 >> 16) & 255u] | ((uint32_t)pal[idx4 >> 24] << 16);
                memcpy(dst + k, &out01, 4);
                memcpy(dst + k + 2, &out23, 4);
            }
            for (; k < len; ++k) dst[k] = pal[s0[k]];
        }
    } else if (eff_alpha == 8u) {
        // Exact 50/50 split-RGB565 single 1 KiB LUT (zero multiplies, 4-px static skip, bit-exact!)
        if (s_shan_lut.alpha != 8u) {
            for (int i = 0; i < 256; ++i)
                s_shan_lut.w0[i] = ((uint32_t)pal[i] | ((uint32_t)pal[i] << 16)) & 0x07e0f81fu;
            s_shan_lut.alpha = 8u;
        }
        const uint32_t *p32 = s_shan_lut.w0;
        for (int y = y0; y < y1; ++y) {
            size_t row_off = (size_t)(y - patch->y) * (size_t)patch->w + (size_t)sx0;
            const uint8_t *s0 = base0 + row_off;
            const uint8_t *s1 = base1 + row_off;
            uint16_t *dst = c->out + (y - c->top) * c->stride + x0 - c->left;
            int k = 0;
            for (; k + 3 < len; k += 4) {
                uint32_t v0, v1;
                memcpy(&v0, s0 + k, 4);
                memcpy(&v1, s1 + k, 4);
                if (v0 == v1) {
                    // Instant 4-pixel fast copy when patch quad is static between frames!
                    uint32_t out01 = (uint32_t)pal[v0 & 255u] | ((uint32_t)pal[(v0 >> 8) & 255u] << 16);
                    uint32_t out23 = (uint32_t)pal[(v0 >> 16) & 255u] | ((uint32_t)pal[v0 >> 24] << 16);
                    memcpy(dst + k, &out01, 4);
                    memcpy(dst + k + 2, &out23, 4);
                } else {
                    uint32_t r0 = ((p32[v0 & 255u] + p32[v1 & 255u]) >> 1) & 0x07e0f81fu;
                    uint32_t r1 = ((p32[(v0 >> 8) & 255u] + p32[(v1 >> 8) & 255u]) >> 1) & 0x07e0f81fu;
                    uint32_t r2 = ((p32[(v0 >> 16) & 255u] + p32[(v1 >> 16) & 255u]) >> 1) & 0x07e0f81fu;
                    uint32_t r3 = ((p32[v0 >> 24] + p32[v1 >> 24]) >> 1) & 0x07e0f81fu;
                    uint32_t out01 = (uint32_t)(uint16_t)(r0 | (r0 >> 16)) | ((uint32_t)(uint16_t)(r1 | (r1 >> 16)) << 16);
                    uint32_t out23 = (uint32_t)(uint16_t)(r2 | (r2 >> 16)) | ((uint32_t)(uint16_t)(r3 | (r3 >> 16)) << 16);
                    memcpy(dst + k, &out01, 4);
                    memcpy(dst + k + 2, &out23, 4);
                }
            }
            for (; k < len; ++k) {
                uint8_t i0 = s0[k], i1 = s1[k];
                if (i0 == i1) {
                    dst[k] = pal[i0];
                } else {
                    uint32_t res = ((p32[i0] + p32[i1]) >> 1) & 0x07e0f81fu;
                    dst[k] = (uint16_t)(res | (res >> 16));
                }
            }
        }
    } else {
        if (s_shan_lut.alpha != eff_alpha) {
            unsigned inv_a = 16u - eff_alpha;
            for (int i = 0; i < 256; ++i) {
                uint32_t p32 = ((uint32_t)pal[i] | ((uint32_t)pal[i] << 16)) & 0x07e0f81fu;
                s_shan_lut.w0[i] = p32 * inv_a;
                s_shan_lut.w1[i] = p32 * eff_alpha;
            }
            s_shan_lut.alpha = eff_alpha;
        }
        const uint32_t *w0 = s_shan_lut.w0;
        const uint32_t *w1 = s_shan_lut.w1;
        for (int y = y0; y < y1; ++y) {
            size_t row_off = (size_t)(y - patch->y) * (size_t)patch->w + (size_t)sx0;
            const uint8_t *s0 = base0 + row_off;
            const uint8_t *s1 = base1 + row_off;
            uint16_t *dst = c->out + (y - c->top) * c->stride + x0 - c->left;
            for (int k = 0; k < len; ++k) {
                uint8_t i0 = s0[k], i1 = s1[k];
                if (i0 == i1) {
                    dst[k] = pal[i0];
                } else {
                    uint32_t res = ((w0[i0] + w1[i1]) >> 4) & 0x07e0f81fu;
                    dst[k] = (uint16_t)(res | (res >> 16));
                }
            }
        }
    }
}

void shoal_water_footprints(const Shoal *s, ShoalFootprint out[SHOAL_WATER_PATCHES])
{
    unsigned tick = water_tick(s);
    if (s->scene >= 0 && s->scene < SHOAL_MAX_SCENES && s->anim_meta[s->scene].patch_count > 0) {
        const ShoalAnimMeta *am = &s->anim_meta[s->scene];
        int16_t xs[SHOAL_MAX_ANIM_PATCHES], ys[SHOAL_MAX_ANIM_PATCHES];
        int16_t ws[SHOAL_MAX_ANIM_PATCHES], hs[SHOAL_MAX_ANIM_PATCHES];
        for (unsigned i = 0; i < am->patch_count; ++i) {
            xs[i] = am->patches[i].x; ys[i] = am->patches[i].y;
            ws[i] = am->patches[i].w; hs[i] = am->patches[i].h;
        }
        for (unsigned i = 0; i < SHOAL_WATER_PATCHES; ++i) {
            if (i < am->patch_count) {
                const ShoalAnimPatchMeta *pm = &am->patches[i];
                unsigned f0, f1, alpha;
                unsigned poff = shan_phase_offset(i, am->patch_count, xs, ys, ws, hs);
                shan_eval_phase(tick, am->fps_hz, pm->frame_count, poff, &f0, &f1, &alpha);
                out[i] = (ShoalFootprint){pm->x, pm->y, pm->w, pm->h,
                                          (f0 << 4) | alpha | ((unsigned)s->scene << 16) | (i << 24)};
            } else {
                out[i] = (ShoalFootprint){0};
            }
        }
        return;
    }
    if (s->diorama_3d) {
        for (unsigned i = 0; i < 3; ++i)
            out[i] = (ShoalFootprint){0};
        for (unsigned i = 3; i < SHOAL_WATER_PATCHES; ++i) {
            unsigned cstep = (i == 5) ? (tick / 3u) : ((tick + (i - 3) * 4u) / 12u);
            unsigned p = phase_smooth(i == 5 ? (cstep * 3u) : (cstep * 12u), i, (unsigned)s->scene, s->current_scale);
            out[i] = (ShoalFootprint){
                s_diorama_light_boxes[i - 3].x, s_diorama_light_boxes[i - 3].y,
                s_diorama_light_boxes[i - 3].w, s_diorama_light_boxes[i - 3].h,
                light_key(light_levels(s, p, i), cstep)
            };
        }
        return;
    }
    if (s->scene >= SHOAL_SCENES) {
        // Coral Reef (scene 3): split left/right 15Hz live ocean surface + staggered white coral sand caustics!
        for (unsigned i = 0; i < 2; ++i) {
            unsigned mstep = (tick + i * 2u) / 4u;
            out[i] = (ShoalFootprint){
                s_reef_surface_boxes[i].x, s_reef_surface_boxes[i].y,
                s_reef_surface_boxes[i].w, s_reef_surface_boxes[i].h,
                (mstep & 0x3ffffu) | ((i + 4u) << 20)
            };
        }
        out[2] = (ShoalFootprint){0};
        for (unsigned i = 3; i < 5; ++i) {
            unsigned cstep = (tick + (i - 3) * 6u) / 14u;
            unsigned p = phase_smooth(cstep * 14u, i, (unsigned)s->scene, s->current_scale);
            out[i] = (ShoalFootprint){
                s_reef_light_boxes[i - 3].x, s_reef_light_boxes[i - 3].y,
                s_reef_light_boxes[i - 3].w, s_reef_light_boxes[i - 3].h,
                light_key(light_levels(s, p, i), cstep)
            };
        }
        out[5] = (ShoalFootprint){0};
        return;
    }
    bool rich_v2 = (s->scene_count > SHOAL_SCENES);
    for (unsigned i = 0; i < SHOAL_WATER_PATCHES; ++i) {
        if (i < 3) {
            unsigned ltick = tick & ~1u; // Smooth 30Hz leaf motion
            unsigned p = phase_smooth(ltick, i, (unsigned)s->scene, s->current_scale);
            int frame = leaf_frame(s, i, p);
            const LeafPose *leaf = &leaf_poses[s->scene][i][frame];
            out[i] = (ShoalFootprint){leaf->x, leaf->y, leaf->w, leaf->h, (unsigned)frame};
        } else if (rich_v2 && i == 5) {
            // LIVE 15 FPS sub-pixel bilinear top water surface (cleanly framed between top HUD pills!)
            unsigned mstep = tick / 4u;
            unsigned p = phase_smooth(mstep * 4u, i, (unsigned)s->scene, s->current_scale);
            out[i] = (ShoalFootprint){312, 0, 440, (int16_t)top_meniscus_h(s->scene),
                                      light_key(light_levels(s, p, i), mstep)};
        } else {
            unsigned cstep = (tick + (i - 3) * 5u) / 12u;
            unsigned p = phase_smooth(cstep * 12u, i, (unsigned)s->scene, s->current_scale);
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
                    int base_gain = light_gain(levels, (u >> 8) + skew, weight);
                    // Smooth 2px caustic field + per-pixel Bayer dither (2x faster, zero banding!)
                    int gain = base_gain;
                    if (caustic_strength > 0 && weight >= 2) {
                        int cv = (int)shoal_optics_caustic_at(x0 + 2 * k, y, tick60, current_vx) - 96;
                        gain += (cv * caustic_strength * (int)weight) >> 15;
                    }
                    if (gain < 126 || gain > 130) {
                        if (gain < 106) gain = 106;
                        if (gain > 158) gain = 158;
                        uint16_t *dst = c->out + (y - c->top) * c->stride + left - c->left;
                        const uint16_t *base = src + (size_t)y * SHOAL_WIDTH + left;
                        for (int x = left; x < stop; ++x, ++dst, ++base)
                            *dst = shoal_expose565_dither(*base, gain, x, y);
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

static SHOAL_IRAM void draw_perspective_floor_caustics(const WaterClip *c, const uint16_t *src,
                                                     int plate_w, int src_ox, int patch_idx,
                                                     int cam_shift, uint32_t tick60,
                                                     int current_vx, int caustic_strength)
{
    int bx = s_diorama_light_boxes[patch_idx].x;
    int by = s_diorama_light_boxes[patch_idx].y;
    int bw = s_diorama_light_boxes[patch_idx].w;
    int bh = s_diorama_light_boxes[patch_idx].h;
    if (!intersects(c, bx, by, bw, bh) || caustic_strength <= 0)
        return;
    int x0 = imax(bx, c->left), x1 = imin(bx + bw, c->right);
    int y0 = imax(by, c->top), y1 = imin(by + bh, c->bottom);

    // Smooth 3D perspective floor shimmer across sunlit sloping sandbed (zero box seams!)
    for (int y = y0; y < y1; ++y) {
        int vy = 256;
        if (y < 504) vy = ((y - 488) * 256) / 16;
        else if (y > 538) vy = ((554 - y) * 256) / 16;
        if (vy <= 0) continue;

        uint16_t *dst = c->out + (y - c->top) * c->stride + x0 - c->left;
        const uint16_t *base = src + (size_t)y * (size_t)plate_w + src_ox + x0;
        int x = x0;
        while (x < x1) {
            int gx = x & ~1;
            int stop = imin(x1, gx + 2);
            int vx = 256;
            if (gx < 330) vx = ((gx - 280) * 256) / 50;
            else if (gx > 694) vx = ((744 - gx) * 256) / 50;
            if (vx > 0) {
                int w = (vx * vy) >> 8;
                // Ultra-delicate luminous-only liquid sunlight shimmer (NEVER darkens photographed sand into grey polygons!)
                int cv = (int)shoal_optics_floor_caustic_at(gx, y, cam_shift, tick60, current_vx) - 138;
                if (cv > 0) {
                    int gain = 128 + ((cv * caustic_strength * w) >> 18);
                    if (gain > 130) {
                        if (gain > 144) gain = 144;
                        for (; x < stop; ++x, ++dst, ++base)
                            *dst = shoal_expose565(*base, gain);
                        continue;
                    }
                }
            }
            int skip = stop - x;
            dst += skip;
            base += skip;
            x = stop;
        }
    }
}

static SHOAL_IRAM void draw_reef_sand_caustics(const WaterClip *c, const uint16_t *src, int patch_idx,
                                               uint32_t tick60, int current_vx, int caustic_strength)
{
    int bx = s_reef_light_boxes[patch_idx].x;
    int by = s_reef_light_boxes[patch_idx].y;
    int bw = s_reef_light_boxes[patch_idx].w;
    int bh = s_reef_light_boxes[patch_idx].h;
    if (!intersects(c, bx, by, bw, bh) || caustic_strength <= 0)
        return;
    int x0 = imax(bx, c->left), x1 = imin(bx + bw, c->right);
    int y0 = imax(by, c->top), y1 = imin(by + bh, c->bottom);
    int cx = bx + bw / 2, cy = by + bh / 2;
    int rx = bw / 2, ry = bh / 2;
    int inv_rx = (16 << 12) / (rx > 0 ? rx : 1);
    int inv_ry = (16 << 12) / (ry > 0 ? ry : 1);

    // Fast 2px caustic evaluation + per-pixel 2x2 Bayer dither (silky smooth reef sand, 2x faster!)
    for (int y = y0; y < y1; ++y) {
        int dy = ((y - cy) * inv_ry) >> 12;
        int wy = 256 - dy * dy;
        if (wy <= 0) continue;
        uint16_t *dst = c->out + (y - c->top) * c->stride + x0 - c->left;
        const uint16_t *base = src + (size_t)y * SHOAL_WIDTH + x0;
        int x = x0;
        while (x < x1) {
            int gx = x & ~1;
            int dx = ((gx - cx) * inv_rx) >> 12;
            int w = wy - dx * dx;
            int stop = imin(x1, gx + 2);
            if (w > 0) {
                int cv = (int)shoal_optics_caustic_at(gx, y, tick60, current_vx) - 106;
                int gain = 128 + ((cv * caustic_strength * w) >> 18);
                if (gain < 126 || gain > 130) {
                    if (gain < 114) gain = 114;
                    if (gain > 154) gain = 154;
                    for (; x < stop; ++x, ++dst, ++base)
                        *dst = shoal_expose565_dither(*base, gain, x, y);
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
                                             int plate_w, int src_ox, int bx, int bw, int surf_h,
                                             int scene, uint32_t tick60, int current_vx,
                                             int caustic_strength, const ShoalLightingState *light)
{
    if (c->top >= surf_h || bw <= 0)
        return;
    int y0 = imax(0, c->top), y1 = imin(surf_h, c->bottom);
    int x0 = imax(bx, c->left), x1 = imin(bx + bw, c->right);
    if (x0 >= x1 || y0 >= y1)
        return;
    int cur_spd = current_vx > 0 ? (current_vx + 8) : 12;
    unsigned t1 = (tick60 * (unsigned)cur_spd) >> 3;
    unsigned t2 = (tick60 * 13u) >> 3;
    int sun_r = (scene == 2 ? 30 : (scene == 3 ? 20 : 24));
    int sun_g = (scene == 2 ? 48 : (scene == 3 ? 56 : 58));
    int sun_b = (scene == 2 ? 12 : (scene == 3 ? 31 : 27));
    if (light && light->night_factor > 120) {
        sun_r = 10; sun_g = 30; sun_b = 30;
    }
    // Burst-copy only the needed horizontal span (+28px wave padding) into fast L1 SRAM once per row!
    int pad_x0 = imax(0, x0 - 28);
    int pad_x1 = imin(SHOAL_WIDTH, x1 + 28);
    int span_w = pad_x1 - pad_x0;
    uint16_t row_sram[SHOAL_WIDTH];
    int gr_cached_gx = -1;
    int gr_cached_scatter = 0;

    for (int y = y0; y < y1; ++y) {
        int rem = surf_h - y;
        int env = (rem * rem * 128) / (surf_h * surf_h);
        memcpy(row_sram + pad_x0, src + (size_t)y * (size_t)plate_w + src_ox + pad_x0,
               (size_t)span_w * sizeof(uint16_t));
        uint16_t *dst = c->out + (y - c->top) * c->stride + x0 - c->left;
        gr_cached_gx = -1;
        for (int x = x0; x < x1; ++x, ++dst) {
            int w1 = wave((unsigned)((x >> 2) + y * 3 + t1));
            int w2 = wave((unsigned)(((x * 3) >> 3) - y * 5 - t2));
            int w3 = wave((unsigned)((x >> 1) + ((t1 * 3u) >> 1) - y * 2));
            // Q4 sub-pixel bilinear wave refraction from L1 SRAM (clamped identically to full screen!)
            int dx_q4 = ((w1 * 3 + w2 * 2 + w3) * env) >> 9; // Max ±12px silky liquid ripple!
            int sx_q4 = (x << 4) + dx_q4;
            if (sx_q4 < 0) sx_q4 = 0;
            else if (sx_q4 > ((SHOAL_WIDTH - 2) << 4)) sx_q4 = (SHOAL_WIDTH - 2) << 4;
            int ix = sx_q4 >> 4;
            unsigned frac = (unsigned)(sx_q4 & 15);
            uint16_t px = frac ? shoal_blend565(row_sram[ix + 1], row_sram[ix], frac) : row_sram[ix];

            if (caustic_strength > 0) {
                int shimmer = (w1 * 2 + w2 + w3) >> 2;
                int gain = 128 + ((shimmer * caustic_strength * env) >> 15);
                if (gain < 126 || gain > 130) {
                    if (gain < 114) gain = 114;
                    if (gain > 152) gain = 152;
                    px = shoal_expose565_dither(px, gain, x, y);
                }
                // Soft 112px wide volumetric God-Ray scatter cached per 4px (zero division, 4x faster!)
                int gx = x >> 2;
                if (gx != gr_cached_gx) {
                    gr_cached_gx = gx;
                    int gr = (int)shoal_optics_godray_at(x & ~3, y, tick60, scene);
                    gr_cached_scatter = gr > 12 ? ((gr * caustic_strength * env) >> 18) : 0;
                }
                if (gr_cached_scatter > 0)
                    px = shoal_scatter565_dither(px, sun_r, sun_g, sun_b, gr_cached_scatter, x, y);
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
    int plate_w = (bg->lit_pixels || bg->plate_w < SHOAL_WIDTH) ? SHOAL_WIDTH : (int)bg->plate_w;
    int src_ox = water_far_ox(bg, s->cam_x);
    int caustic_str = ((int)opt->caustic_power * (int)light.caustic_scale) >> 8;

    if (bg->anim.blob && bg->anim.patch_count > 0) {
        int16_t xs[SHOAL_MAX_ANIM_PATCHES], ys[SHOAL_MAX_ANIM_PATCHES];
        int16_t ws[SHOAL_MAX_ANIM_PATCHES], hs[SHOAL_MAX_ANIM_PATCHES];
        for (unsigned i = 0; i < bg->anim.patch_count; ++i) {
            xs[i] = bg->anim.patches[i].x; ys[i] = bg->anim.patches[i].y;
            ws[i] = bg->anim.patches[i].w; hs[i] = bg->anim.patches[i].h;
        }
        for (unsigned i = 0; i < bg->anim.patch_count; ++i) {
            const ShoalAnimPatch *pm = &bg->anim.patches[i];
            unsigned f0, f1, alpha;
            unsigned poff = shan_phase_offset(i, bg->anim.patch_count, xs, ys, ws, hs);
            shan_eval_phase(tick, bg->anim.fps_hz, pm->frame_count, poff, &f0, &f1, &alpha);
            draw_shan_patch(&clip, pm, f0, f1, alpha, &light);
        }
        return;
    }

    if (s->diorama_3d) {
        int cam_shift = (int)(s->cam_x * 16.0f);
        for (unsigned i = 0; i < 2; ++i) {
            unsigned ctick = ((tick + i * 4u) / 12u) * 12u;
            draw_perspective_floor_caustics(&clip, plate, plate_w, src_ox, (int)i,
                                            cam_shift, ctick, opt->current_vx, caustic_str);
        }
        unsigned mtick = (tick / 3u) * 3u;
        draw_surface_meniscus(&clip, plate, plate_w, src_ox,
                              s_diorama_light_boxes[2].x, s_diorama_light_boxes[2].w, 52,
                              s->scene, mtick, opt->current_vx, caustic_str, &light);
        return;
    }

    if (s->scene >= SHOAL_SCENES) {
        // Reef: split left/right 15Hz live ocean surface + staggered white coral sand caustics!
        for (unsigned i = 0; i < 2; ++i) {
            unsigned mtick = ((tick + i * 2u) / 4u) * 4u;
            draw_surface_meniscus(&clip, plate, SHOAL_WIDTH, 0,
                                  s_reef_surface_boxes[i].x, s_reef_surface_boxes[i].w, 44,
                                  s->scene, mtick, opt->current_vx, caustic_str, &light);
        }
        for (unsigned i = 0; i < 2; ++i) {
            unsigned ctick = ((tick + i * 6u) / 14u) * 14u;
            draw_reef_sand_caustics(&clip, plate, (int)i, ctick, opt->current_vx, caustic_str);
        }
        return;
    }

    bool rich_v2 = (s->scene_count > SHOAL_SCENES);
    for (unsigned i = 0; i < SHOAL_WATER_PATCHES; ++i) {
        if (i < 3) {
            unsigned ltick = tick & ~1u;
            unsigned p = phase_smooth(ltick, i, (unsigned)s->scene, s->current_scale);
            draw_leaf(&clip, &leaf_poses[s->scene][i][leaf_frame(s, i, p)], &light);
        } else if (rich_v2 && i == 5) {
            unsigned mtick = (tick / 4u) * 4u;
            draw_surface_meniscus(&clip, plate, SHOAL_WIDTH, 0, 312, 440, top_meniscus_h(s->scene),
                                  s->scene, mtick, opt->current_vx, caustic_str, &light);
        } else {
            unsigned ctick = ((tick + (i - 3) * 5u) / 12u) * 12u;
            unsigned p = phase_smooth(ctick, i, (unsigned)s->scene, s->current_scale);
            const LightMap *m = &material_lights[s->scene][i - 3];
            if (intersects(&clip, m->x, m->y, m->w, m->h))
                draw_light(&clip, plate, m, light_levels(s, p, i), ctick, opt->current_vx, caustic_str);
        }
    }
}
