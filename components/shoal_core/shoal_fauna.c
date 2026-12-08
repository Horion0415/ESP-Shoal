// SPDX-License-Identifier: Apache-2.0
#include "shoal_fauna.h"

#include <math.h>
#include <string.h>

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

enum { M_FERN, M_BAMBOO, M_TRUMPET, M_TURTLE_SIDE, M_TURTLE_OBLIQUE, M_TURTLE_FRONT, M_SHARK };
enum { WIDTH = 1024, HEIGHT = 600 };
static const float tau = 6.283185307f;
static const float visit_duration = 16.0f;
static const float dive_duration = 4.8f;

typedef struct { int x, y; } Anchor;
static const Anchor fern_roots[3] = {{246, 480}, {883, 445}, {951, 488}};
static const Anchor fan_perches[3] = {{668, 302}, {335, 326}, {554, 467}};
static const Anchor snail_ground[3] = {{816, 546}, {330, 488}, {605, 557}};

static unsigned habitat(int scene) { return scene >= 0 && scene < 3 ? (unsigned)scene : 0; }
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
        .x = (int16_t)((int)floorf(x + .5f) - width/2),
        .y = (int16_t)((int)floorf(y + .5f) - height/2),
        .w = (int16_t)width, .h = (int16_t)height, .model = (uint8_t)model,
        .frame = (uint8_t)((unsigned)animation % fauna_models[model].count),
        .flipped = flipped, .behind = behind,
    };
}

static void locate(const ShoalFauna *s, unsigned scene, ShoalFaunaPose out[SHOAL_FAUNA_OBJECTS])
{
    float t = s->time, cycle = tau*t/120;
    Anchor a = fern_roots[scene];
    int fh = scene == 0 ? 76 : scene == 1 ? 63 : 57;
    pose(&out[SHOAL_FAUNA_FERN], M_FERN, t*1.7f, a.x, a.y-fh/2, fh*.82f, fh, scene==2, false);

    a = fan_perches[scene];
    float walk = sinf(cycle*3 + (float)scene);
    // Filter feeding alternates opening the fans and brushing them toward the mouth.
    pose(&out[SHOAL_FAUNA_BAMBOO], M_BAMBOO, t*3.8f, a.x + walk*11, a.y + walk*1.7f - 13,
         59, 28, scene==1, false);

    a = snail_ground[scene];
    float crawl = sinf(cycle + s->turtle_phase);
    pose(&out[SHOAL_FAUNA_TRUMPET], M_TRUMPET, t*(104.f/120.f), a.x + 25*crawl, a.y - 10 + 3*crawl,
         42, 23, cosf(cycle+s->turtle_phase)<0, false);

    // The long axis follows a submerged oval. Near head-on turns use distinct photographs.
    float path = 3*cycle+s->turtle_phase, along = sinf(path), heading = cosf(path);
    float near = .5f + .5f*cosf(path-.66f);
    float x = 512 + 342*along, y = 322 + 66*near + 19*sinf(2*path+.48f);
    if (scene == 1) y -= 10;
    if (scene == 2) y += 21;
    float side = fabsf(heading);
    unsigned view = side < .25f ? M_TURTLE_FRONT : side < .64f ? M_TURTLE_OBLIQUE : M_TURTLE_SIDE;
    float dive = 0;
    if (s->dive_age >= 0) {
        float f = s->dive_age / dive_duration;
        dive = sinf(tau*.5f * sqrtf(f));
        dive *= dive;
    }
    y += 42*dive;
    float scale = .79f + .32f*near - .17f*dive;
    float width = (65 + 42*side)*scale, height = (55 - 3*side)*scale;
    pose(&out[SHOAL_FAUNA_TURTLE], view, t*5.3f + .8f*sinf(2*cycle) + 3*dive, x, y, width, height,
         heading < 0, near - .68f*dive < .50f);

    out[SHOAL_FAUNA_SHARK] = (ShoalFaunaPose){0};
    if (scene != 1 || s->shark_age < 0 || s->shark_age >= visit_duration) return;
    float u = s->shark_age / visit_duration;
    float approach = sinf(u*tau*.5f);
    float size = 155 + 34*approach;
    x = -100 + u*(WIDTH+200);
    if (s->shark_direction < 0) x = WIDTH-x;
    y = 166 + 33*approach + 2.4f*sinf(s->shark_age*1.55f);
    pose(&out[SHOAL_FAUNA_SHARK], M_SHARK, s->shark_age*8.55f, x, y, size, size*.392f,
         s->shark_direction<0, true);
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
    s->turtle_phase = -.53f + .68f*random_unit(s);
    s->dive_age = -1;
    s->shark_age = -1;
    s->shark_wait = 90 + 75*random_unit(s);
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
    if (scene!=1 || s->shark_age>=0) return false;
    s->shark_age = 0;
    s->shark_wait = 120 + 100*random_unit(s);
    s->shark_direction = -s->shark_direction;
    refresh(s, 1);
    return true;
}

void shoal_fauna_step(ShoalFauna *s, float dt, int scene)
{
    if (!(dt>0)) return;
    if (s->scene != scene)
        s->dive_age = -1;
    if (s->dive_age >= 0) {
        s->dive_age += dt;
        if (s->dive_age >= dive_duration)
            s->dive_age = -1;
    }
    s->time += dt;
    if (s->time >= 120) s->time = fmodf(s->time,120);
    if (scene!=1) {
        s->shark_age = -1;
    } else if (s->shark_age>=0) {
        s->shark_age += dt;
        if (s->shark_age>=visit_duration) s->shark_age=-1;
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

void shoal_fauna_footprints(const ShoalFauna *s, int scene, ShoalFootprint *out)
{
    ShoalFaunaPose scratch[SHOAL_FAUNA_OBJECTS];
    const ShoalFaunaPose *visible = poses(s, habitat(scene), scratch);
    for (int i=0; i<SHOAL_FAUNA_OBJECTS; ++i) {
        const ShoalFaunaPose *p = &visible[i];
        unsigned key = p->frame | ((unsigned)p->model<<4) | ((unsigned)p->flipped<<8) |
                       ((unsigned)p->behind<<9) | (habitat(scene)<<10);
        out[i] = (ShoalFootprint){p->x,p->y,p->w,p->h,key};
    }
}

static inline uint16_t over(uint16_t src, uint16_t dst, unsigned a)
{
    if (a==15) return src;
    unsigned rb = (((src&0xf81fu)*a + (dst&0xf81fu)*(16-a))>>4)&0xf81fu;
    unsigned g = (((src&0x07e0u)*a + (dst&0x07e0u)*(16-a))>>4)&0x07e0u;
    return (uint16_t)(rb | g);
}

typedef struct { uint16_t *out; int stride,x,y,right,bottom; } FaunaClip;

static void draw_pose(const ShoalFaunaPose *p, unsigned scene, const uint8_t *mask, const FaunaClip *c)
{
    int left = imax(0,imax(c->x,p->x)), right = imin(WIDTH,imin(c->right,p->x+p->w));
    int top = imax(0,imax(c->y,p->y)), bottom = imin(HEIGHT,imin(c->bottom,p->y+p->h));
    if (left>=right || top>=bottom) return;
    const FaunaModel *model = &fauna_models[p->model];
    const FaunaFrame *frame = model->frames+p->frame;
    const uint16_t *colors = model->palette[scene][p->behind];
    unsigned xstep = (((unsigned)frame->w<<16)+(unsigned)p->w-1)/(unsigned)p->w;
    for (int y=top; y<bottom; ++y) {
        unsigned sy = (unsigned)((y-p->y)*frame->h/p->h);
        const uint8_t *mrow = mask ? mask + y*(WIDTH/8) : NULL;
        uint16_t *dest = c->out+(y-c->y)*c->stride;
        const uint8_t *r = frame->pixels+frame->rows[sy];
        const uint8_t *end = frame->pixels+frame->rows[sy+1];
        while (r<end) {
            int start = *r++, tag=*r++, n=tag&127;
            const uint8_t *idx = r, *alpha = r+n;
            r += n + ((tag&128) ? 0 : (n+1)/2);
            // Ceiling boundaries match nearest-neighbour source addressing on both faces.
            int l = (start*p->w + frame->w-1)/frame->w;
            int h = ((start+n)*p->w + frame->w-1)/frame->w;
            int lo = imax(left,p->x+(p->flipped?p->w-h:l));
            int hi = imin(right,p->x+(p->flipped?p->w-l:h));
            if (lo>=hi) continue;
            int sx = p->flipped ? p->w-1-(lo-p->x) : lo-p->x;
            // Shared fixed-point coordinates keep arbitrary clips byte-identical.
            int pos = sx*(int)xstep;
            int step = p->flipped ? -(int)xstep : (int)xstep;
            for (int x=lo; x<hi; ++x,pos+=step) {
                if (mrow && (mrow[x>>3] & (0x80u>>(x&7)))) continue;
                int q = imax(0,imin(n-1,(pos>>16)-start));
                unsigned a = tag&128 ? 15 : (alpha[q/2]>>((q&1)*4))&15;
                uint16_t *pixel = dest + x-c->x;
                *pixel = over(colors[idx[q]],*pixel,a);
            }
        }
    }
}

void shoal_fauna_draw(const ShoalFauna *s, int scene, const uint8_t *mask, uint16_t *pixels,
                      int stride, int x, int y, int w, int h, bool behind)
{
    if (w<=0 || h<=0 || y+h<100) return;
    unsigned sc = habitat(scene);
    ShoalFaunaPose scratch[SHOAL_FAUNA_OBJECTS];
    const ShoalFaunaPose *visible = poses(s, sc, scratch);
    FaunaClip c = {pixels,stride,x,y,x+w,y+h};
    if (behind) draw_pose(&visible[SHOAL_FAUNA_SHARK],sc,mask,&c);
    for (int i=0; i<SHOAL_FAUNA_SHARK; ++i)
        if (visible[i].behind==behind) draw_pose(&visible[i],sc,behind?mask:NULL,&c);
}
