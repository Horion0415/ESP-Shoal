// SPDX-License-Identifier: Apache-2.0
#include "shoal_ecology.h"
#include "shoal_catalog.h"
#include <math.h>
#include <string.h>

enum { EGG_SECONDS = 32, LARVAL_SECONDS = 14, FRY_SECONDS = 34 };
static unsigned stocked(const Shoal *w) { return (unsigned)w->config.school_size + 1; }

static void nest_site(int scene, int *x, int *y)
{
    shoal_life_root(scene % 3, scene == 1 ? 1 : 0, x, y);
    if (scene == 3) {
        *x = 748;
        *y = 415;
        return;
    }
    *y -= 35;
}

bool shoal_ecology_announces_recruits(const ShoalNursery *nursery)
{
    return nursery->stage == SHOAL_NEST_IDLE && nursery->resident_count > 0 && nursery->cooldown >= 49.f;
}

const char *shoal_ecology_label(ShoalNestStage stage)
{
    static const char *const names[] = {"", "COURTING", "EGGS", "LARVAE", "FRY"};
    return names[stage];
}

void shoal_ecology_restock(Shoal *w)
{
    for (int scene = 0; scene < SHOAL_MAX_SCENES; ++scene) {
        ShoalNursery *n = &w->ecology.nurseries[scene];
        n->fed = 0;
        if (n->stage == SHOAL_NEST_COURT)
            n->stage = SHOAL_NEST_IDLE;
    }
}

void shoal_ecology_leave(Shoal *w)
{
    ShoalNursery *n = &w->ecology.nurseries[w->scene];
    unsigned base = stocked(w);
    if (w->count >= base + n->resident_count)
        memcpy(n->residents, w->fish + base, n->resident_count * sizeof(ShoalFish));
    if (n->stage == SHOAL_NEST_COURT)
        n->stage = SHOAL_NEST_IDLE;
}

void shoal_ecology_enter(Shoal *w)
{
    ShoalNursery *n = &w->ecology.nurseries[w->scene];
    unsigned base = stocked(w);
    if (base + n->resident_count <= SHOAL_MAX_FISH) {
        memcpy(w->fish + base, n->residents, n->resident_count * sizeof(ShoalFish));
        w->count = base + n->resident_count;
    }
    w->ecology.knocks = 0;
    w->ecology.sand_age = 2;
    memset(w->life.brush, 0, sizeof(w->life.brush));
}

void shoal_ecology_feed(Shoal *w, unsigned eater)
{
    ShoalNursery *n = &w->ecology.nurseries[w->scene];
    const ShoalFish *fish = &w->fish[eater];
    const ShoalSpecies *sp = shoal_species_info(fish->species);
    if (n->stage == SHOAL_NEST_IDLE && (sp->flags & SHOAL_SP_CAN_BREED) && fish->size >= .60f) {
        // Ensure pair belongs to the same breeding species
        if (n->fed && w->fish[n->parent[!fish->female]].species != fish->species)
            n->fed = 0;
        n->parent[fish->female] = eater;
        n->fed |= 1u << fish->female;
    }
}

void shoal_ecology_knock(Shoal *w, int x, int y)
{
    ShoalEcology *e = &w->ecology;
    // Triple-tap upper-right open water in River (Bull Shark) or Reef (Blue-Spotted Ray)
    if ((w->scene == 1 || w->scene == 3) && w->mode == 1 && x >= 720 && y > 44 && y < 155) {
        e->knocks = w->time - e->last_knock <= 1.4 ? e->knocks + 1 : 1;
        e->last_knock = w->time;
        if (e->knocks == 3) {
            shoal_fauna_call(&w->fauna, w->scene);
            e->knocks = 0;
        }
    } else {
        e->knocks = 0;
    }
    ShoalNursery *n = &e->nurseries[w->scene];
    if (n->stage == SHOAL_NEST_COURT) {
        n->stage = SHOAL_NEST_IDLE;
        n->cooldown = 7;
    }
}

static void next_stage(ShoalNursery *n, ShoalNestStage stage)
{
    n->stage = stage;
    n->age = 0;
}

// Newly free-swimming fry keep this pose when they join the independent school.
void shoal_ecology_fry(const Shoal *w, unsigned index, ShoalFish *fish)
{
    int x, y;
    nest_site(w->scene, &x, &y);
    const ShoalNursery *n = &w->ecology.nurseries[w->scene];
    int parent_sp = n->parent[0] < w->count ? w->fish[n->parent[0]].species : NEON;
    float age = fminf(FRY_SECONDS, n->age);
    float t = floorf(age * 30) / 30.f;
    float a = t * (.64f + index * .12f) + index * 2.6f;
    float span = 7 + t * .32f;
    *fish = (ShoalFish){
        .x = x + span * sinf(a),
        .y = y - 7 - index * 5 + 4 * sinf(a * .58f),
        .z = -20 + 6 * cosf(a),
        .heading = atan2f(-6 * sinf(a), span * cosf(a)),
        .speed = 22,
        .size = .12f + .18f * (t / FRY_SECONDS),
        .species = parent_sp,
        .female = index == 0,
        .temperament = .25f + .35f * index,
        .phase = fmodf(t * 12.f + index, 6.2831853f),
        .effort = 0.8f,
    };
}

static void recruit(Shoal *w, ShoalNursery *n)
{
    for (unsigned i = 0;
         i < n->brood_size && w->count < SHOAL_MAX_FISH && n->resident_count < SHOAL_RECRUITS; ++i) {
        ShoalFish f;
        shoal_ecology_fry(w, i, &f);
        w->fish[w->count++] = f;
        n->residents[n->resident_count++] = f;
    }
    n->cooldown = 55;
    next_stage(n, SHOAL_NEST_IDLE);
}

void shoal_ecology_step(Shoal *w, float dt)
{
    ShoalEcology *e = &w->ecology;
    e->sand_age = fminf(2, e->sand_age + dt);
    e->sand_rest = fmaxf(0, e->sand_rest - dt);

    // Optional slow glass micro-algae growth under bright light (cleared by Pleco & Snails!)
    if (w->algae_enabled) {
        const ShoalWaterOptics *opt = shoal_optics_preset(w->scene);
        ShoalLightingState light = shoal_optics_lighting(opt, w->light_mode, w->day_phase);
        if (light.night_factor < 120) {
            unsigned prev_step = (unsigned)((w->time - dt) * 0.4);
            unsigned cur_step = (unsigned)(w->time * 0.4);
            if (cur_step != prev_step) {
                int idx = (int)(cur_step % SHOAL_ALGAE_SPOTS);
                if (e->algae[idx].density < 180)
                    e->algae[idx].density = (uint8_t)(e->algae[idx].density + 4);
            }
        }
    }

    int scenes = w->scene_count > 0 ? w->scene_count : SHOAL_SCENES;
    for (int scene = 0; scene < scenes && scene < SHOAL_MAX_SCENES; ++scene) {
        ShoalNursery *n = &e->nurseries[scene];
        n->cooldown = fmaxf(0, n->cooldown - dt);
        if (n->stage != SHOAL_NEST_IDLE)
            n->age = n->stage == SHOAL_NEST_FRY ? fminf(FRY_SECONDS, n->age + dt) : n->age + dt;
        if (n->stage == SHOAL_NEST_EGGS && n->age >= EGG_SECONDS)
            next_stage(n, SHOAL_NEST_LARVAE);
        if (n->stage == SHOAL_NEST_LARVAE && n->age >= LARVAL_SECONDS)
            next_stage(n, SHOAL_NEST_FRY);
        if (scene != w->scene)
            continue;
        if (n->stage == SHOAL_NEST_FRY && n->age >= FRY_SECONDS) {
            recruit(w, n);
        } else if (n->stage == SHOAL_NEST_COURT) {
            int x, y;
            nest_site(scene, &x, &y);
            if (n->parent[0] >= w->count || n->parent[1] >= w->count) {
                next_stage(n, SHOAL_NEST_IDLE);
                continue;
            }
            const ShoalFish *a = &w->fish[n->parent[0]], *b = &w->fish[n->parent[1]];
            if (fabsf(a->x - x) < 62 && fabsf(b->x - x) < 62 && fabsf(a->y - y) < 45 &&
                fabsf(b->y - y) < 45 && fabsf(a->z - b->z) < 55) {
                n->together += dt;
                if (n->together > .8f) {
                    n->fed = 0;
                    next_stage(n, SHOAL_NEST_EGGS);
                }
            } else {
                n->together = 0;
            }
        } else if (n->stage == SHOAL_NEST_IDLE && n->fed == 3 && n->cooldown == 0 &&
                   w->count < SHOAL_MAX_FISH && n->resident_count < SHOAL_RECRUITS && w->scare_age >= 6) {
            unsigned room = SHOAL_MAX_FISH - w->count;
            unsigned local_room = SHOAL_RECRUITS - n->resident_count;
            if (room > local_room)
                room = local_room;
            n->brood_size = room < SHOAL_FRY_COUNT ? room : SHOAL_FRY_COUNT;
            n->together = 0;
            next_stage(n, SHOAL_NEST_COURT);
        }
    }
    for (unsigned i = stocked(w); i < w->count; ++i)
        w->fish[i].size = fminf(.72f, w->fish[i].size + .002f * dt);
}

void shoal_ecology_target(const Shoal *w, unsigned i, float *dx, float *dy, float *dz)
{
    const ShoalNursery *n = &w->ecology.nurseries[w->scene];
    const ShoalFish *f = &w->fish[i];
    int x, y;
    float depth;
    if (n->stage == SHOAL_NEST_COURT && (i == n->parent[0] || i == n->parent[1])) {
        nest_site(w->scene, &x, &y);
        x += f->female ? -12 : 12;
        depth = -22;
    } else if (!shoal_species_info(f->species)->bottom && w->scare_age < 3.5f &&
               fabsf(f->x - w->scare_x) < 235 && fabsf(f->y - w->scare_y) < 180) {
        if (w->diorama_3d) {
            // Dart straight behind the real photographed hardscape cover (driftwood arch, Seiryu stone, roots, coral)!
            static const int16_t shelters[4][2][2] = {
                {{365, 360}, {755, 350}}, // 0 WOOD: behind left/right mossy driftwood arch flanks
                {{295, 295}, {535, 355}}, // 1 RIVER: behind tall Oyaishi & Fukuishi Seiryu stones
                {{745, 315}, {235, 405}}, // 2 AMBER: deep inside spiderwood roots or sunken cave
                {{255, 345}, {765, 335}}, // 3 REEF: behind left & right branching Acropora coral islands
            };
            int sc = w->scene >= 0 && w->scene < 4 ? w->scene : 0;
            bool first = fabsf(f->x - shelters[sc][0][0]) < fabsf(f->x - shelters[sc][1][0]);
            x = shelters[sc][first ? 0 : 1][0];
            y = shelters[sc][first ? 0 : 1][1];
            depth = -72.f;
        } else {
            // A startled school heads for the nearer planted refuge, then emerges.
            int x0, y0, x1, y1;
            shoal_life_root(w->scene % 3, 0, &x0, &y0);
            shoal_life_root(w->scene % 3, 1, &x1, &y1);
            bool first = fabsf(f->x - x0) < fabsf(f->x - x1);
            x = first ? x0 : x1;
            y = (first ? y0 : y1) - 34;
            depth = -48;
        }
    } else {
        return;
    }
    *dx = x - f->x;
    *dy = y - f->y;
    *dz = depth - f->z;
}

float shoal_substrate_height(int scene, float x, float z)
{
    static const int heights[4][5] = {
        {494, 509, 520, 508, 498}, // 0: Wood
        {503, 492, 505, 521, 507}, // 1: Riverbank
        {495, 514, 507, 519, 501}, // 2: Blackwater
        {492, 515, 528, 512, 488}, // 3: Coral Reef sandy canyon
    };
    int sc = scene >= 0 && scene < 4 ? scene : 0;
    float t = fminf(3.999f, fmaxf(0, x / 256.f));
    int k = (int)t;
    const int *h = heights[sc];
    return h[k] + (t - k) * (h[k + 1] - h[k]) + .14f * z;
}

void shoal_ecology_sift(Shoal *w, const ShoalFish *f, float mouth_x, float screen_y)
{
    ShoalEcology *e = &w->ecology;
    if (e->sand_rest > 0 || f->y + 17 * f->size < shoal_substrate_height(w->scene, mouth_x, f->z) ||
        w->scare_age < 2 || !shoal_species_info(f->species)->bottom)
        return;
    e->sand_age = 0;
    e->sand_rest = 3.5f + f->temperament * 2;
    e->sand_fish = (unsigned)(f - w->fish);
    e->sand_x = mouth_x;
    e->sand_y = screen_y + f->size * 8;
    ++e->sifts;
}

static void soft_pixel(uint16_t *out, int stride, int x, int y, int w, int h,
                       int px, int py, uint16_t ink, unsigned alpha)
{
    if ((unsigned)(px - x) < (unsigned)w && (unsigned)(py - y) < (unsigned)h) {
        uint16_t *dst = out + (py - y) * stride + px - x;
        *dst = shoal_blend565(ink, *dst, alpha);
    }
}

void shoal_ecology_footprints(const Shoal *w, ShoalFootprint out[SHOAL_ECO_OBJECTS])
{
    const ShoalNursery *n = &w->ecology.nurseries[w->scene];
    int x, y;
    nest_site(w->scene, &x, &y);
    if (n->stage >= SHOAL_NEST_EGGS) {
        unsigned phase =
            n->stage == SHOAL_NEST_EGGS
                ? (n->age >= EGG_SECONDS * .55f)
                : (unsigned)(fminf(n->age, FRY_SECONDS) * (n->stage == SHOAL_NEST_FRY ? 30 : 15));
        out[0] = (ShoalFootprint){x - 41, y - 30, 83, 51, (unsigned)n->stage * 65536 + phase};
    }
    if (w->ecology.sifts && w->ecology.sand_age < 1.25f)
        out[1] = (ShoalFootprint){(int)w->ecology.sand_x - 28, (int)w->ecology.sand_y - 22, 57, 28,
                                  (unsigned)(w->ecology.sand_age * 30)};
    if (n->stage != SHOAL_NEST_IDLE || shoal_ecology_announces_recruits(n))
        out[2] = (ShoalFootprint){418, 8, 98, 37, (unsigned)n->stage | (w->count << 4)};
}

void shoal_ecology_draw(const Shoal *w, uint16_t *out, int stride, int x, int y, int width, int h)
{
    ShoalFootprint box[SHOAL_ECO_OBJECTS] = {0};
    shoal_ecology_footprints(w, box);
    const ShoalNursery *n = &w->ecology.nurseries[w->scene];
    const ShoalWaterOptics *opt = shoal_optics_preset(w->scene);
    uint16_t sand_hi = opt->is_marine ? 0xef3b : (w->scene == 2 ? 0x8b06 : 0xd653);
    uint16_t sand_lo = opt->is_marine ? 0xbe34 : (w->scene == 2 ? 0x59e3 : 0xa530);

    for (int layer = 0; layer < 2; ++layer) {
        ShoalFootprint r = box[layer];
        if (!r.w || x >= r.x + r.w || x + width <= r.x || y >= r.y + r.h || y + h <= r.y)
            continue;
        if (layer == 1) {
            // Soft, alpha-faded drifting sand plume with fine individual grains!
            float t = r.pose / 30.f;
            float fade = fmaxf(0.f, 1.f - t / 1.25f);
            unsigned puff_a = (unsigned)(fade * 6.f);
            unsigned grain_a = (unsigned)(fade * 13.f);
            for (int j = 0; j < 14; ++j) {
                float a = t * (.62f + (j % 4) * .09f);
                int px = (int)w->ecology.sand_x + (int)(((j * 7) % 19 - 9) * 2.4f * a);
                int py = (int)w->ecology.sand_y - (int)((38 + j % 5 * 2) * a * (1.f - a * 0.78f)) + j % 3;
                uint16_t col = j % 3 == 0 ? sand_hi : sand_lo;
                soft_pixel(out, stride, x, y, width, h, px, py, col, grain_a);
                if (puff_a > 0) {
                    soft_pixel(out, stride, x, y, width, h, px + 1, py, sand_lo, puff_a);
                    soft_pixel(out, stride, x, y, width, h, px, py + 1, sand_lo, puff_a);
                }
            }
            continue;
        }
        int cx, cy;
        nest_site(w->scene, &cx, &cy);
        if (n->stage == SHOAL_NEST_FRY)
            continue;
        int young = n->stage == SHOAL_NEST_EGGS ? 6 : 4;
        for (int j = 0; j < young; ++j) {
            int px = cx + (j * 17) % 37 - 18, py = cy + (j * 11) % 21 - 10;
            if (n->stage == SHOAL_NEST_EGGS) {
                soft_pixel(out, stride, x, y, width, h, px, py, 0xc612, 13);
                soft_pixel(out, stride, x, y, width, h, px + 1, py, 0xef3a, 14);
                soft_pixel(out, stride, x, y, width, h, px + 1, py + 1,
                           n->age < EGG_SECONDS * .55f ? 0xb5d2 : 0x52ca, 13);
                soft_pixel(out, stride, x, y, width, h, px, py + 1, 0x9d10, 12);
                continue;
            }
            unsigned phase = r.pose & 65535;
            float t = phase / 15.f;
            float wave = sinf(t * (.87f + j * .08f) + j * 1.6f);
            px += (int)(wave * 1.5f);
            int dir = wave < 0 ? -1 : 1;
            soft_pixel(out, stride, x, y, width, h, px, py, 0x52aa, 14);
            soft_pixel(out, stride, x, y, width, h, px - dir, py, 0xe5d1, 13);
            soft_pixel(out, stride, x, y, width, h, px - 2 * dir, py, 0xc595, 11);
        }
    }
}
