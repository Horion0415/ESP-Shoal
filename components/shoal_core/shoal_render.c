// SPDX-License-Identifier: Apache-2.0
#include "shoal_catalog.h"
#include "shoal_footprints.h"
#include "shoal_ecology.h"
#include <math.h>
#include <string.h>
#include <stdlib.h>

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

static uint16_t blend(unsigned fg, unsigned bg, unsigned a)
{
    if (a == 15)
        return (uint16_t)fg;
    unsigned rb = ((fg & 0xf81f) * a + (bg & 0xf81f) * (16 - a)) >> 4;
    unsigned g = ((fg & 0x07e0) * a + (bg & 0x07e0) * (16 - a)) >> 4;
    return (uint16_t)((rb & 0xf81f) | (g & 0x07e0));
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

enum {
    ATLAS_DIRECTORY = 12 + 512 * SHOAL_SPECIES,
    ATLAS_FRAMES = SHOAL_SPECIES * SHOAL_ANGLES * SHOAL_PHASES
};

bool shoal_atlas_valid(const uint8_t *p, size_t n)
{
    if (!p || n < ATLAS_DIRECTORY + (ATLAS_FRAMES + 1) * 4 || memcmp(p, "SHL3", 4) ||
        p[4] != SHOAL_ATLAS_W || p[5] != SHOAL_ATLAS_H || p[6] != SHOAL_ANGLES ||
        p[7] != SHOAL_PHASES || p[8] != SHOAL_SPECIES)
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
            end != offset + 4 + (3u * r[2] * r[3] + 1) / 2)
            return false;
    }
    return le32(dir + 4 * ATLAS_FRAMES) == n;
}

typedef struct {
    const uint8_t *sprite;
    int sx, sy, tilt, u_step, v_step, index;
    bool flipped;
    ShoalRect rect;
} FishProjection;

static FishProjection project_fish(const ShoalFish *f, const ShoalAssets *assets, const Clip *clip)
{
    float scale = f->size * (1.f + f->z * .0015f);
    int w = (int)(SHOAL_ATLAS_W * scale * (f->view_width > 0 ? f->view_width : 1));
    int h = (int)(SHOAL_ATLAS_H * scale);
    int sx = (int)f->x - w / 2, sy = (int)(f->y + f->z * .12f) - h / 2;
    int tilt = (int)(f->lift * 12);
    if (clip && (sx >= clip->r || sx + w <= clip->x || sy - abs(tilt) >= clip->b ||
                 sy + h + abs(tilt) <= clip->y))
        return (FishProjection){0};
    // Heading is normalized to [-pi, pi]. Fold the rear half-turn into the baked views.
    bool flipped = fabsf(f->heading) > PI_F * .5f;
    float yaw = flipped ? copysignf(PI_F, f->heading) - f->heading : f->heading;
    float view = (yaw / PI_F + .5f) * (SHOAL_ANGLES - 1);
    int angle = (int)limit(floorf(view + .5f), 0, SHOAL_ANGLES - 1);
    int phase = (int)(f->phase * (SHOAL_PHASES / TAU_F)) % SHOAL_PHASES;
    int index = (f->species * SHOAL_ANGLES + angle) * SHOAL_PHASES + phase;
    const uint8_t *sprite = assets->atlas + le32(assets->atlas + ATLAS_DIRECTORY + 4 * index);
    int tile_x = sprite[0], tile_y = sprite[1], tile_w = sprite[2], tile_h = sprite[3];
    int32_t u_step = (SHOAL_ATLAS_W << 12) / w, v_step = (SHOAL_ATLAS_H << 12) / h;
    // Project only the baked crop; end-on poses occupy a small part of the atlas cell.
    int u0 = flipped ? SHOAL_ATLAS_W - tile_x - tile_w : tile_x;
    int left = sx + ((u0 << 12) + u_step - 1) / u_step;
    int right = sx + (((u0 + tile_w) << 12) + u_step - 1) / u_step;
    int start = sy + ((tile_y << 12) + v_step - 1) / v_step - abs(tilt);
    int end = sy + (((tile_y + tile_h) << 12) + v_step - 1) / v_step + abs(tilt);
    if (right > sx + w)
        right = sx + w;

    return (FishProjection){.sprite = sprite, .sx = sx, .sy = sy, .tilt = tilt,
                            .u_step = u_step, .v_step = v_step, .flipped = flipped,
                            .index = index, .rect = {left, start, right - left, end - start}};
}

// The bronze cory's pale morph reuses its body geometry and underlying shading.
static const uint16_t albino_shades[32] = {
    0x5125, 0x5946, 0x6186, 0x71c7, 0x7a08, 0x8248, 0x8a89, 0x92ca,
    0xa30b, 0xab4c, 0xabad, 0xb3ee, 0xbc2f, 0xbc70, 0xc4b1, 0xc4d1,
    0xcd12, 0xd553, 0xd573, 0xddb4, 0xddd4, 0xe5f5, 0xe615, 0xe656,
    0xee77, 0xeeb7, 0xf6d8, 0xf6f8, 0xf719, 0xff5a, 0xff7a, 0xff9b,
};

static void draw_fish(const ShoalFish *f, const ShoalAssets *assets, Clip *c, int scene)
{
    FishProjection pose = project_fish(f, assets, c);
    if (!pose.sprite)
        return;
    const uint8_t *sprite = pose.sprite;
    const uint8_t *palette = assets->atlas + 12 + 512 * f->species;
    int tile_x = sprite[0], tile_y = sprite[1], tile_w = sprite[2], tile_h = sprite[3];
    int sx = pose.sx, sy = pose.sy, tilt = pose.tilt;
    int u_step = pose.u_step, v_step = pose.v_step;
    int left = pose.rect.x > c->x ? pose.rect.x : c->x;
    int right = pose.rect.x + pose.rect.w < c->r ? pose.rect.x + pose.rect.w : c->r;
    int start = pose.rect.y > c->y ? pose.rect.y : c->y;
    int end = pose.rect.y + pose.rect.h < c->b ? pose.rect.y + pose.rect.h : c->b;
    if (left >= right || start >= end)
        return;
    const uint8_t *indices = sprite + 4;
    const uint8_t *opacity = indices + tile_w * tile_h;
    // Traverse PSRAM and texture rows together; keep the projection in bounded scratch.
    enum { STRIP = 96 };
    for (int base = left; base < right; base += STRIP) {
        int length = right - base < STRIP ? right - base : STRIP;
        int8_t source_x[STRIP];
        int32_t v_offset[STRIP];
        for (int j = 0; j < length; ++j) {
            int u = ((base + j - sx) * u_step) >> 12;
            if (pose.flipped)
                u = SHOAL_ATLAS_W - 1 - u;
            source_x[j] = (int8_t)(u - tile_x);
            v_offset[j] = -(tilt * (u - SHOAL_ATLAS_W / 2) / (SHOAL_ATLAS_W / 2)) * v_step;
        }
        for (int py = start; py < end; ++py) {
            uint16_t *dst = c->out + (py - c->y) * c->stride + base - c->x;
            const uint8_t *mask = assets->scenes[scene].mask + (py * SHOAL_WIDTH) / 8;
            int source_y = (py - sy) * v_step;
            for (int j = 0; j < length; ++j) {
                int u = source_x[j], v = ((source_y + v_offset[j]) >> 12) - tile_y;
                if ((unsigned)v >= (unsigned)tile_h)
                    continue;
                int n = v * tile_w + u;
                unsigned a = (opacity[n / 2] >> ((n & 1) * 4)) & 15;
                if (!a)
                    continue;
                int px = base + j;
                if (f->z < 4 && (mask[px >> 3] & (128 >> (px & 7))))
                    continue;
                const uint8_t *rgb = palette + 2 * indices[n];
                unsigned color = rgb[0] | (unsigned)rgb[1] << 8;
                if (f->albino) {
                    unsigned light = 2*(color >> 11) + 2*((color >> 5) & 63) + (color & 31);
                    color = albino_shades[light / 7];
                }
                if (scene == 2) {
                    unsigned green = (color >> 5) & 63, blue = color & 31;
                    color = (color & 0xf800) | ((green * 14 / 16) << 5) | (blue * 11 / 16);
                }
                if (f->z < -48)
                    a = a * 13 / 15;
                dst[j] = blend(color, dst[j], a);
            }
        }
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
static void controls(const Shoal *s, Clip *c)
{
    if (c->y >= 45 || c->b <= 8)
        return;
    static const char *const scenes[] = {"WOOD", "RIVER", "AMBER"};
    static const char *const modes[] = {"FEED", "KNOCK", "FORAGE"};
    badge(c, 12, 94, scenes[s->scene], 0xe752);
    badge(c, 112, 93, shoal_stocks[s->stock].name, 0xe752);
    badge(c, 211, 97, modes[s->mode], 0xf653);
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
}
static ShoalFootprint mote_position(const Shoal *s, int i)
{
    return (ShoalFootprint){s->motes[i].x, s->motes[i].y, i % 4 == 0 ? 2 : 1, 1, 0};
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
    shoal_water_draw(s, backdrop, out, stride, x, y, w, h);
    shoal_fauna_draw(&s->fauna, s->scene, backdrop->mask, out, stride, x,y,w,h,true);
    // Pinpricks of suspended matter drift at different depths and speeds.
    for (int i = 0; i < SHOAL_MOTES; ++i) {
        ShoalFootprint mote = mote_position(s, i);
        int px = mote.x, py = mote.y;
        dot(&c, px, py, 0xdef3, (unsigned)(3 + i % 5));
        if (i % 4 == 0)
            dot(&c, px + 1, py, 0xce91, 3);
    }
    // Painter's order is stable even when two fish pass at the same depth.
    unsigned order[SHOAL_MAX_FISH];
    for (unsigned i = 0; i < s->count; ++i) {
        unsigned j = i;
        while (j && s->fish[order[j - 1]].z > s->fish[i].z) {
            order[j] = order[j - 1];
            --j;
        }
        order[j] = i;
    }
    unsigned i = 0;
    while (i < s->count && s->fish[order[i]].z < -22)
        draw_fish(&s->fish[order[i++]], a, &c, s->scene);
    shoal_life_draw_layer(&s->life, s->scene, out, stride, x,y,w,h,false);
    shoal_ecology_draw(s, out, stride, x,y,w,h);
    if (s->ecology.nurseries[s->scene].stage == SHOAL_NEST_FRY) {
        ShoalFootprint nursery[SHOAL_ECO_OBJECTS] = {0};
        shoal_ecology_footprints(s, nursery);
        ShoalFootprint r = nursery[0];
        if (c.x < r.x+r.w && c.r > r.x && c.y < r.y+r.h && c.b > r.y) {
            for (unsigned k = 0; k < s->ecology.nurseries[s->scene].brood_size; ++k) {
                ShoalFish young;
                shoal_ecology_fry(s, k, &young);
                draw_fish(&young, a, &c, s->scene);
            }
        }
    }
    while (i < s->count && s->fish[order[i]].z < 85)
        draw_fish(&s->fish[order[i++]], a, &c, s->scene);
    shoal_fauna_draw(&s->fauna, s->scene, backdrop->mask, out, stride, x,y,w,h,false);
    shoal_life_draw_layer(&s->life, s->scene, out, stride, x,y,w,h,true);
    while (i < s->count)
        draw_fish(&s->fish[order[i++]], a, &c, s->scene);
    for (int j = 0; j < SHOAL_MAX_FOOD; ++j) {
        const ShoalFood *p = &s->food[j];
        if (!p->active)
            continue;
        int px = (int)p->x, py = (int)(p->y + p->z * .12f);
        dot(&c, px, py, 0xd547, 15);
        dot(&c, px + 1, py, 0x8b02, 15);
        dot(&c, px, py + 1, 0x82a2, 14);
        dot(&c, px - 1, py, 0xee10, 10);
    }
    if (s->ripple_age < 1.1f && c.x < s->ripple_x + 29 && c.r > s->ripple_x - 29 &&
        c.y < s->ripple_y + 13 && c.b > s->ripple_y - 13) {
        float radius = 3 + 21 * s->ripple_age;
        unsigned alpha = (unsigned)(9 * (1 - s->ripple_age / 1.1f));
        for (int j = 0; j < 58; ++j) {
            float theta = TAU_F * j / 58;
            dot(&c, (int)(s->ripple_x + radius * cosf(theta)),
                (int)(s->ripple_y + .38f * radius * sinf(theta)), 0xc6d1, alpha);
        }
    }
    controls(s, &c);
}

void shoal_render(const Shoal *s, const ShoalAssets *a, uint16_t *out, int stride, int x, int y,
                  int w, int h)
{
    if (!valid_clip(stride, x, y, w, h))
        return;
    const uint16_t *source = a->scenes[s->scene].pixels + y * SHOAL_WIDTH + x;
    if (w == SHOAL_WIDTH && stride == w) {
        memcpy(out, source, (size_t)w * h * sizeof(*out));
    } else {
        for (int row = 0; row < h; ++row)
            memcpy(out + row * stride, source + row * SHOAL_WIDTH, (size_t)w * sizeof(*out));
    }
    shoal_render_overlays(s, a, out, stride, x, y, w, h);
}

// Keep damage geometry beside compositing so both paths use the same poses.
void shoal_frame_footprints(const Shoal *s, const ShoalAssets *a, ShoalFootprint out[SHOAL_DAMAGE_OBJECTS])
{
    for (unsigned i = 0; i < s->count; ++i) {
        const ShoalFish *f = &s->fish[i];
        FishProjection p = project_fish(f, a, NULL);
        // Position/scale can change within a cropped box, and crossing depth can swap order.
        // Fish are redrawn each simulation step to preserve those intersections.
        out[i] = (ShoalFootprint){p.rect.x, p.rect.y, p.rect.w, p.rect.h, (unsigned)(2 * p.index + p.flipped)};
    }
    shoal_fauna_footprints(&s->fauna, s->scene, out + SHOAL_FAUNA_SLOT);
    shoal_ecology_footprints(s, out + SHOAL_ECO_SLOT);
    out += SHOAL_MAX_FISH;
    for (unsigned i = 0; i < SHOAL_MAX_FOOD; ++i) {
        const ShoalFood *f = &s->food[i];
        if (f->active)
            out[i] = (ShoalFootprint){(int)f->x - 1, (int)(f->y + f->z * .12f), 3, 2, 0};
    }
    out += SHOAL_MAX_FOOD;
    shoal_life_footprints(&s->life, s->scene, out);
    out += SHOAL_LIFE_OBJECTS;
    for (int i = 0; i < SHOAL_MOTES; ++i)
        out[i] = mote_position(s, i);
    out += SHOAL_MOTES;
    shoal_water_footprints(s, out);
    out += SHOAL_WATER_PATCHES;
    if (s->ripple_age < 1.1f)
        out[0] = (ShoalFootprint){(int)s->ripple_x - 28, (int)s->ripple_y - 12, 57, 25, (unsigned)(s->ripple_age * 1000)};
    out[1] = (ShoalFootprint){12, 8, 296, 37, (unsigned)(s->stock * 3 + s->mode)};
    if (s->mode == 2)
        out[2] = (ShoalFootprint){315, 8, 97, 37, s->challenge_meals * 64 + (unsigned)ceilf(s->challenge_left)};
}
