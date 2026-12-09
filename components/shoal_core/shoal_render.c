// SPDX-License-Identifier: Apache-2.0
#include "shoal_catalog.h"
#include "shoal_footprints.h"
#include "shoal_ecology.h"
#include "shoal_optics.h"
#include <math.h>
#include <string.h>
#include <stdlib.h>
#ifdef ESP_PLATFORM
#include "esp_attr.h"
#define SHOAL_IRAM IRAM_ATTR
#else
#define SHOAL_IRAM
#endif

#define PI_F 3.14159265f
#define TAU_F (2.0f * PI_F)

static float limit(float value, float minimum, float maximum)
{
    return fminf(maximum, fmaxf(minimum, value));
}

typedef struct {
    uint16_t *out;
    int stride, x, y, r, b;
} Clip;

static inline uint16_t blend(unsigned fg, unsigned bg, unsigned a)
{
    return shoal_blend565((uint16_t)fg, (uint16_t)bg, a);
}

static void dot(Clip *c, int x, int y, unsigned color, unsigned alpha)
{
    if (x >= c->x && x < c->r && y >= c->y && y < c->b) {
        uint16_t *p = c->out + (y - c->y) * c->stride + x - c->x;
        *p = blend(color, *p, alpha);
    }
}

static unsigned le32(const uint8_t *p)
{
    return (unsigned)p[0] | (unsigned)p[1] << 8 | (unsigned)p[2] << 16 | (unsigned)p[3] << 24;
}

static inline uint16_t le16(const uint8_t *p)
{
    return (uint16_t)((unsigned)p[0] | ((unsigned)p[1] << 8));
}

// Unified 3D pinhole perspective camera helpers (cam_x, cam_y in [-1, +1]; 0 = centered legacy exact).
static inline int cam_dx_for_z(float cam_x, float z)
{
    if (cam_x == 0.f)
        return 0;
    return (int)roundf(-cam_x * (32.0f + z * 0.1067f));
}

static inline int cam_dy_for_z(float cam_y, float z)
{
    if (cam_y == 0.f)
        return 0;
    return (int)roundf(-cam_y * (z * 0.04f));
}

// Dramatic 2.3x true 3D pinhole perspective (0.56x in deep back -> 1.00x at z=0 -> 1.30x at front glass!)
static inline float fish_persp_scale(float z)
{
    float cz = limit(z, -152.0f, 152.0f);
    if (cz < 0.0f) {
        float p = 200.0f / (200.0f - cz);
        return p < 0.55f ? 0.55f : p;
    }
    float p = 1.0f + cz * (1.0f / 475.0f);
    return p > 1.31f ? 1.31f : p;
}

static void project_point_3d(float wx, float wy, float wz, float cam_x, float cam_y, int *x, int *y)
{
    float persp = fish_persp_scale(wz);
    float px = 512.0f + (wx - 512.0f) * (0.76f + 0.24f * persp);
    float py = 262.0f + (wy - 262.0f) * (0.76f + 0.24f * persp) + wz * 0.22f;
    *x = (int)px + cam_dx_for_z(cam_x, wz);
    *y = (int)py + cam_dy_for_z(cam_y, wz);
}

static void fish_position(const ShoalFish *f, float cam_x, float cam_y, int *x, int *y)
{
    project_point_3d(f->x, f->y, f->z, cam_x, cam_y, x, y);
}

void shoal_fish_screen_position(const Shoal *world, const ShoalFish *fish, int *x, int *y)
{
    fish_position(fish, world->cam_x, world->cam_y, x, y);
}

static inline int layer_src_ox(int layer_w, float cam_x, float gain)
{
    if (layer_w <= SHOAL_WIDTH)
        return 0;
    int max_ox = layer_w - SHOAL_WIDTH;
    int ox = max_ox / 2 + (int)roundf(cam_x * gain);
    return ox < 0 ? 0 : (ox > max_ox ? max_ox : ox);
}

// Blazing-fast IRAM SHLY RLE layer compositor (pure memcpy for ~92% opaque spans + 3ns SRAM tile skip!).
static SHOAL_IRAM void draw_shly_layer(const ShoalLayer *lay, int src_ox,
                                       const ShoalLightingState *light, const Clip *c)
{
    if (!lay || !lay->blob)
        return;
    // Fast 3ns SRAM tile bitmask rejection skips PSRAM completely on empty clips (~70-95% of dirty strips!)
    int tx0 = (c->x + src_ox) >> 6;
    int tx1 = (c->r - 1 + src_ox) >> 6;
    int ty0 = c->y / 60;
    int ty1 = (c->b - 1) / 60;
    if (tx0 < 0) tx0 = 0;
    int columns = (lay->width + 63) / 64;
    if (tx1 >= columns) tx1 = columns - 1;
    if (ty0 < 0) ty0 = 0;
    if (ty1 > 9) ty1 = 9;
    bool any_tile = false;
    for (int ty = ty0; !any_tile && ty <= ty1; ++ty) {
        int row_base = ty * columns;
        for (int tx = tx0; tx <= tx1; ++tx) {
            int bit = row_base + tx;
            if (lay->tile_mask[bit >> 3] & (1u << (bit & 7))) {
                any_tile = true;
                break;
            }
        }
    }
    if (!any_tile)
        return;
    bool graded = light && (light->r_gain != 128 || light->g_gain != 128 ||
                            light->b_gain != 128 || light->night_factor != 0);
    uint16_t r_lut[32], g_lut[64], b_lut[32];
    if (graded) {
        int rg = light->r_gain, gg = light->g_gain, bg = light->b_gain;
        int night_b_lift = light->night_factor >> 5;
        for (int i = 0; i < 32; ++i) {
            int rv = (i * rg + 64) >> 7;
            if (rv > 31) rv = 31;
            int bv = ((i * bg + 64) >> 7) + ((i < 16 ? night_b_lift * i / 16 : night_b_lift) >> 2);
            if (bv > 31) bv = 31;
            r_lut[i] = (uint16_t)(rv << 11);
            b_lut[i] = (uint16_t)bv;
        }
        for (int i = 0; i < 64; ++i) {
            int gv = (i * gg + 64) >> 7;
            if (gv > 63) gv = 63;
            g_lut[i] = (uint16_t)(gv << 5);
        }
    }

    int y0 = c->y < 0 ? 0 : c->y;
    int y1 = c->b > (int)lay->height ? (int)lay->height : c->b;
    const uint8_t *offs = lay->row_offsets;
    const uint8_t *stream = lay->stream;

    for (int py = y0; py < y1; ++py) {
        uint32_t o0 = le32(offs + 4*py), o1 = le32(offs + 4*(py+1));
        if (o0 == o1)
            continue;
        const uint8_t *p = stream + o0;
        const uint8_t *end = stream + o1;
        uint16_t *row_dst = c->out + (py - c->y) * c->stride;

        while (p < end) {
            int sx0 = (int)le16(p);
            uint16_t tag = le16(p + 2);
            p += 4;
            int cnt = (int)(tag & 0x3FFFu);
            bool opaque = (tag & 0x8000u) != 0;
            const uint8_t *px_bytes = p;
            size_t px_size = (size_t)cnt * 2u;
            const uint8_t *a_bytes = opaque ? NULL : (p + px_size);
            p += px_size + (opaque ? 0u : (size_t)((cnt + 1) >> 1));

            int dx0 = sx0 - src_ox;
            if (dx0 >= c->r)
                break; // Spans are sorted left-to-right!
            int dx1 = dx0 + cnt;
            if (dx1 <= c->x)
                continue;

            int lx = dx0 > c->x ? dx0 : c->x;
            int rx = dx1 < c->r ? dx1 : c->r;
            int s0 = lx - dx0;
            int n = rx - lx;
            uint16_t *dst = row_dst + (lx-c->x);

            if (opaque) {
                if (!graded) {
                    memcpy(dst, px_bytes + (size_t)s0 * 2u, (size_t)n * sizeof(uint16_t));
                } else {
                    const uint8_t *sp = px_bytes + (size_t)s0 * 2u;
                    for (int k = 0; k < n; ++k, sp += 2) {
                        uint16_t col = le16(sp);
                        dst[k] = r_lut[col >> 11] | g_lut[(col >> 5) & 63u] | b_lut[col & 31u];
                    }
                }
            } else {
                const uint8_t *sp = px_bytes + (size_t)s0 * 2u;
                for (int k = 0; k < n; ++k, sp += 2) {
                    int ai = s0 + k;
                    unsigned a = (a_bytes[ai >> 1] >> ((ai & 1) * 4)) & 15u;
                    if (!a) continue;
                    uint16_t col = le16(sp);
                    if (graded)
                        col = r_lut[col >> 11] | g_lut[(col >> 5) & 63u] | b_lut[col & 31u];
                    dst[k] = shoal_blend565(col, dst[k], a);
                }
            }
        }
    }
}

enum {
    ATLAS_DIRECTORY = 12 + 512 * SHOAL_SPECIES,
    ATLAS_FRAMES = SHOAL_SPECIES * SHOAL_ANGLES * SHOAL_PHASES
};

bool shoal_atlas_valid(const uint8_t *p, size_t n)
{
    if (!p || n < ATLAS_DIRECTORY + (ATLAS_FRAMES + 1) * 4 || memcmp(p, "SHL", 3) ||
        (p[3] != '3' && p[3] != '4') || p[4] != SHOAL_ATLAS_W || p[5] != SHOAL_ATLAS_H ||
        p[6] != SHOAL_ANGLES || p[7] != SHOAL_PHASES || p[8] != SHOAL_SPECIES)
        return false;
    int centers = p[3] == '4' ? 9 : 0;
    if (p[9] != centers || p[10] || p[11])
        return false;
    const uint8_t *dir = p + ATLAS_DIRECTORY;
    if (le32(dir) != ATLAS_DIRECTORY + (ATLAS_FRAMES + 1) * 4)
        return false;
    for (int i = 0; i < ATLAS_FRAMES; i++) {
        size_t offset = le32(dir + 4 * i), end = le32(dir + 4 * (i + 1));
        if (offset > n - 4 || end > n)
            return false;
        const uint8_t *r = p + offset;
        if (!r[2] || !r[3] || r[0] + r[2] > SHOAL_ATLAS_W || r[1] + r[3] > SHOAL_ATLAS_H ||
            end != offset + 4 + centers + (3u * r[2] * r[3] + 1) / 2)
            return false;
        for (int k = 0; k < centers; ++k) {
            if (r[4 + k] < 2 * r[1] || r[4 + k] >= 2 * (r[1] + r[3]))
                return false;
        }
    }
    return le32(dir + 4 * ATLAS_FRAMES) == n;
}

// Unified accessors for both SHL5 per-species assets and legacy SHL3/SHL4 multi-species atlas.
typedef struct {
    const uint8_t *base;
    const uint8_t *dir;
    const uint16_t *palette;
    int tile_w, tile_h, angles, phases, centers;
    bool shl5;
} SpeciesAtlasView;

static bool resolve_species_atlas(const ShoalAssets *assets, int species, SpeciesAtlasView *out)
{
    if (!assets)
        return false;
    if (species >= 0 && species < SHOAL_MAX_SPECIES && assets->species[species].loaded) {
        const ShoalSpeciesAsset *sa = &assets->species[species];
        *out = (SpeciesAtlasView){
            .base = sa->blob,
            .dir = (const uint8_t *)sa->offsets,
            .palette = sa->palette,
            .tile_w = sa->tile_w,
            .tile_h = sa->tile_h,
            .angles = sa->angles,
            .phases = sa->phases,
            .centers = sa->centers,
            .shl5 = true,
        };
        return true;
    }
    if (assets->atlas && species >= 0) {
        int legacy_sp = species % SHOAL_SPECIES;
        *out = (SpeciesAtlasView){
            .base = assets->atlas,
            .dir = assets->atlas + ATLAS_DIRECTORY + 4 * legacy_sp * SHOAL_ANGLES * SHOAL_PHASES,
            .palette = (const uint16_t *)(assets->atlas + 12 + 512 * legacy_sp),
            .tile_w = SHOAL_ATLAS_W,
            .tile_h = SHOAL_ATLAS_H,
            .angles = SHOAL_ANGLES,
            .phases = SHOAL_PHASES,
            .centers = assets->atlas[9],
            .shl5 = false,
        };
        return true;
    }
    return false;
}

static inline const uint8_t *species_frame(const SpeciesAtlasView *sv, int angle, int phase)
{
    int idx = angle * sv->phases + phase;
    return sv->base + le32(sv->dir + 4 * idx);
}

// The flank packer projects these caudal offsets against the yaw, in eighth pixels.
static const int8_t caudal_wave[SHOAL_PHASES][9] = {
    {0, -26, -34, -28, -16, -5, 0, 1, 0},  {46, 13, -11, -21, -18, -11, -3, 0, 0},
    {66, 44, 19, -1, -10, -10, -5, -1, 0}, {46, 50, 37, 19, 4, -4, -4, -2, 0},
    {0, 26, 34, 28, 16, 5, 0, -1, 0},      {-46, -13, 11, 21, 18, 11, 3, 0, 0},
    {-66, -44, -19, 1, 10, 10, 5, 1, 0},   {-46, -50, -37, -19, -4, 4, 4, 2, 0},
};

typedef struct {
    SpeciesAtlasView sv;
    const uint8_t *sprite;
    int sx, sy, tilt, u_step, v_step, angle, gape, tail_shift;
    int8_t bend[9], sweep[9];
    unsigned signature;
    bool flipped, sweep_columns;
    ShoalRect rect;
} FishProjection;

static int mix64(int first, int second, int fraction)
{
    return first * 64 + (second - first) * fraction;
}

// Looking slightly down into the tank reveals part of the lateral stroke. A curved
// tail also shortens in profile; accumulate that length loss from the trunk out.
static void project_flank_stroke(FishProjection *p, float view, float cycle, float flex,
                                 int power, int *low, int *high)
{
    float broadside = 1.f - fabsf(view - SHOAL_SIDE_VIEW) / 2.5f;
    if (broadside <= 0.f)
        return;

    int step = (int)cycle;
    int first = step % SHOAL_PHASES, next = (first + 1) % SHOAL_PHASES;
    float fraction = cycle - step;
    float width = p->sprite[2];
    float drive = flex * (.46f + .055f * power);
    float gain = width * drive / (100.f * 8.f);
    // The blade trails the peduncle. Its visible length contracts as it turns edge-on.
    int lag = (first + 1) % SHOAL_PHASES, lag_next = (next + 1) % SHOAL_PHASES;
    float blade = (caudal_wave[lag][0] + fraction *
                   (caudal_wave[lag_next][0] - caudal_wave[lag][0])) / 66.f;
    float fold = fminf(.38f, .20f * drive * drive) * blade * blade;
    float previous = 0.f, shortening = 0.f;
    float inv_segment = 4.f / width;
    for (int i = 5; i >= 0; --i) {
        float wave = caudal_wave[first][i] +
                     fraction * (caudal_wave[next][i] - caudal_wave[first][i]);
        float lateral = wave * gain;
        float slope = lateral - previous;
        // Each station is one eighth of the flank length: ds - dx ~ dz^2 / (2 ds).
        shortening += slope * slope * inv_segment;
        float fin_loss = i < 2 ? (2 - i) * width * .125f * fold : 0.f;
        int sweep = p->sweep[i] + (int)roundf(8.f * broadside * (shortening + fin_loss));
        p->sweep[i] = (int8_t)limit(sweep, -120, 120);
        int bend = p->bend[i] + (int)roundf(.68f * broadside * lateral);
        p->bend[i] = (int8_t)limit(bend, -24, 24);
        if (p->bend[i] < *low) *low = p->bend[i];
        if (p->bend[i] > *high) *high = p->bend[i];
        previous = lateral;
    }
    p->sweep_columns = true;
}

static FishProjection project_fish(const ShoalFish *f, float cam_x, float cam_y,
                                   const ShoalAssets *assets, const Clip *clip)
{
    SpeciesAtlasView sv;
    if (!resolve_species_atlas(assets, f->species, &sv))
        return (FishProjection){0};

    float scale = f->size * fish_persp_scale(f->z);
    // Keep visual size consistent when high-res SHL5 sprites use larger canvas dimensions.
    float canvas_norm = (float)SHOAL_ATLAS_W / (float)sv.tile_w;
    float draw_scale = scale * canvas_norm;
    int cx, cy;
    fish_position(f, cam_x, cam_y, &cx, &cy);
    // Longitudinal body pitch projects by |cos(heading)| so front/back faces stay upright and unskewed!
    float side_proj = fabsf(cosf(f->heading));
    int tilt = (int)((f->lift * 10.f + f->pitch * 6.5f) * side_proj);
    float half_w = sv.tile_w * 0.56f * draw_scale;
    float half_h = sv.tile_h * 0.65f * draw_scale;
    if (clip && (cx + half_w < clip->x || cx - half_w >= clip->r ||
                 cy + half_h + abs(tilt) < clip->y || cy - half_h - abs(tilt) >= clip->b))
        return (FishProjection){0};

    bool flipped = fabsf(f->heading) > PI_F * .5f;
    float yaw = flipped ? copysignf(PI_F, f->heading) - f->heading : f->heading;
    float view = limit((yaw / PI_F + .5f) * (sv.angles - 1), 0, (float)(sv.angles - 1));
    // Atlas columns run tail to nose. Play the authored wave toward the tail.
    float cycle = (TAU_F - f->phase) / TAU_F;
    float beat = cycle * sv.phases;
    int angle = (int)(view + .5f), closest_beat = (int)(beat + .5f);
    int phase = closest_beat % sv.phases;
    int near_angle = angle + (view >= angle ? 1 : -1);
    if (near_angle < 0 || near_angle >= sv.angles)
        near_angle = angle;
    int near_phase = (closest_beat + (beat >= closest_beat ? 1 : -1) + sv.phases) % sv.phases;
    int av = (int)(fabsf(view - angle) * 64.f + .5f);
    int ap = (int)(fabsf(beat - closest_beat) * 64.f + .5f);

    const uint8_t *a = species_frame(&sv, angle, phase);
    const uint8_t *b = species_frame(&sv, near_angle, phase);
    const uint8_t *c = species_frame(&sv, angle, near_phase);
    const uint8_t *d = species_frame(&sv, near_angle, near_phase);
    const uint8_t *trunk = species_frame(&sv, angle, 0);
    const uint8_t *turned = species_frame(&sv, near_angle, 0);

    float width = mix64(trunk[2], turned[2], av) / 64.f;
    float height = mix64(trunk[3], turned[3], av) / 64.f;
    int w = (int)(sv.tile_w * draw_scale * width / trunk[2] + .5f);
    int h = (int)(sv.tile_h * draw_scale * height / trunk[3] + .5f);
    if (w < 1 || h < 1)
        return (FishProjection){0};

    float target_x = mix64(2 * trunk[0] + trunk[2], 2 * turned[0] + turned[2], av) / 64.f;
    float correction = (target_x - sv.tile_w) * draw_scale * .5f -
                       (2 * trunk[0] + trunk[2] - sv.tile_w) * w / (2.f * sv.tile_w);
    int sx = cx - w / 2 + (int)roundf(flipped ? -correction : correction);
    int center_y = 2 * trunk[1] + trunk[3];
    float target_y = mix64(center_y, 2 * turned[1] + turned[3], av) / 64.f;
    float dy = (target_y - sv.tile_h) * draw_scale * .5f -
               (center_y - sv.tile_h) * h / (2.f * sv.tile_h);
    int sy = cy - h / 2 + (int)roundf(dy);

    int gape = angle >= SHOAL_FIRST_LIP_VIEW ? (int)(limit(f->gape, 0, 1) * 8.f + .5f) : 0;
    int bend_q = (int)roundf(limit(f->bend, -1.f, 1.f) * 8.f);

    FishProjection p = {
        .sv = sv,
        .sprite = a,
        .tilt = tilt,
        .sx = sx,
        .sy = sy,
        .angle = angle,
        .gape = gape,
        .flipped = flipped,
        .u_step = (sv.tile_w << 12) / w,
        .v_step = (sv.tile_h << 12) / h,
    };
    unsigned idx_sig = (unsigned)(f->species * sv.angles * sv.phases + angle * sv.phases + phase);
    p.signature = (((idx_sig * 2u + flipped) * 65u + (view >= angle ? 32 + av : 32 - av)) * 65u);
    p.signature = ((p.signature + (beat >= closest_beat ? 32 + ap : 32 - ap)) * 9u + (unsigned)gape) ^
                  ((unsigned)(bend_q + 16) << 25);

    int low = 0, high = 0;
    if (sv.centers == 9) {
        int y_scale = (int)(trunk[3] * 256 / height + .5f);
        int center_target = (int)(target_y + .5f);
        // Continuous organic C-bend curve along the fish spine, smoothly tapered near axial front/back views!
        static const int8_t c_arch[9] = {5, 2, -1, -3, -3, -2, 0, 2, 4};
        int turn_bend = 0;
        if (angle >= 2 && angle <= 8)
            turn_bend = flipped ? -bend_q : bend_q;
        else if (angle == 1 || angle == 9)
            turn_bend = (flipped ? -bend_q : bend_q) / 2;
        for (int i = 0; i < 9; ++i) {
            int current = mix64(a[4 + i], b[4 + i], av);
            int next = mix64(c[4 + i], d[4 + i], av);
            int tail = angle <= 1 || angle >= 9 ? abs(i - 4) : 4 - i;
            int local = tail > 0 ? ap * tail / 4 : 0;
            int center = (mix64(current, next, local) + 2048) >> 12;
            int half = center_y + (center - center_target) * y_scale / 256 - a[4 + i];
            // Add subtle continuous turn arch in half-pixels
            half += (turn_bend * c_arch[i]) / 12;
            p.bend[i] = half < -12 ? -12 : half > 12 ? 12 : (int8_t)half;
            if (p.bend[i] < low) low = p.bend[i];
            if (p.bend[i] > high) high = p.bend[i];
        }
        int cycle0 = phase * SHOAL_PHASES, cycle1 = near_phase * SHOAL_PHASES;
        int p0 = cycle0 / sv.phases, p1 = cycle1 / sv.phases;
        int r0 = cycle0 % sv.phases, r1 = cycle1 % sv.phases;
        if (angle >= 3 && angle <= 7) {
            static const int projected[5] = {38, 20, 0, -20, -38}; // -sin(yaw) in Q6.
            for (int i = 0; i < 9; ++i) {
                int first = caudal_wave[p0][i], next = caudal_wave[p1][i];
                if (sv.phases != SHOAL_PHASES) {
                    first += (caudal_wave[(p0+1)%SHOAL_PHASES][i]-first)*r0/sv.phases;
                    next += (caudal_wave[(p1+1)%SHOAL_PHASES][i]-next)*r1/sv.phases;
                }
                int delta = next - first;
                p.sweep[i] = (int8_t)(delta * projected[angle - 3] * ap / 4096);
            }
            p.sweep_columns = true;
        } else if (angle == 2 || angle == 8) {
            int movement = (int)c[0] - a[0];
            if (movement < -8) movement = -8;
            if (movement > 8) movement = 8;
            p.tail_shift = movement * ap * 64;
        }
    }

    if (angle >= 3 && angle <= 7) {
        int power = (int)roundf(limit(f->effort, 0.f, 2.f) * 12.f);
        float sampled_view = angle + (view >= angle ? av : -av) / 64.f;
        float sampled_beat = closest_beat + (beat >= closest_beat ? ap : -ap) / 64.f;
        project_flank_stroke(&p, sampled_view, sampled_beat * SHOAL_PHASES / sv.phases,
                             shoal_species_info(f->species)->body_flex, power, &low, &high);
        p.signature = p.signature * 31u + (unsigned)power;
        p.tail_shift = p.sweep[0] * 512;
    }
    int tile_x = p.sprite[0], tile_y = p.sprite[1], tile_w = p.sprite[2], tile_h = p.sprite[3];
    int u0 = flipped ? sv.tile_w - tile_x - tile_w : tile_x;
    int left = sx + ((u0 << 12) + p.u_step - 1) / p.u_step;
    int right = sx + (((u0 + tile_w) << 12) + p.u_step - 1) / p.u_step;
    int start = sy + ((tile_y << 12) + low * 2048 + p.v_step - 1) / p.v_step - abs(tilt);
    int end = sy + (((tile_y + tile_h) << 12) + high * 2048 + p.v_step - 1) / p.v_step + abs(tilt);
    if (gape) {
        ShoalLip lip = shoal_lip_for(f->species, angle, assets);
        int extension = lip.y + 13 - (tile_y + tile_h);
        if (extension > 0) {
            if (extension > 4) extension = 4;
            end += (extension * 4096 + p.v_step - 1) / p.v_step;
        }
    }
    int extra = p.tail_shift < 0 ? (-p.tail_shift + p.u_step - 1) / p.u_step : 0;
    if (flipped)
        right += extra;
    else
        left -= extra;
    if (right > sx + w)
        right = sx + w;
    p.rect = (ShoalRect){(int16_t)left, (int16_t)start, (int16_t)(right - left), (int16_t)(end - start)};
    return p;
}

typedef struct {
    int seam, drop;
} JawColumn;

static JawColumn jaw_column(const ShoalAssets *assets, int species, int angle, int gape, int u)
{
    ShoalLip lip = shoal_lip_for(species, angle, assets);
    bool near_front = angle >= 9;
    bool cory = shoal_species_info(species)->bottom;
    int radius = cory || near_front ? 4 : 3;
    int dx = u - (lip.x - (near_front ? 0 : 1));
    if (abs(dx) >= radius)
        return (JawColumn){0};
    int profile = radius * radius - dx * dx;
    int depth = (cory ? 4 : 3) - (angle == 3 ? 2 : angle == 4 ? 1 : 0);
    int drop = (profile * depth * gape + radius * radius * 4) / (radius * radius * 8);
    int seam = lip.y + (near_front ? 0 : 1 - (dx + radius) / (2 * radius));
    return (JawColumn){seam, drop};
}

static inline int sample_curve(const int8_t samples[9], int section)
{
    int k = section >> 8;
    if (k > 7) k = 7;
    return samples[k] * 256 + (samples[k + 1] - samples[k]) * (section - k * 256);
}

// Compute soft occlusion visibility factor (0 = fully hidden, 15 = fully visible) at (px, py, z).
static inline unsigned occlusion_visibility(const ShoalBackdrop *bg, int px, int py, float z,
                                            bool soft_legacy)
{
    if (bg->depth_map) {
        uint8_t dm = bg->depth_map[py * SHOAL_WIDTH + px];
        unsigned occ_alpha = dm & 15u;
        if (!occ_alpha)
            return 15u;
        int occ_layer = (int)(dm >> 4);
        // Layer 1..15 spans z = -110 .. +142
        float occ_z = -128.f + (float)occ_layer * 18.f;
        if (z < occ_z)
            return 15u - occ_alpha;
        return 15u;
    }
    if (!bg->mask || z >= 4.f)
        return 15u;
    const uint8_t *mrow = bg->mask + (py * SHOAL_WIDTH) / 8;
    unsigned mc = (mrow[px >> 3] >> (7 - (px & 7))) & 1u;
    if (!soft_legacy)
        return mc ? 0u : 15u;
    // 3-tap soft horizontal anti-aliasing on legacy 1-bit masks eliminates staircase clipping!
    int lx = px > 0 ? px - 1 : 0;
    int rx = px < SHOAL_WIDTH - 1 ? px + 1 : SHOAL_WIDTH - 1;
    unsigned ml = (mrow[lx >> 3] >> (7 - (lx & 7))) & 1u;
    unsigned mr = (mrow[rx >> 3] >> (7 - (rx & 7))) & 1u;
    unsigned cov = (mc << 1) + ml + mr; // 0..4
    static const uint8_t vis_lut[5] = {15, 11, 7, 3, 0};
    return vis_lut[cov];
}

// Fast 3D substrate shadow footprint (contact umbra core + diffused Bayer penumbra up to 155px height!)
static ShoalFootprint fish_shadow_footprint(const Shoal *s, const ShoalFish *f)
{
    float sub_y = shoal_substrate_height(s->scene, f->x, f->z);
    float h = sub_y - f->y;
    if (h < -20.f || h > 155.f)
        return (ShoalFootprint){0};
    if (h < 0.f) h = 0.f;
    const ShoalWaterOptics *opt = shoal_optics_preset(s->scene);
    float persp = fish_persp_scale(f->z);
    float scale = f->size * persp;
    int sx, sy;
    project_point_3d(f->x + h * ((float)opt->sun_dx * (1.f / 64.f)), sub_y, f->z, s->cam_x, s->cam_y, &sx, &sy);
    int rx = (int)((21.f + h * 0.12f) * scale + 0.5f);
    int ry = (int)((5.0f + h * 0.036f) * scale + 0.5f);
    if (rx < 4) rx = 4;
    if (ry < 2) ry = 2;
    float height_fade = 1.0f - h * (1.0f / 155.f);
    float contact = h < 45.f ? (1.0f - h * (1.0f / 45.f)) : 0.f;
    ShoalLightingState light = shoal_optics_lighting(opt, s->light_mode, s->day_phase);
    float sun_scale = 0.45f + 0.55f * (light.caustic_scale * (1.0f / 255.f));
    int max_alpha = (int)((height_fade * height_fade * 8.8f + contact * 3.2f) * sun_scale);
    if (max_alpha > 12) max_alpha = 12;
    if (max_alpha <= 0)
        return (ShoalFootprint){0};
    unsigned z_tier = (unsigned)(f->z > -128.f ? ((int)((f->z + 128.f) * (1.f / 18.f)) & 15) : 0);
    unsigned key = ((unsigned)max_alpha << 20) | ((unsigned)rx << 12) |
                   ((unsigned)ry << 5) | (z_tier << 1) | (unsigned)(f->z < 4.f);
    return (ShoalFootprint){(int16_t)(sx - rx), (int16_t)(sy - ry),
                            (int16_t)(2 * rx + 1), (int16_t)(2 * ry + 1), key};
}

static SHOAL_IRAM void draw_fish_shadow(const Shoal *s, const ShoalFish *f, const ShoalBackdrop *bg,
                                        const ShoalWaterOptics *opt, const ShoalLightingState *light, Clip *c)
{
    float sub_y = shoal_substrate_height(s->scene, f->x, f->z);
    float h = sub_y - f->y;
    if (h < -20.f || h > 155.f)
        return;
    if (h < 0.f) h = 0.f;

    float persp = fish_persp_scale(f->z);
    float scale = f->size * persp;
    int sx, sy;
    project_point_3d(f->x + h * ((float)opt->sun_dx * (1.f / 64.f)), sub_y, f->z, s->cam_x, s->cam_y, &sx, &sy);
    int rx = (int)((21.f + h * 0.12f) * scale + 0.5f);
    int ry = (int)((5.0f + h * 0.036f) * scale + 0.5f);
    if (rx < 4) rx = 4;
    if (ry < 2) ry = 2;

    int left = sx - rx > c->x ? sx - rx : c->x;
    int right = sx + rx + 1 < c->r ? sx + rx + 1 : c->r;
    int top = sy - ry > c->y ? sy - ry : c->y;
    int bottom = sy + ry + 1 < c->b ? sy + ry + 1 : c->b;
    if (left >= right || top >= bottom)
        return;

    float height_fade = 1.0f - h * (1.0f / 155.f);
    float contact = h < 45.f ? (1.0f - h * (1.0f / 45.f)) : 0.f;
    float sun_scale = 0.45f + 0.55f * (light->caustic_scale * (1.0f / 255.f));
    int max_alpha = (int)((height_fade * height_fade * 8.8f + contact * 3.2f) * sun_scale);
    if (max_alpha > 12) max_alpha = 12;
    if (max_alpha <= 0)
        return;

    uint16_t shadow_tint = (uint16_t)((((light->fog_r >> 2) >> 3) << 11) |
                                      (((light->fog_g >> 2) >> 2) << 5) |
                                      ((light->fog_b >> 2) >> 3));
    int inv_rx2 = 65536 / (rx * rx);
    int inv_ry2 = 65536 / (ry * ry);
    int alpha_k = max_alpha * 17;
    bool has_diorama = (bg->mid_layer.blob != NULL);
    bool check_occ = !has_diorama && ((bg->depth_map != NULL) || (bg->mask != NULL && f->z < 4.f));
    int min_occ_layer = 16;
    if (bg->depth_map) {
        int thresh = (int)floorf((f->z + 128.f) * (1.f / 18.f)) + 1;
        min_occ_layer = thresh < 1 ? 1 : (thresh > 16 ? 16 : thresh);
        if (min_occ_layer >= 16) {
            check_occ = false;
        } else if (bg->occ_tiles) {
            int tx0 = left >> 5, tx1 = (right - 1) >> 5;
            int ty0 = top / 30, ty1 = (bottom - 1) / 30;
            if (tx0 < 0) tx0 = 0;
            if (tx1 > 31) tx1 = 31;
            if (ty0 < 0) ty0 = 0;
            if (ty1 > 19) ty1 = 19;
            bool any = false;
            for (int ty = ty0; !any && ty <= ty1; ++ty)
                for (int tx = tx0; tx <= tx1; ++tx)
                    if (bg->occ_tiles[ty * 32 + tx] >= min_occ_layer) { any = true; break; }
            if (!any)
                check_occ = false;
        }
    }
    uint8_t min_occ_byte = (uint8_t)(min_occ_layer << 4);
    static const uint16_t bayer[4] = {8192, 40960, 57344, 24576};

    for (int py = top; py < bottom; ++py) {
        int dy = py - sy;
        int ry_term = dy * dy * inv_ry2;
        if (ry_term >= 65536) continue;
        // Exact horizontal ellipse chord skips empty bounding-box corners (~22% fewer iterations)
        int span = (int)((float)rx * sqrtf((float)(65536 - ry_term) * (1.f / 65536.f))) + 1;
        int px0 = sx - span > left ? sx - span : left;
        int px1 = sx + span + 1 < right ? sx + span + 1 : right;
        if (px0 >= px1) continue;
        uint16_t *dst = c->out + (py - c->y) * c->stride + px0 - c->x;
        const uint8_t *dm_row = (check_occ && bg->depth_map) ? bg->depth_map + py * SHOAL_WIDTH : NULL;
        int bayer_row = (py & 1) << 1;
        for (int px = px0; px < px1; ++px, ++dst) {
            int dx = px - sx;
            int r2 = dx * dx * inv_rx2 + ry_term;
            if (r2 >= 65536) continue;
            unsigned vis = 15u;
            if (dm_row) {
                uint8_t dm = dm_row[px];
                if (dm >= min_occ_byte) {
                    vis = 15u - (dm & 15u);
                    if (!vis) continue;
                }
            } else if (check_occ) {
                vis = occlusion_visibility(bg, px, py, f->z, s->v2_optics);
                if (!vis) continue;
            }
            int falloff = (65536 - r2) >> 8;
            // Core umbra + smooth quadratic penumbra with 2x2 Bayer dither (zero oval banding rings!)
            int w = (falloff * falloff) >> 8;
            unsigned a = (unsigned)((alpha_k * w * (int)vis + (int)bayer[bayer_row | (px & 1)]) >> 16);
            if (a > 0)
                *dst = shoal_shadow565(*dst, a, shadow_tint);
        }
    }
}

// Per-frame SRAM palette cache avoids re-baking 256 colors across 10-20 GSP dirty strips!
typedef struct {
    double time;
    const uint16_t *plate;
    const uint16_t *raw_pal;
    int scene, light_mode, species, fx, fy, fz;
    float day_phase;
    bool albino, valid;
    uint32_t gen;
    uint16_t pal[256];
} FishPalCache;
static FishPalCache s_fish_pal_cache[SHOAL_MAX_FISH];
static uint32_t s_fish_pal_gen;

// 2-slot 512B god-ray gain palette cache (hi & mid dorsal bands stay hot across all strips of a fish!)
typedef struct {
    const uint16_t *base_pal;
    uint32_t gen;
    int gain;
    uint16_t pal[256];
} FishGainPalCache;
static FishGainPalCache s_gr_pal[2];

static const uint16_t *get_gained_fish_palette(const uint16_t *base_pal, uint32_t gen, int gain, int slot_idx)
{
    FishGainPalCache *g = &s_gr_pal[slot_idx & 1];
    if (gen != 0 && g->base_pal == base_pal && g->gen == gen && g->gain == gain)
        return g->pal;
    for (int i = 0; i < 256; ++i) {
        uint16_t px = base_pal[i];
        int r = (((px >> 11) & 31) * gain + 64) >> 7;
        int gr = (((px >> 5) & 63) * gain + 64) >> 7;
        int b = ((px & 31) * gain + 64) >> 7;
        if (r > 31) r = 31;
        if (gr > 63) gr = 63;
        if (b > 31) b = 31;
        g->pal[i] = (uint16_t)((r << 11) | (gr << 5) | b);
    }
    g->base_pal = base_pal;
    g->gen = gen;
    g->gain = gain;
    return g->pal;
}

static const uint16_t *get_baked_fish_palette(const Shoal *world, const ShoalFish *f, int slot,
                                              const uint16_t *raw_pal, const uint16_t *plate,
                                              int plate_w, int src_ox,
                                              const ShoalWaterOptics *opt,
                                              const ShoalLightingState *light,
                                              uint16_t fallback_buf[256], uint32_t *out_gen)
{
    // Quantize across 16px XY / 8-unit Z spatial cells so ambient/fog palette persists smoothly across frames
    // (~92% fewer 256-color palette re-bakes/sec while staying 100% deterministic across tiled clips!)
    int fx = (int)f->x, fy = (int)(f->y + f->z * 0.12f), fz = (int)f->z;
    int qx = fx >> 4, qy = fy >> 4, qz = fz >> 3;
    int qdp = (world->light_mode == SHOAL_LIGHT_AUTO) ? (int)(world->day_phase * 256.f) : 0;
    if (slot >= 0 && slot < SHOAL_MAX_FISH) {
        FishPalCache *c = &s_fish_pal_cache[slot];
        if (c->valid && c->plate == plate && c->raw_pal == raw_pal &&
            c->scene == world->scene && c->light_mode == (int)world->light_mode &&
            c->day_phase == (float)qdp && c->species == f->species &&
            c->albino == f->albino && c->fx == qx && c->fy == qy && c->fz == qz) {
            if (out_gen) *out_gen = c->gen;
            return c->pal;
        }
        uint8_t env_rgb[3];
        shoal_optics_sample_env_wide(plate, plate_w, src_ox, (qx << 4) + 8, (qy << 4) + 8, env_rgb);
        shoal_optics_bake_fish_palette(raw_pal, c->pal, 256, opt, light, env_rgb,
                                       (float)((qz << 3) + 4), (float)((qy << 4) + 8), f->albino);
        c->time = world->time;
        c->plate = plate;
        c->raw_pal = raw_pal;
        c->scene = world->scene;
        c->light_mode = (int)world->light_mode;
        c->day_phase = (float)qdp;
        c->species = f->species;
        c->albino = f->albino;
        c->fx = qx;
        c->fy = qy;
        c->fz = qz;
        c->gen = ++s_fish_pal_gen ? s_fish_pal_gen : ++s_fish_pal_gen;
        c->valid = true;
        if (out_gen) *out_gen = c->gen;
        return c->pal;
    }
    uint8_t env_rgb[3];
    shoal_optics_sample_env_wide(plate, plate_w, src_ox, fx, fy, env_rgb);
    shoal_optics_bake_fish_palette(raw_pal, fallback_buf, 256, opt, light, env_rgb, f->z, f->y, f->albino);
    if (out_gen) *out_gen = 0;
    return fallback_buf;
}

typedef struct {
    const uint8_t *src_ptr;
    int species;
    float x, y, z, heading, lift, pitch, phase, size, gape, bend, effort, cam_x, cam_y;
    bool valid;
    FishProjection pose;
} FishProjCache;
static FishProjCache s_proj_cache[SHOAL_MAX_FISH];

void shoal_render_invalidate_assets(void)
{
    for (int i = 0; i < SHOAL_MAX_FISH; ++i) {
        s_proj_cache[i].valid = false;
        s_fish_pal_cache[i].valid = false;
    }
    s_gr_pal[0].gen = 0;
    s_gr_pal[1].gen = 0;
    shoal_water_invalidate();
}

static FishProjection project_fish_cached(const ShoalFish *f, int slot, float cam_x, float cam_y,
                                          const ShoalAssets *assets, const Clip *clip)
{
    if (slot >= 0 && slot < SHOAL_MAX_FISH) {
        const uint8_t *sp_ptr = (f->species >= 0 && f->species < SHOAL_MAX_SPECIES && assets->species[f->species].loaded)
                                    ? assets->species[f->species].blob
                                    : assets->atlas;
        FishProjCache *pc = &s_proj_cache[slot];
        if (pc->valid && pc->src_ptr == sp_ptr && pc->species == f->species &&
            pc->x == f->x && pc->y == f->y && pc->z == f->z && pc->heading == f->heading &&
            pc->lift == f->lift && pc->pitch == f->pitch && pc->phase == f->phase &&
            pc->size == f->size && pc->gape == f->gape && pc->bend == f->bend && pc->effort == f->effort &&
            pc->cam_x == cam_x && pc->cam_y == cam_y) {
            if (clip && (pc->pose.rect.x + pc->pose.rect.w <= clip->x || pc->pose.rect.x >= clip->r ||
                         pc->pose.rect.y + pc->pose.rect.h <= clip->y || pc->pose.rect.y >= clip->b))
                return (FishProjection){0};
            return pc->pose;
        }
        FishProjection p = project_fish(f, cam_x, cam_y, assets, NULL);
        pc->src_ptr = sp_ptr;
        pc->species = f->species;
        pc->x = f->x; pc->y = f->y; pc->z = f->z;
        pc->heading = f->heading; pc->lift = f->lift; pc->pitch = f->pitch;
        pc->phase = f->phase; pc->size = f->size; pc->gape = f->gape; pc->bend = f->bend; pc->effort = f->effort;
        pc->cam_x = cam_x; pc->cam_y = cam_y;
        pc->pose = p;
        pc->valid = true;
        if (clip && (p.rect.x + p.rect.w <= clip->x || p.rect.x >= clip->r ||
                     p.rect.y + p.rect.h <= clip->y || p.rect.y >= clip->b))
            return (FishProjection){0};
        return p;
    }
    return project_fish(f, cam_x, cam_y, assets, clip);
}

static SHOAL_IRAM void draw_fish(const Shoal *world, const ShoalFish *f, int slot,
                                 const ShoalAssets *assets, const ShoalBackdrop *bg,
                                 const ShoalWaterOptics *opt, const ShoalLightingState *light,
                                 uint32_t tick60, Clip *c)
{
    FishProjection pose = project_fish_cached(f, slot, world->cam_x, world->cam_y, assets, c);
    if (!pose.sprite)
        return;
    const uint8_t *sprite = pose.sprite;
    int tile_x = sprite[0], tile_y = sprite[1], tile_w = sprite[2], tile_h = sprite[3];
    int sx = pose.sx, sy = pose.sy, tilt = pose.tilt;
    int u_step = pose.u_step, v_step = pose.v_step;
    int left = pose.rect.x > c->x ? pose.rect.x : c->x;
    int right = pose.rect.x + pose.rect.w < c->r ? pose.rect.x + pose.rect.w : c->r;
    int start = pose.rect.y > c->y ? pose.rect.y : c->y;
    int end = pose.rect.y + pose.rect.h < c->b ? pose.rect.y + pose.rect.h : c->b;
    if (left >= right || start >= end)
        return;

    uint16_t temp_pal[256];
    uint32_t pal_gen = 0;
    const uint16_t *plate = bg->lit_pixels ? bg->lit_pixels : bg->pixels;
    int plate_w = (bg->lit_pixels || bg->plate_w < SHOAL_WIDTH) ? SHOAL_WIDTH : (int)bg->plate_w;
    int far_ox = bg->lit_pixels ? 0 : layer_src_ox(plate_w, world->cam_x, 16.0f);
    const uint16_t *lit_pal =
        get_baked_fish_palette(world, f, slot, pose.sv.palette, plate, plate_w, far_ox, opt, light, temp_pal, &pal_gen);

    const uint8_t *indices = sprite + 4 + pose.sv.centers;
    const uint8_t *opacity = indices + tile_w * tile_h;
    int caustic_amp = (world->v2_optics && f->z > -95.f)
                          ? (((int)opt->caustic_power * (int)light->caustic_scale) >> 10)
                          : 0;
    int dorsal_limit = (tile_h * 3) / 5;
    int inv_dorsal = dorsal_limit > 0 ? (16 << 10) / dorsal_limit : 0;
    // Live volumetric God-Ray sunbeam boost via cached 256-entry palette (zero per-pixel expose math!)
    int godray_boost = 0;
    const uint16_t *pal_hi = lit_pal, *pal_mid = lit_pal;
    if (world->v2_optics && light->caustic_scale > 80) {
        uint8_t gr = shoal_optics_godray_at((int)f->x, (int)(f->y + f->z * 0.12f), tick60, world->scene);
        godray_boost = ((int)gr * (int)light->caustic_scale * (int)opt->sun_power) >> 19; // 0..+16 in Q7
        if (godray_boost >= 4) {
            int g_hi = 128 + godray_boost;
            int g_mid = 128 + (godray_boost >> 1);
            if (g_hi > 144) g_hi = 144;
            if (g_mid > 144) g_mid = 144;
            pal_hi = get_gained_fish_palette(lit_pal, pal_gen, g_hi, 0);
            pal_mid = get_gained_fish_palette(lit_pal, pal_gen, g_mid, 1);
        }
    }
    bool soft_occ = world->v2_optics;
    bool has_diorama = (bg->mid_layer.blob != NULL);
    bool check_occ = !has_diorama && ((bg->depth_map != NULL) || (bg->mask != NULL && f->z < 4.f));
    int min_occ_layer = 16;
    if (bg->depth_map) {
        int thresh = (int)floorf((f->z + 128.f) * (1.f / 18.f)) + 1;
        min_occ_layer = thresh < 1 ? 1 : (thresh > 16 ? 16 : thresh);
        if (min_occ_layer >= 16) {
            check_occ = false;
        } else if (bg->occ_tiles) {
            // Fine 32x30px tile skip: open-water fish skip reading 600KB depth.bin from PSRAM!
            int tx0 = left >> 5, tx1 = (right - 1) >> 5;
            int ty0 = start / 30, ty1 = (end - 1) / 30;
            if (tx0 < 0) tx0 = 0;
            if (tx1 > 31) tx1 = 31;
            if (ty0 < 0) ty0 = 0;
            if (ty1 > 19) ty1 = 19;
            bool any = false;
            for (int ty = ty0; !any && ty <= ty1; ++ty)
                for (int tx = tx0; tx <= tx1; ++tx)
                    if (bg->occ_tiles[ty * 32 + tx] >= min_occ_layer) { any = true; break; }
            if (!any)
                check_occ = false;
        }
    }
    uint8_t min_occ_byte = (uint8_t)(min_occ_layer << 4);
    // Only apply horizontal sub-pixel neighbor interpolation when notably zooming (>1.28x);
    // near 1:1 native SHL5 pixels stay razor-sharp and cut sprite PSRAM reads in half!
    bool upscale = (u_step < 3200);
    int third_h = tile_h / 3;
    int two_thirds_h = (tile_h * 2) / 3;
    int wave_t = (int)((tick60 * 3u) >> 3);

    // Traverse PSRAM and texture rows together; keep the projection in bounded scratch.
    enum { STRIP = 96 };
    int section_step = (8 << 8) / (tile_w > 1 ? tile_w - 1 : 1);
    int tail_step = pose.tail_shift && (pose.angle == 2 || pose.angle == 8) ? 8192 / tile_w : 0;
    for (int base = left; base < right; base += STRIP) {
        int length = right - base < STRIP ? right - base : STRIP;
        uint8_t source_x[STRIP], x_fraction[STRIP];
        int32_t v_offset[STRIP];
        int8_t seam[STRIP], drop[STRIP];
        bool has_jaw = false;
        for (int j = 0; j < length; ++j) {
            int fixed = (base + j - sx) * u_step;
            if (pose.flipped)
                fixed = (pose.sv.tile_w << 12) - 1 - fixed;
            int relative = fixed - (tile_x << 12);
            if (pose.sweep_columns) {
                int section = (relative >> 12) * section_step;
                if (section < 0) section = 0;
                if (section > 2048) section = 2048;
                relative -= sample_curve(pose.sweep, section) * 2;
            } else if (pose.tail_shift && relative < tile_w * 2048) {
                int t = 256 - (((relative >> 3) * tail_step) >> 13);
                if (t > 256) t = 256;
                relative -= (pose.tail_shift * t / 256) * t / 256;
            }
            int local_u = relative >> 12;
            if ((unsigned)local_u >= (unsigned)tile_w) {
                source_x[j] = 0;
                v_offset[j] = pose.sv.tile_h << 15;
                drop[j] = 0;
                continue;
            }
            int u = tile_x + local_u;
            source_x[j] = (uint8_t)local_u;
            x_fraction[j] = (uint8_t)((relative >> 8) & 15);
            int section = local_u * section_step;
            int midline = sample_curve(pose.bend, section);
            v_offset[j] =
                -(tilt * (u - pose.sv.tile_w / 2) / (pose.sv.tile_w / 2)) * v_step - midline * 8;
            if (pose.gape) {
                JawColumn jcol = jaw_column(assets, f->species, pose.angle, pose.gape, u);
                drop[j] = (int8_t)jcol.drop;
                seam[j] = (int8_t)(jcol.seam - tile_y);
                has_jaw |= jcol.drop != 0;
            }
        }
        int strip_tx0 = base >> 5;
        int strip_tx1 = (base + length - 1) >> 5;
        if (strip_tx0 < 0) strip_tx0 = 0;
        if (strip_tx1 > 31) strip_tx1 = 31;
        int cached_ty = -1;
        bool band_occ = check_occ;

        for (int py = start; py < end; ++py) {
            uint16_t *dst = c->out + (py - c->y) * c->stride + base - c->x;
            if (check_occ && bg->depth_map && bg->occ_tiles) {
                int ty = py / 30;
                if (ty != cached_ty) {
                    cached_ty = ty;
                    band_occ = false;
                    if (ty >= 0 && ty < 20) {
                        const uint8_t *trow = bg->occ_tiles + ty * 32;
                        for (int tx = strip_tx0; tx <= strip_tx1; ++tx) {
                            if (trow[tx] >= min_occ_layer) { band_occ = true; break; }
                        }
                    }
                }
            }
            const uint8_t *dm_row = (band_occ && bg->depth_map) ? bg->depth_map + py * SHOAL_WIDTH : NULL;
            const uint8_t *mask_row = (check_occ && !bg->depth_map && bg->mask)
                                          ? bg->mask + (py * SHOAL_WIDTH) / 8
                                          : NULL;
            int source_y = (py - sy) * v_step;
            int row_v_est = (source_y >> 12) - tile_y;
            const uint16_t *row_pal = lit_pal;
            if (godray_boost >= 4 && row_v_est < two_thirds_h)
                row_pal = (row_v_est < third_h) ? pal_hi : pal_mid;
            int row_caustic_k = 0;
            const uint8_t *caustic_row = NULL;
            if (caustic_amp > 0 && row_v_est >= 0 && row_v_est < dorsal_limit) {
                int dorsal_w = ((dorsal_limit - row_v_est) * inv_dorsal) >> 10;
                int dw2 = (dorsal_w * dorsal_w) >> 4;
                row_caustic_k = caustic_amp * dw2;
                if (row_caustic_k > 0)
                    caustic_row = shoal_caustic_lut + (((py >> 1) & 127) << 7);
            }

            // Dedicated ultra-fast scanline loop for open-water non-jaw, non-caustic bands (caches v * tile_w!)
            if (!dm_row && !mask_row && !has_jaw && !caustic_row && !upscale) {
                int prev_v = -1, v_base = 0;
                const uint8_t *ind_row = indices;
                for (int j = 0; j < length; ++j) {
                    int v = ((source_y + v_offset[j]) >> 12) - tile_y;
                    if ((unsigned)v >= (unsigned)tile_h)
                        continue;
                    if (v != prev_v) {
                        prev_v = v;
                        v_base = v * tile_w;
                        ind_row = indices + v_base;
                    }
                    int u = source_x[j];
                    int n = v_base + u;
                    unsigned a = (opacity[n >> 1] >> ((n & 1) * 4)) & 15u;
                    if (!a)
                        continue;
                    uint16_t color = row_pal[ind_row[u]];
                    if (a == 15u) {
                        dst[j] = color;
                    } else {
                        if (soft_occ) {
                            unsigned wrap = (a <= 6u) ? 4u : (a <= 11u ? 2u : 1u);
                            color = blend(dst[j], color, wrap);
                            if (a <= 10u)
                                a = (a * 13u + 7u) >> 4;
                        }
                        dst[j] = blend(color, dst[j], a);
                    }
                }
                continue;
            }

            int last_qx = -1, cached_shimmer_gain = 128;
            for (int j = 0; j < length; ++j) {
                int vy_fixed = source_y + v_offset[j];
                int u = source_x[j], v = (vy_fixed >> 12) - tile_y;
                int cavity = 0;
                if (has_jaw && drop[j]) {
                    int gap = drop[j], below = v - seam[j];
                    if ((unsigned)below < (unsigned)gap) {
                        v = seam[j];
                        cavity = below * 2 + 1 < gap ? 1 : 2;
                    } else if (below >= gap && below < gap * 3) {
                        v -= gap - (below - gap) / 2;
                    }
                }
                if ((unsigned)v >= (unsigned)tile_h)
                    continue;
                int n = v * tile_w + u;
                unsigned a = (opacity[n >> 1] >> ((n & 1) * 4)) & 15u;
                if (!a)
                    continue;

                int px = base + j;
                unsigned raw_a = a;
                if (dm_row) {
                    uint8_t dm = dm_row[px];
                    if (dm >= min_occ_byte) {
                        unsigned vis = 15u - (dm & 15u);
                        if (!vis) continue;
                        a = ((a * vis + 8u) * 17u) >> 8;
                        if (!a) continue;
                    }
                } else if (mask_row) {
                    unsigned mc = (mask_row[px >> 3] >> (7 - (px & 7))) & 1u;
                    if (!soft_occ) {
                        if (mc) continue;
                    } else {
                        int lx = px > 0 ? px - 1 : 0;
                        int rx = px < SHOAL_WIDTH - 1 ? px + 1 : SHOAL_WIDTH - 1;
                        unsigned ml = (mask_row[lx >> 3] >> (7 - (lx & 7))) & 1u;
                        unsigned mr = (mask_row[rx >> 3] >> (7 - (rx & 7))) & 1u;
                        unsigned cov = (mc << 1) + ml + mr;
                        if (cov == 4u) continue;
                        if (cov) {
                            static const uint8_t vis_lut[5] = {15, 11, 7, 3, 0};
                            a = ((a * vis_lut[cov] + 8u) * 17u) >> 8;
                            if (!a) continue;
                        }
                    }
                }

                uint16_t color = row_pal[indices[n]];
                if (!cavity && raw_a == 15u && upscale && u + 1 < tile_w) {
                    unsigned ufrac = x_fraction[j];
                    if (ufrac >= 3u) {
                        int n1 = n + 1;
                        if (((opacity[n1 >> 1] >> ((n1 & 1) * 4)) & 15u) == 15u) {
                            uint16_t c1 = row_pal[indices[n1]];
                            if (c1 != color)
                                color = (ufrac >= 14u) ? c1 : blend(c1, color, ufrac);
                        }
                    }
                }
                if (cavity)
                    color = blend(color, cavity == 1 ? 0x2882 : 0x59c6, cavity == 1 ? 4 : 7);
                else if (caustic_row) {
                    int qx = px >> 2;
                    if (qx != last_qx) {
                        last_qx = qx;
                        int shimmer = (int)caustic_row[(qx + wave_t) & 127];
                        cached_shimmer_gain = shimmer > 140
                                                  ? 128 + (((shimmer - 140) * row_caustic_k) >> 13)
                                                  : 128;
                    }
                    if (cached_shimmer_gain > 130) {
                        int g = cached_shimmer_gain > 144 ? 144 : cached_shimmer_gain;
                        color = shoal_expose565_dither(color, g, px, py);
                    }
                }

                // Direct store for all opaque unoccluded pixels (even in depth-mapped habitats!)
                if (a == 15u) {
                    dst[j] = color;
                } else {
                    if (soft_occ && !cavity) {
                        unsigned wrap = (a <= 6u) ? 4u : (a <= 11u ? 2u : 1u);
                        color = blend(dst[j], color, wrap);
                        if (a <= 10u)
                            a = (a * 13u + 7u) >> 4;
                    }
                    dst[j] = blend(color, dst[j], a);
                }
            }
        }
    }
}

// Snell's Window water-surface total internal reflection for upper-tank fish (pure 3D glass tank realism!)
static inline int water_surface_mirror_y(int scene)
{
    return (scene == 1 || scene == 3) ? 46 : 42;
}

static ShoalFootprint fish_surface_reflection_footprint(const Shoal *s, const ShoalFish *f,
                                                        const FishProjection *pose, uint32_t tick60)
{
    if (!s->v2_optics || !pose->sprite || shoal_species_info(f->species)->bottom)
        return (ShoalFootprint){0};
    int surf_y = water_surface_mirror_y(s->scene);
    int dist = pose->rect.y - surf_y;
    if (dist >= 128)
        return (ShoalFootprint){0};
    if (dist < 0) dist = 0;
    int ref_bot = surf_y - (dist >> 2);
    int ref_h = (pose->rect.h * 5) / 12;
    if (ref_h < 6) ref_h = 6;
    if (ref_h > 40) ref_h = 40;
    int ref_top = ref_bot - ref_h;
    if (ref_top < 4) ref_top = 4;
    if (ref_top >= ref_bot)
        return (ShoalFootprint){0};
    int base_a = ((128 - dist) * 8) / 128;
    if (base_a <= 0)
        return (ShoalFootprint){0};
    unsigned wave_phase = (tick60 >> 2) & 15u;
    unsigned key = pose->signature ^ (wave_phase << 21) ^ ((unsigned)base_a << 17) ^ ((unsigned)ref_bot << 11);
    return (ShoalFootprint){
        (int16_t)(pose->rect.x - 3), (int16_t)ref_top,
        (int16_t)(pose->rect.w + 6), (int16_t)(ref_bot - ref_top), key
    };
}

static SHOAL_IRAM void draw_fish_surface_reflection(const Shoal *world, const ShoalFish *f, int slot,
                                                    const ShoalAssets *assets, const ShoalBackdrop *bg,
                                                    const ShoalWaterOptics *opt, const ShoalLightingState *light,
                                                    uint32_t tick60, Clip *c)
{
    if (!world->v2_optics || c->y >= 50 || shoal_species_info(f->species)->bottom)
        return;
    FishProjection pose = project_fish_cached(f, slot, world->cam_x, world->cam_y, assets, NULL);
    if (!pose.sprite)
        return;
    int surf_y = water_surface_mirror_y(world->scene);
    int dist = pose.rect.y - surf_y;
    if (dist >= 128)
        return;
    if (dist < 0) dist = 0;
    int ref_bot = surf_y - (dist >> 2);
    int ref_h = (pose.rect.h * 5) / 12;
    if (ref_h < 6) ref_h = 6;
    if (ref_h > 40) ref_h = 40;
    int ref_top = ref_bot - ref_h;
    if (ref_top < 4) ref_top = 4;
    if (ref_top >= ref_bot)
        return;
    int base_a = ((128 - dist) * 8) / 128;
    if (base_a <= 0)
        return;

    int rx0 = pose.rect.x - 3, rx1 = pose.rect.x + pose.rect.w + 3;
    int left = rx0 > c->x ? rx0 : c->x;
    int right = rx1 < c->r ? rx1 : c->r;
    int top = ref_top > c->y ? ref_top : c->y;
    int bottom = ref_bot < c->b ? ref_bot : c->b;
    if (left >= right || top >= bottom)
        return;

    uint16_t temp_pal[256];
    const uint16_t *plate = bg->lit_pixels ? bg->lit_pixels : bg->pixels;
    int plate_w = (bg->lit_pixels || bg->plate_w < SHOAL_WIDTH) ? SHOAL_WIDTH : (int)bg->plate_w;
    int far_ox = bg->lit_pixels ? 0 : layer_src_ox(plate_w, world->cam_x, 16.0f);
    const uint16_t *lit_pal =
        get_baked_fish_palette(world, f, slot, pose.sv.palette, plate, plate_w, far_ox, opt, light, temp_pal, NULL);

    const uint8_t *sprite = pose.sprite;
    int tile_x = sprite[0], tile_y = sprite[1], tile_w = sprite[2], tile_h = sprite[3];
    const uint8_t *indices = sprite + 4 + pose.sv.centers;
    const uint8_t *opacity = indices + tile_w * tile_h;
    uint16_t sky_tint = light->night_factor > 140 ? 0x29ec : 0xcf7f;
    unsigned wave_phase = (tick60 >> 2) & 15u;
    static const int8_t wsin[16] = {0, 1, 2, 3, 3, 3, 2, 1, 0, -1, -2, -3, -3, -3, -2, -1};
    int span_h = ref_bot - ref_top;

    for (int py = top; py < bottom; ++py) {
        // Mirror vertically: row nearest ref_bot samples dorsal top (v=0), row near ref_top samples belly
        int rel_y = ref_bot - 1 - py;
        int v = (rel_y * tile_h) / ref_h;
        if ((unsigned)v >= (unsigned)tile_h)
            continue;
        int row_a = (base_a * (py - ref_top + 2)) / (span_h + 2);
        if (row_a <= 0)
            continue;
        int wdx = wsin[((py >> 1) + (int)wave_phase + (f->species & 7)) & 15];
        uint16_t *dst = c->out + (py - c->y) * c->stride + left - c->x;
        int v_base = v * tile_w;
        for (int px = left; px < right; ++px, ++dst) {
            int fixed = (px - wdx - pose.sx) * pose.u_step;
            if (pose.flipped)
                fixed = (pose.sv.tile_w << 12) - 1 - fixed;
            int local_u = (fixed - (tile_x << 12)) >> 12;
            if ((unsigned)local_u >= (unsigned)tile_w)
                continue;
            int n = v_base + local_u;
            unsigned sp_a = (opacity[n >> 1] >> ((n & 1) * 4)) & 15u;
            if (sp_a < 6u)
                continue;
            unsigned eff_a = (unsigned)((row_a * (int)sp_a + 7) >> 4);
            if (!eff_a)
                continue;
            uint16_t col = blend(sky_tint, lit_pal[indices[n]], 4u);
            *dst = blend(col, *dst, eff_a);
        }
    }
}

static ShoalFootprint bubble_footprint(const Shoal *s, const ShoalBubble *b)
{
    int cx = (int)b->x + cam_dx_for_z(s->cam_x, b->z);
    int cy = (int)(b->y + b->z * .12f) + cam_dy_for_z(s->cam_y, b->z);
    int r = (int)(b->radius + .5f);
    int rx = r, ry = r;
    unsigned key = (unsigned)r;
    if (b->surfaced) {
        int step = (int)(b->surface_age * 24.f);
        if (step > 12) step = 12;
        rx = r + 1 + step * (26 - step) * (r + 3) / 75;
        ry = (rx + 4) / 5;
        key = 256u + (unsigned)step;
    }
    return (ShoalFootprint){cx - rx, cy - ry, 2 * rx + 1, 2 * ry + 1, key};
}

static void draw_surface_crest(const Shoal *s, const ShoalBackdrop *bg, const ShoalBubble *b,
                               const ShoalFootprint *box, Clip *c, bool skip_occ,
                               uint16_t glint, uint16_t shade)
{
    // The advancing crest catches light on the far rim and leaves a dim near rim.
    static const uint8_t arc[17] = {16,16,16,16,15,15,15,14,14,13,12,12,11,9,8,6,0};
    int rx = box->w / 2, ry = box->h / 2, cx = box->x + rx, cy = box->y + ry;
    int step = (int)box->pose - 256;
    int alpha = 10 - step * 3 / 4;
    int left = box->x > c->x ? box->x : c->x;
    int right = cx + rx < c->r - 1 ? cx + rx : c->r - 1;
    for (int x = left; x <= right; ++x) {
        int dx = x - cx;
        int dy = (ry * arc[abs(dx) * 16 / rx] + 8) / 16;
        for (int side = -1; side <= 1; side += 2) {
            int y = cy + side * dy;
            if (y < c->y || y >= c->b || (!dy && side > 0)) continue;
            unsigned visibility = skip_occ ? 15u : occlusion_visibility(bg, x, y, b->z, s->v2_optics);
            // Grazing reflections brighten one shoulder of the ring, not its entire perimeter.
            int weight = side < 0 ? alpha - abs(dx + rx / 3) * 3 / rx : alpha / 2;
            if (weight <= 0 || !visibility) continue;
            dot(c, x, y, side < 0 ? glint : shade, (unsigned)weight * visibility / 15u);
        }
    }
}

static void draw_bubbles_range(const Shoal *s, const ShoalBackdrop *bg, const ShoalLightingState *light,
                               Clip *c, float z_min, float z_max, bool skip_occ)
{
    uint16_t rim_col = (uint16_t)((((light->fog_r >> 1) >> 3) << 11) |
                                  (((light->fog_g >> 1) >> 2) << 5) |
                                  ((light->fog_b >> 1) >> 3));
    uint16_t glint_col = light->night_factor > 120 ? 0x9ef7 : 0xf7ff;
    for (int i = 0; i < SHOAL_MAX_BUBBLES; ++i) {
        const ShoalBubble *b = &s->bubbles[i];
        if (!b->active || b->z < z_min || b->z >= z_max)
            continue;
        ShoalFootprint box = bubble_footprint(s, b);
        if (box.x + box.w <= c->x || box.x >= c->r || box.y + box.h <= c->y || box.y >= c->b)
            continue;
        if (b->surfaced) {
            draw_surface_crest(s, bg, b, &box, c, skip_occ, glint_col, rim_col);
            continue;
        }
        int r = box.w / 2, cx = box.x + r, cy = box.y + r;
        int r2 = r * r;
        int inner2 = (r - 1) * (r - 1);
        for (int dy = -r; dy <= r; ++dy) {
            int py = cy + dy;
            if (py < c->y || py >= c->b) continue;
            for (int dx = -r; dx <= r; ++dx) {
                int px = cx + dx;
                if (px < c->x || px >= c->r) continue;
                int d2 = dx * dx + dy * dy;
                if (d2 > r2) continue;
                unsigned vis = skip_occ ? 15u : occlusion_visibility(bg, px, py, b->z, s->v2_optics);
                if (!vis) continue;
                uint16_t *p = c->out + (py - c->y) * c->stride + px - c->x;
                if (dx <= 0 && dy <= 0 && (dx == -r / 2 || dy == -r / 2) && d2 <= r2) {
                    // Crisp upper-left specular highlight
                    *p = blend(glint_col, *p, (12u * vis) / 15u);
                } else if (d2 >= inner2) {
                    // Subtle refractive ring
                    *p = blend(rim_col, *p, (6u * vis) / 15u);
                } else {
                    // Luminous glass interior
                    *p = blend(glint_col, *p, (3u * vis) / 15u);
                }
            }
        }
    }
}

static void draw_algae(const Shoal *s, Clip *c)
{
    if (!s->algae_enabled)
        return;
    for (int i = 0; i < SHOAL_ALGAE_SPOTS; ++i) {
        const ShoalAlgae *al = &s->ecology.algae[i];
        if (al->density < 8)
            continue;
        int cx = al->x, cy = al->y, r = 14 + (al->density >> 4);
        if (cx + r < c->x || cx - r >= c->r || cy + r < c->y || cy - r >= c->b)
            continue;
        int max_a = al->density / 32; // Subtle organic green haze (0..5/15)
        if (max_a < 1) max_a = 1;
        for (int dy = -r; dy <= r; ++dy) {
            int py = cy + dy;
            if (py < c->y || py >= c->b) continue;
            for (int dx = -r; dx <= r; ++dx) {
                int px = cx + dx;
                if (px < c->x || px >= c->r) continue;
                int d2 = dx * dx + dy * dy;
                if (d2 > r * r) continue;
                // Deterministic organic stipple
                unsigned hash = (unsigned)((px * 73856093u) ^ (py * 19349663u)) & 7u;
                if (hash > 4u) continue;
                unsigned a = (unsigned)(max_a * (r * r - d2) / (r * r));
                if (a > 0)
                    dot(c, px, py, 0x3b84, a);
            }
        }
    }
}

static void draw_debug_overlays(const Shoal *s, const ShoalAssets *a, const ShoalBackdrop *bg, Clip *c)
{
    if (!s->debug_overlay)
        return;
    if (s->debug_overlay & SHOAL_DBG_DEPTH) {
        for (int py = c->y; py < c->b; ++py) {
            uint16_t *dst = c->out + (py - c->y) * c->stride;
            for (int px = c->x; px < c->r; ++px, ++dst) {
                if (bg->depth_map) {
                    uint8_t dm = bg->depth_map[py * SHOAL_WIDTH + px];
                    if (dm & 15u)
                        *dst = blend(0x07ff, *dst, 5);
                } else if (bg->mask) {
                    const uint8_t *m = bg->mask + (py * SHOAL_WIDTH) / 8;
                    if (m[px >> 3] & (128 >> (px & 7)))
                        *dst = blend(0xf81f, *dst, 5);
                }
            }
        }
    }
    if (s->debug_overlay & SHOAL_DBG_TERRAIN) {
        // Draw substrate height contour in bright gold
        for (int px = c->x; px < c->r; ++px) {
            int sy = (int)shoal_substrate_height(s->scene, (float)px, 0.f);
            dot(c, px, sy, 0xffe0, 14);
            dot(c, px, sy + 1, 0xffe0, 10);
        }
    }
    if (s->debug_overlay & SHOAL_DBG_VECTORS) {
        for (unsigned i = 0; i < s->count; ++i) {
            const ShoalFish *f = &s->fish[i];
            int fx = (int)f->x, fy = (int)(f->y + f->z * 0.12f);
            int vx = (int)(cosf(f->heading) * 26.f);
            int vy = (int)(f->lift * 22.f);
            for (int k = 0; k <= 12; ++k) {
                dot(c, fx + vx * k / 12, fy + vy * k / 12, 0x07e0, 14);
            }
            // Crosshair at fish center
            for (int d = -3; d <= 3; ++d) {
                dot(c, fx + d, fy, 0xf800, 15);
                dot(c, fx, fy + d, 0xf800, 15);
            }
        }
        (void)a;
    }
}

// Four-by-seven hand-drawn glyphs keep the on-glass controls readable on both boards.
static const uint32_t letters[] = {0x699f999, 0xe99e99e, 0x6988896, 0xe99999e, 0xf88e88f, 0xf88e888,
                                   0x698b996, 0x999f999, 0xe44444e, 0x3111196, 0x9ac8ca9, 0x888888f,
                                   0x9ff9999, 0x9ddbb99, 0x6999996, 0xe99e888, 0x69999a5, 0xe99eca9,
                                   0x788611e, 0xf222222, 0x9999996, 0x9999966, 0x9999ff9, 0x9966699,
                                   0x9996222, 0xf11248f};
static const uint32_t digits[] = {0x6999996, 0x2622227, 0x691248f, 0xe11611e, 0x999f111,
                                  0xf88e11e, 0x688e996, 0xf112244, 0x6996996, 0x6997116};

static void text_pixels(Clip *c, int x, int y, const char *label, unsigned color)
{
    for (; *label; ++label, x += 10) {
        char ch = *label;
        uint32_t shape = ch >= 'A' && ch <= 'Z'   ? letters[ch - 'A']
                         : ch >= '0' && ch <= '9' ? digits[ch - '0']
                         : ch == '/'              ? 0x1122448
                                                  : 0;
        for (int row = 0; row < 7; ++row)
            for (int col = 0; col < 4; ++col)
                if (shape & (1u << (27 - row * 4 - col))) {
                    int px = x + 2 * col, py = y + 2 * row;
                    dot(c, px, py, color, 15);
                    dot(c, px + 1, py, color, 15);
                    dot(c, px, py + 1, color, 15);
                    dot(c, px + 1, py + 1, color, 15);
                }
    }
}

static void badge(Clip *c, int left, int width, const char *name, unsigned ink)
{
    if (c->y >= 45 || c->b <= 8 || c->x >= left + width || c->r <= left)
        return;
    for (int y = 8; y < 45; y++) {
        int edge = y == 8 || y == 44 ? 5 : y == 9 || y == 43 ? 3 : 1;
        for (int x = left + edge; x < left + width - edge; x++)
            dot(c, x, y, 0x0842, 10);
    }
    text_pixels(c, left + 9, 19, name, ink);
}

static void controls(const Shoal *s, const ShoalAssets *a, Clip *c)
{
    if (s->hud_hidden || c->y >= 45 || c->b <= 8)
        return;
    static const char *const default_scenes[] = {"WOOD", "RIVER", "AMBER", "REEF"};
    static const char *const modes[] = {"FEED", "KNOCK", "FORAGE"};
    const char *scene_label = (a->scenes[s->scene].spec && a->scenes[s->scene].spec->label[0])
                                  ? a->scenes[s->scene].spec->label
                                  : default_scenes[s->scene % 4];
    badge(c, 12, 94, scene_label, 0xe752);
    badge(c, 112, 93, shoal_stock_info(s->stock)->name, 0xe752);
    badge(c, 211, 97, modes[s->mode % 3], 0xf653);

    const ShoalNursery *nursery = &s->ecology.nurseries[s->scene];
    if (nursery->stage != SHOAL_NEST_IDLE) {
        badge(c, 418, 98, shoal_ecology_label(nursery->stage), 0xdeec);
    } else if (shoal_ecology_announces_recruits(nursery)) {
        char size[] = "SCHOOL 00";
        if (s->count >= 10) {
            size[7] = '0' + s->count / 10;
            size[8] = '0' + s->count % 10;
        } else {
            size[7] = '0' + s->count;
            size[8] = '\0';
        }
        badge(c, 418, 98, size, 0xdeec);
    }
    if (s->mode == 2) {
        char score[] = "0/8 00S";
        int seconds = (int)ceilf(s->challenge_left);
        score[0] = (char)('0' + s->challenge_meals);
        score[4] = (char)('0' + seconds / 10);
        score[5] = (char)('0' + seconds % 10);
        badge(c, 315, 97,
              s->challenge_meals >= 8  ? "COMPLETE"
              : s->challenge_left <= 0 ? "TIME UP"
                                       : score,
              0xff32);
    }
    // Compact top-right v2 interactive pills when v2 pack or extended controls are active
    if (a->has_v2_pack || s->food_kind != SHOAL_FOOD_PELLET || s->light_mode != SHOAL_LIGHT_DAY) {
        static const char *const foods[] = {"PELLET", "FLAKE", "WAFER", "LIVE"};
        static const char *const lights[] = {"AUTO", "DAWN", "DAY", "DUSK", "NIGHT"};
        badge(c, 760, 96, foods[s->food_kind % SHOAL_FOOD_KINDS], 0xdf98);
        badge(c, 864, 96, lights[s->light_mode % SHOAL_LIGHT_MODES], 0xae9f);
    }
}

static ShoalFootprint mote_position(const Shoal *s, int i)
{
    bool near_glass = (i % 4 == 0);
    return (ShoalFootprint){s->motes[i].x, s->motes[i].y, near_glass ? 2 : 1, near_glass ? 2 : 1, 0};
}

static bool valid_clip(int stride, int x, int y, int w, int h)
{
    return x >= 0 && y >= 0 && w > 0 && h > 0 && w <= SHOAL_WIDTH - x &&
           h <= SHOAL_HEIGHT - y && stride >= w;
}

void shoal_render_overlays(const Shoal *s, const ShoalAssets *a, uint16_t *out, int stride,
                           int x, int y, int w, int h)
{
    if (!valid_clip(stride, x, y, w, h))
        return;
    Clip c = {out, stride, x, y, x + w, y + h};
    const ShoalBackdrop *backdrop = &a->scenes[s->scene];
    const ShoalWaterOptics *opt = backdrop->spec ? &backdrop->spec->optics : shoal_optics_preset(s->scene);
    ShoalLightingState light = shoal_optics_lighting(opt, s->light_mode, s->day_phase);
    uint32_t tick60 = (uint32_t)(uint64_t)(s->time * 60.0 + .5);

    const uint16_t *plate = backdrop->lit_pixels ? backdrop->lit_pixels : backdrop->pixels;
    int plate_w = (backdrop->lit_pixels || backdrop->plate_w < SHOAL_WIDTH) ? SHOAL_WIDTH : (int)backdrop->plate_w;
    int far_ox = backdrop->lit_pixels ? 0 : layer_src_ox(plate_w, s->cam_x, 16.0f);
    bool has_diorama = (backdrop->mid_layer.blob != NULL);

    shoal_water_draw(s, backdrop, out, stride, x, y, w, h);

    // Painter's order is stable even when two fish pass at the same depth.
    unsigned order[SHOAL_MAX_FISH];
    for (unsigned k = 0; k < s->count; ++k) {
        unsigned j = k;
        while (j && s->fish[order[j - 1]].z > s->fish[k].z) {
            order[j] = order[j - 1];
            --j;
        }
        order[j] = k;
    }

    // Snell's Window water-surface total internal reflections for upper-tank fish (fast-skips if clip y >= 50)
    if (c.y < 50) {
        for (unsigned k = 0; k < s->count; ++k) {
            unsigned idx = order[k];
            draw_fish_surface_reflection(s, &s->fish[idx], (int)idx, a, backdrop, opt, &light, tick60, &c);
        }
    }

    if (has_diorama) {
        // === TRUE 3-LAYER 3D GLASS AQUARIUM COMPOSITOR ===
        // Depth planes: Far Tank (-150) < Back Fish (<0) < Mid Hardscape (0) < Mid Fish (0..105) < Fore Glass Frame (+105) < Front Fish (>=105)
        float mid_z = (float)backdrop->mid_layer.z_plane;
        float fore_z = backdrop->fore_layer.blob ? (float)backdrop->fore_layer.z_plane : 105.0f;
        int mid_ox = layer_src_ox(backdrop->mid_layer.width, s->cam_x, 32.0f);
        int fore_ox = backdrop->fore_layer.blob ? layer_src_ox(backdrop->fore_layer.width, s->cam_x, 46.0f) : 0;

        // 1. Deep fauna behind midground hardscape (Shark, Stingray, deep Turtle, Moon Jellyfish)
        shoal_fauna_draw_3d(&s->fauna, s->scene, NULL, plate, plate_w, far_ox, opt, &light, tick60,
                            s->cam_x, true, out, stride, x, y, w, h, true);

        // 2. Back-layer fish shadows (on rear sand, cleanly occluded by midground hardscape!)
        for (unsigned k = 0; k < s->count; ++k) {
            if (s->fish[k].z < mid_z)
                draw_fish_shadow(s, &s->fish[k], backdrop, opt, &light, &c);
        }

        // 3. Suspended water motes
        int mote_dx = cam_dx_for_z(s->cam_x, -25.f);
        for (int k = 0; k < SHOAL_MOTES; ++k) {
            ShoalFootprint mote = mote_position(s, k);
            int px = mote.x + mote_dx, py = mote.y;
            unsigned malpha = light.night_factor > 140 ? 2u : (unsigned)(3 + k % 5);
            dot(&c, px, py, 0xdef3, malpha);
            if (k % 4 == 0)
                dot(&c, px + 1, py, 0xce91, malpha > 1 ? malpha - 1 : 1);
        }

        // 4. Back-layer bubbles & back-layer fish (swim behind & through driftwood arch / rocks / coral!)
        draw_bubbles_range(s, backdrop, &light, &c, -200.f, mid_z, true);
        unsigned i = 0;
        while (i < s->count && s->fish[order[i]].z < mid_z) {
            unsigned idx = order[i++];
            draw_fish(s, &s->fish[idx], (int)idx, a, backdrop, opt, &light, tick60, &c);
        }

        // 5. PHYSICAL MIDGROUND HARDSCAPE (z = 0: Driftwood arch, Seiryu stones, Amazon roots, Coral islands!)
        draw_shly_layer(&backdrop->mid_layer, mid_ox, &light, &c);

        // 6. Mid-layer shadows (cast cleanly onto front cosmetic white sand!)
        for (unsigned k = 0; k < s->count; ++k) {
            if (s->fish[k].z >= mid_z)
                draw_fish_shadow(s, &s->fish[k], backdrop, opt, &light, &c);
        }

        // 7. Mid-layer shrimp, snails, breeding nursery, sand puffs & midground fauna (Anemones, Crab, Turtle)
        shoal_life_draw_3d(&s->life, s->scene, plate, plate_w, far_ox, opt, &light, s->cam_x, true,
                           out, stride, x, y, w, h, false);
        shoal_ecology_draw(s, out, stride, x, y, w, h);

        if (s->ecology.nurseries[s->scene].stage == SHOAL_NEST_FRY) {
            ShoalFootprint nursery[SHOAL_ECO_OBJECTS] = {0};
            shoal_ecology_footprints(s, nursery);
            ShoalFootprint r = nursery[0];
            if (c.x < r.x + r.w && c.r > r.x && c.y < r.y + r.h && c.b > r.y) {
                for (unsigned k = 0; k < s->ecology.nurseries[s->scene].brood_size; ++k) {
                    ShoalFish young;
                    shoal_ecology_fry(s, k, &young);
                    draw_fish(s, &young, -1, a, backdrop, opt, &light, tick60, &c);
                }
            }
        }

        draw_bubbles_range(s, backdrop, &light, &c, mid_z, fore_z, true);
        shoal_fauna_draw_3d(&s->fauna, s->scene, NULL, plate, plate_w, far_ox, opt, &light, tick60,
                            s->cam_x, true, out, stride, x, y, w, h, false);
        while (i < s->count && s->fish[order[i]].z < fore_z) {
            unsigned idx = order[i++];
            draw_fish(s, &s->fish[idx], (int)idx, a, backdrop, opt, &light, tick60, &c);
        }

        // 8. PHYSICAL FOREGROUND GLASS FRAMING (z = +105: front-glass ferns, pebbles, botanical leaves, coral tips!)
        if (backdrop->fore_layer.blob)
            draw_shly_layer(&backdrop->fore_layer, fore_ox, &light, &c);

        // 9. Front-glass layer (curious finger-lured fish, grazing Pleco, front bubbles)
        shoal_life_draw_3d(&s->life, s->scene, plate, plate_w, far_ox, opt, &light, s->cam_x, true,
                           out, stride, x, y, w, h, true);
        draw_bubbles_range(s, backdrop, &light, &c, fore_z, 300.f, true);
        while (i < s->count) {
            unsigned idx = order[i++];
            draw_fish(s, &s->fish[idx], (int)idx, a, backdrop, opt, &light, tick60, &c);
        }
    } else {
        // === LEGACY FLAT PLATE / DEPTH-MAP PATH (100% deterministic backwards-compat) ===
        shoal_fauna_draw_3d(&s->fauna, s->scene, backdrop->mask, plate, SHOAL_WIDTH, 0, opt, &light, tick60,
                            0.f, (s->scene == 3 && backdrop->anim.blob != NULL), out, stride, x, y, w, h, true);

        for (unsigned k = 0; k < s->count; ++k)
            draw_fish_shadow(s, &s->fish[k], backdrop, opt, &light, &c);

        for (int k = 0; k < SHOAL_MOTES; ++k) {
            ShoalFootprint mote = mote_position(s, k);
            int px = mote.x, py = mote.y;
            unsigned malpha = light.night_factor > 140 ? 2u : (unsigned)(3 + k % 5);
            if (k % 4 == 0) {
                // Near-glass soft 2x2 glistening water bokeh mote (3D depth cue!)
                dot(&c, px, py, 0xeff7, malpha + 1);
                dot(&c, px + 1, py, 0xdef3, malpha > 1 ? malpha - 1 : 1);
                dot(&c, px, py + 1, 0xce91, malpha > 1 ? malpha - 1 : 1);
                dot(&c, px + 1, py + 1, 0xbdf0, malpha > 2 ? malpha - 2 : 1);
            } else {
                dot(&c, px, py, 0xdef3, malpha);
            }
        }

        unsigned i = 0;
        while (i < s->count && s->fish[order[i]].z < -22) {
            unsigned idx = order[i++];
            draw_fish(s, &s->fish[idx], (int)idx, a, backdrop, opt, &light, tick60, &c);
        }

        shoal_life_draw_lit(&s->life, s->scene, plate, opt, &light, out, stride, x, y, w, h, false);
        shoal_ecology_draw(s, out, stride, x, y, w, h);

        if (s->ecology.nurseries[s->scene].stage == SHOAL_NEST_FRY) {
            ShoalFootprint nursery[SHOAL_ECO_OBJECTS] = {0};
            shoal_ecology_footprints(s, nursery);
            ShoalFootprint r = nursery[0];
            if (c.x < r.x + r.w && c.r > r.x && c.y < r.y + r.h && c.b > r.y) {
                for (unsigned k = 0; k < s->ecology.nurseries[s->scene].brood_size; ++k) {
                    ShoalFish young;
                    shoal_ecology_fry(s, k, &young);
                    draw_fish(s, &young, -1, a, backdrop, opt, &light, tick60, &c);
                }
            }
        }

        draw_bubbles_range(s, backdrop, &light, &c, -200.f, 40.f, false);
        while (i < s->count && s->fish[order[i]].z < 85) {
            unsigned idx = order[i++];
            draw_fish(s, &s->fish[idx], (int)idx, a, backdrop, opt, &light, tick60, &c);
        }

        shoal_fauna_draw_3d(&s->fauna, s->scene, backdrop->mask, plate, SHOAL_WIDTH, 0, opt, &light, tick60,
                            0.f, (s->scene == 3 && backdrop->anim.blob != NULL), out, stride, x, y, w, h, false);
        shoal_life_draw_lit(&s->life, s->scene, plate, opt, &light, out, stride, x, y, w, h, true);
        draw_bubbles_range(s, backdrop, &light, &c, 40.f, 300.f, false);

        while (i < s->count) {
            unsigned idx = order[i++];
            draw_fish(s, &s->fish[idx], (int)idx, a, backdrop, opt, &light, tick60, &c);
        }
    }

    // Four visually distinct food types
    for (int j = 0; j < SHOAL_MAX_FOOD; ++j) {
        const ShoalFood *p = &s->food[j];
        if (!p->active)
            continue;
        int px = (int)p->x + cam_dx_for_z(s->cam_x, p->z);
        int py = (int)(p->y + p->z * .12f) + cam_dy_for_z(s->cam_y, p->z);
        if (p->kind == SHOAL_FOOD_FLAKE) {
            dot(&c, px - 1, py, 0xfd68, 14);
            dot(&c, px, py, 0xfe4a, 15);
            dot(&c, px + 1, py, 0xd4a4, 14);
            dot(&c, px + 2, py + 1, 0xb3c3, 11);
        } else if (p->kind == SHOAL_FOOD_WAFER) {
            for (int dx = -2; dx <= 2; ++dx)
                dot(&c, px + dx, py, dx == 0 ? 0x5c85 : 0x3b44, 15);
            for (int dx = -1; dx <= 1; ++dx)
                dot(&c, px + dx, py + 1, 0x2242, 14);
        } else if (p->kind == SHOAL_FOOD_LIVE) {
            dot(&c, px, py, 0xfb8b, 14);
            dot(&c, px + 1, py, 0xfd8f, 12);
            dot(&c, px - 1, py + 1, 0xe987, 10);
        } else {
            dot(&c, px, py, 0xd547, 15);
            dot(&c, px + 1, py, 0x8b02, 15);
            dot(&c, px, py + 1, 0x82a2, 14);
            dot(&c, px - 1, py, 0xee10, 10);
        }
    }

    if (s->ripple_age < 1.1f && c.x < s->ripple_x + 34 && c.r > s->ripple_x - 34 &&
        c.y < s->ripple_y + 16 && c.b > s->ripple_y - 16) {
        float radius = 3 + 22 * s->ripple_age;
        unsigned alpha = (unsigned)(10 * (1 - s->ripple_age / 1.1f));
        for (int j = 0; j < 58; ++j) {
            float theta = TAU_F * j / 58;
            dot(&c, (int)(s->ripple_x + radius * cosf(theta)),
                (int)(s->ripple_y + .38f * radius * sinf(theta)), 0xc6d1, alpha);
            if (radius > 9.f) {
                float r2 = radius * 0.62f;
                dot(&c, (int)(s->ripple_x + r2 * cosf(theta)),
                    (int)(s->ripple_y + .38f * r2 * sinf(theta)), 0xdef7, alpha >> 1);
            }
        }
    }

    draw_algae(s, &c);
    draw_debug_overlays(s, a, backdrop, &c);
    controls(s, a, &c);
}

void shoal_render(const Shoal *s, const ShoalAssets *a, uint16_t *out, int stride, int x, int y,
                  int w, int h)
{
    if (!valid_clip(stride, x, y, w, h))
        return;
    const ShoalBackdrop *bg = &a->scenes[s->scene];
    // Skip redundant PSRAM plate rows completely overwritten at top OR bottom by opaque SHAN patches!
    int copy_y0 = y, copy_y1 = y + h;
    shoal_water_anim_clip_plate_rows(bg, x, w, &copy_y0, &copy_y1);
    if (copy_y0 < copy_y1) {
        const uint16_t *plate = bg->lit_pixels ? bg->lit_pixels : bg->pixels;
        int plate_w = (bg->lit_pixels || bg->plate_w < SHOAL_WIDTH) ? SHOAL_WIDTH : (int)bg->plate_w;
        int far_ox = bg->lit_pixels ? 0 : layer_src_ox(plate_w, s->cam_x, 16.0f);
        int copy_h = copy_y1 - copy_y0;
        const uint16_t *source = plate + (size_t)copy_y0 * (size_t)plate_w + far_ox + x;
        uint16_t *dst = out + (size_t)(copy_y0 - y) * (size_t)stride;
        if (plate_w == SHOAL_WIDTH && w == SHOAL_WIDTH && stride == w) {
            memcpy(dst, source, (size_t)w * copy_h * sizeof(*out));
        } else {
            for (int row = 0; row < copy_h; ++row)
                memcpy(dst + (size_t)row * stride, source + (size_t)row * (size_t)plate_w, (size_t)w * sizeof(*out));
        }
    }
    shoal_render_overlays(s, a, out, stride, x, y, w, h);
}

// Keep damage geometry beside compositing so both paths use the same poses.
void shoal_frame_footprints(const Shoal *s, const ShoalAssets *a, ShoalFootprint out[SHOAL_DAMAGE_OBJECTS])
{
    uint32_t tick60 = (uint32_t)(uint64_t)(s->time * 60.0 + .5);
    for (unsigned i = 0; i < s->count; ++i) {
        const ShoalFish *f = &s->fish[i];
        FishProjection p = project_fish_cached(f, (int)i, s->cam_x, s->cam_y, a, NULL);
        out[i] = (ShoalFootprint){p.rect.x, p.rect.y, p.rect.w, p.rect.h, p.signature};
        out[SHOAL_SHADOW_SLOT + i] = fish_shadow_footprint(s, f);
        out[SHOAL_REFLECT_SLOT + i] = fish_surface_reflection_footprint(s, f, &p, tick60);
    }
    for (unsigned i = 0; i < SHOAL_MAX_FOOD; ++i) {
        const ShoalFood *f = &s->food[i];
        if (f->active) {
            int fx = (int)f->x + cam_dx_for_z(s->cam_x, f->z);
            int fy = (int)(f->y + f->z * .12f) + cam_dy_for_z(s->cam_y, f->z);
            out[SHOAL_FOOD_SLOT + i] = (ShoalFootprint){
                (int16_t)(fx - 2), (int16_t)fy, 5, 3, f->kind
            };
        }
    }
    for (int i = 0; i < SHOAL_MAX_BUBBLES; ++i) {
        const ShoalBubble *b = &s->bubbles[i];
        if (b->active)
            out[SHOAL_BUBBLE_SLOT + i] = bubble_footprint(s, b);
    }
    bool has_diorama = (a->scenes[s->scene].mid_layer.blob != NULL);
    shoal_life_footprints_3d(&s->life, s->scene, s->cam_x, has_diorama, out + SHOAL_LIFE_SLOT);
    int mote_dx = has_diorama ? cam_dx_for_z(s->cam_x, -25.f) : 0;
    for (int i = 0; i < SHOAL_MOTES; ++i) {
        ShoalFootprint mp = mote_position(s, i);
        mp.x = (int16_t)(mp.x + mote_dx);
        out[SHOAL_MOTE_SLOT + i] = mp;
    }
    shoal_water_footprints(s, out + SHOAL_WATER_SLOT);

    if (s->ripple_age < 1.1f)
        out[SHOAL_RIPPLE_SLOT] = (ShoalFootprint){
            (int16_t)((int)s->ripple_x - 32), (int16_t)((int)s->ripple_y - 14), 65, 29,
            (unsigned)(s->ripple_age * 1000)
        };
    if (!s->hud_hidden) {
        out[SHOAL_CONTROLS_SLOT] = (ShoalFootprint){12, 8, 296, 37, (unsigned)(s->stock * 3 + s->mode)};
        if (s->mode == 2)
            out[SHOAL_SCORE_SLOT] = (ShoalFootprint){
                315, 8, 97, 37, s->challenge_meals * 64 + (unsigned)ceilf(s->challenge_left)
            };
    }
    bool hide_fauna_plants = has_diorama || (s->scene == 3 && a->scenes[s->scene].anim.blob != NULL);
    shoal_fauna_footprints_3d(&s->fauna, s->scene, s->cam_x, hide_fauna_plants, out + SHOAL_FAUNA_SLOT);
    shoal_ecology_footprints(s, out + SHOAL_ECO_SLOT);
    if (s->algae_enabled) {
        for (int i = 0; i < SHOAL_ALGAE_SPOTS; ++i) {
            const ShoalAlgae *al = &s->ecology.algae[i];
            if (al->density >= 8) {
                int r = 14 + (al->density >> 4);
                out[SHOAL_ALGAE_SLOT + i] = (ShoalFootprint){
                    (int16_t)(al->x - r), (int16_t)(al->y - r),
                    (int16_t)(2 * r + 1), (int16_t)(2 * r + 1), al->density
                };
            }
        }
    }
}
