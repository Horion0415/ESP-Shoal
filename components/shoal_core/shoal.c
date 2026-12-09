// SPDX-License-Identifier: Apache-2.0
#include "shoal_catalog.h"
#include "shoal_ecology.h"
#include "shoal_footprints.h"
#include "shoal_feeding.h"
#include "shoal_water.h"
#include <math.h>
#include <string.h>

#define PI_F 3.14159265f
#define TAU_F (2.0f * PI_F)

const ShoalConfig shoal_default_config = {.school_size = 6, .cruise_speed = 49.f};

static float limit(float v, float lo, float hi) { return fminf(hi, fmaxf(lo, v)); }

static float random_unit(Shoal *world)
{
    uint32_t v = world->rng;
    v ^= v << 13;
    v ^= v >> 17;
    v ^= v << 5;
    world->rng = v;
    return (float)(v >> 8) * (1.f / 16777216.f);
}

static float angle_error(float to, float from)
{
    float d = to - from;
    if (d > PI_F)
        d -= TAU_F;
    if (d < -PI_F)
        d += TAU_F;
    return d;
}

void shoal_emit_bubble(Shoal *s, float x, float y, float z, float radius, uint8_t kind)
{
    // Keep one slot available for a gulp or a food impact. In-flight bubbles finish their rise.
    int capacity = kind == 2 ? SHOAL_MAX_BUBBLES : SHOAL_MAX_BUBBLES - 1;
    int slot = 0;
    while (slot < capacity && s->bubbles[slot].active) ++slot;
    if (slot == capacity) return;
    s->bubbles[slot] = (ShoalBubble){
        .x = limit(x, 8.f, SHOAL_WIDTH - 8.f),
        .y = limit(y, 18.f, SHOAL_HEIGHT - 8.f),
        .z = limit(z, -145.f, 145.f),
        .vy = 28.f + radius * 16.f + random_unit(s) * 14.f,
        .radius = limit(radius, 1.2f, 5.2f),
        .phase = TAU_F * random_unit(s),
        .age = 0.f,
        .kind = kind,
        .active = true,
    };
}

static void step_bubbles(Shoal *s, float dt)
{
    const ShoalWaterOptics *opt = shoal_optics_preset(s->scene);
    float cur = s->life.current_speed * .85f;

    // A larger air bead overtakes smaller ones in the same diffuser stream.
    if (s->diffuser_on && opt->diffuser_x > 0) {
        float rate = 1.15f + .18f * s->current_scale;
        if (random_unit(s) < rate * dt) {
            float bx = (float)opt->diffuser_x + (random_unit(s) - 0.5f) * 12.f;
            float by = (float)opt->diffuser_y + (random_unit(s) - 0.5f) * 4.f;
            float bz = -24.f + random_unit(s) * 32.f;
            float rad = 1.6f + random_unit(s) * 2.1f;
            shoal_emit_bubble(s, bx, by, bz, rad, 0);
        }
    }
    if (s->v2_optics && s->scene_count > SHOAL_SCENES && random_unit(s) < .34f * dt) {
        // Real planted-tank & coral-reef oxygen pearling micro-bubbles rising from driftwood/stems/coral!
        static const int16_t pearl_xy[4][2] = {{680, 320}, {285, 310}, {790, 340}, {755, 345}};
        int sc = s->scene >= 0 && s->scene < 4 ? s->scene : 0;
        shoal_emit_bubble(s, (float)pearl_xy[sc][0] + (random_unit(s) - 0.5f) * 160.f,
                          (float)pearl_xy[sc][1] + (random_unit(s) - 0.5f) * 60.f,
                          -18.f + random_unit(s) * 48.f, 1.2f + random_unit(s) * 0.8f, 1);
    }

    for (int i = 0; i < SHOAL_MAX_BUBBLES; ++i) {
        ShoalBubble *b = &s->bubbles[i];
        if (!b->active)
            continue;
        b->age += dt;
        if (b->surfaced) {
            b->surface_age += dt;
            if (b->surface_age >= .55f)
                b->active = false;
            continue;
        }
        b->vy = fminf(54.f + 11.f * b->radius, b->vy + 14.f * dt);
        float wobble = sinf(b->age * (4.2f + b->radius * 0.6f) + b->phase) * (4.5f + b->radius * 1.6f);
        b->x += (cur * 0.25f + wobble) * dt;
        b->y -= b->vy * dt;
        if (b->x < 4.f || b->x >= SHOAL_WIDTH - 4.f || b->age > 14.f) {
            b->active = false;
        } else if (b->y <= 14.f) {
            b->y = 14.f;
            b->surfaced = true;
            b->surface_age = 0.f;
        }
    }
}

static int species_for(int stock, unsigned index, unsigned population)
{
    const ShoalStock *preset = shoal_stock_info(stock);
    return index + 1 == population ? preset->bottom : preset->members[index % preset->member_count];
}

static float preferred_y_for_species(Shoal *s, int species)
{
    const ShoalSpecies *sp = shoal_species_info(species);
    switch (sp->preferred_layer) {
    case 0: return 95.f + 78.f * random_unit(s);   // Top (Betta, surface cruisers)
    case 1: return 128.f + 108.f * random_unit(s); // Upper-mid (Gourami, Rasbora, Tang, Anthias)
    case 2: return 175.f + 135.f * random_unit(s); // Mid (Neon, Cherry, Discus, Yellow Tang)
    case 3: return 275.f + 125.f * random_unit(s); // Lower-mid (Clownfish near anemone)
    default: return 468.f + 34.f * random_unit(s); // Bottom (Corydoras, Pleco)
    }
}

static void assign_fish_home(Shoal *s, ShoalFish *f, unsigned idx)
{
    const ShoalSpecies *sp = shoal_species_info(f->species);
    if (sp->flags & SHOAL_SP_ANEMONE_HOST) {
        // Each resident patrols an exposed face of its host.
        f->home_x = ((idx & 1) ? 742.f : 272.f) + (int)(idx % 3) * 16.f - 16.f;
        f->home_y = (idx & 1) ? 416.f : 430.f;
        f->home_z = (idx & 1) ? 86.f : 78.f;
    } else if (sp->flags & SHOAL_SP_CENTERPIECE) {
        f->home_x = 240.f + random_unit(s) * 540.f;
        f->home_y = preferred_y_for_species(s, f->species);
        f->home_z = -50.f + random_unit(s) * 110.f;
    } else {
        f->home_x = f->x;
        f->home_y = f->y;
        f->home_z = f->z;
    }
}

static float patrol_x(const ShoalFish *f, float forward_x, float distance, float margin)
{
    float direction = forward_x < 0.f ? -1.f : 1.f;
    if (f->x < margin) direction = 1.f;
    else if (f->x > SHOAL_WIDTH - margin) direction = -1.f;
    return limit(f->x + direction * distance, margin - 85.f, SHOAL_WIDTH - margin + 85.f);
}

static float fish_default_size(const ShoalFish *f, int species)
{
    const ShoalSpecies *sp = shoal_species_info(species);
    if (sp->bottom)
        return sp->base_scale > 0.f ? sp->base_scale : 1.10f;
    if (sp->flags & SHOAL_SP_CENTERPIECE)
        return sp->base_scale * (0.94f + 0.12f * f->temperament);
    return (sp->base_scale > 0.f ? sp->base_scale : 0.78f) * (0.86f + 0.24f * f->temperament);
}

void shoal_set_scene(Shoal *s, int scene)
{
    if (!s || s->scene_count <= 0)
        return;
    int target = ((scene % s->scene_count) + s->scene_count) % s->scene_count;
    if (target == s->scene)
        return;
    shoal_feeding_release(s);
    s->ripple_age = 10;
    shoal_ecology_leave(s);
    s->scene = target;
    shoal_ecology_enter(s);
    memset(s->bubbles, 0, sizeof(s->bubbles));
    // Auto-select compatible marine/freshwater stock when crossing biomes if available.
    const ShoalWaterOptics *opt = shoal_optics_preset(s->scene);
    const ShoalStock *cur_stock = shoal_stock_info(s->stock);
    if (s->stock_count > SHOAL_STOCKS && (opt->is_marine != 0) != cur_stock->marine) {
        for (int k = 0; k < s->stock_count; ++k) {
            if (shoal_stock_info(k)->marine == (opt->is_marine != 0)) {
                shoal_set_stock(s, k);
                break;
            }
        }
    }
}

void shoal_cycle_scene(Shoal *s)
{
    int count = s->scene_count > 0 ? s->scene_count : SHOAL_SCENES;
    int next = (s->scene + 1) % count;
    shoal_feeding_release(s);
    s->ripple_age = 10;
    shoal_ecology_leave(s);
    s->scene = next;
    shoal_ecology_enter(s);
    memset(s->bubbles, 0, sizeof(s->bubbles));
    const ShoalWaterOptics *opt = shoal_optics_preset(s->scene);
    const ShoalStock *cur_stock = shoal_stock_info(s->stock);
    if (s->stock_count > SHOAL_STOCKS && (opt->is_marine != 0) != cur_stock->marine) {
        for (int k = 0; k < s->stock_count; ++k) {
            if (shoal_stock_info(k)->marine == (opt->is_marine != 0)) {
                shoal_set_stock(s, k);
                break;
            }
        }
    }
}

void shoal_set_stock(Shoal *s, int stock)
{
    int count = s->stock_count > 0 ? s->stock_count : SHOAL_STOCKS;
    s->stock = ((stock % count) + count) % count;
    shoal_feeding_release(s);
    shoal_ecology_restock(s);
    unsigned base_count = (unsigned)s->config.school_size + 1;
    if (base_count > SHOAL_MAX_FISH)
        base_count = SHOAL_MAX_FISH;
    if (s->count < base_count)
        s->count = base_count;
    unsigned seen[SHOAL_MAX_SPECIES] = {0};
    const ShoalStock *preset = shoal_stock_info(s->stock);
    for (unsigned i = 0; i < base_count; ++i) {
        ShoalFish *f = &s->fish[i];
        int species = species_for(s->stock, i, base_count);
        if (species >= s->species_count && s->species_count > 0)
            species = species % s->species_count;
        const ShoalSpecies *old_sp = shoal_species_info(f->species);
        const ShoalSpecies *new_sp = shoal_species_info(species);
        if (new_sp->bottom != old_sp->bottom || new_sp->preferred_layer != old_sp->preferred_layer)
            f->y = preferred_y_for_species(s, species);
        if (s->stock_count > SHOAL_STOCKS && new_sp->flags & SHOAL_SP_MARINE) {
            f->x = 240.f + random_unit(s) * 540.f;
            f->z = -80.f + random_unit(s) * 165.f;
        }
        f->species = species;
        // A new bronze stock can include the pale aquarium morph.
        f->albino = i + 1 == base_count && preset->members[0] == BRONZE_CORY &&
                    (s->ecology.nurseries[s->scene].resident_count || random_unit(s) < 1.f / 16);
        f->female = (seen[species]++ % 2) == 0;
        f->size = fish_default_size(f, species);
        f->next_goal = 0;
        f->holding = false;
        f->state = SHOAL_FISH_CRUISE;
        assign_fish_home(s, f, i);
    }
}

void shoal_cycle_stock(Shoal *s)
{
    int count = s->stock_count > 0 ? s->stock_count : SHOAL_STOCKS;
    const ShoalWaterOptics *opt = shoal_optics_preset(s->scene);
    int next = (s->stock + 1) % count;
    // When extended marine/freshwater packs are active, cycle within matching biome stocks.
    if (count > SHOAL_STOCKS) {
        for (int tries = 0; tries < count; ++tries) {
            if (shoal_stock_info(next)->marine == (opt->is_marine != 0))
                break;
            next = (next + 1) % count;
        }
    }
    shoal_set_stock(s, next);
}

static void begin_challenge(Shoal *s)
{
    s->challenge_left = 45;
    s->challenge_meals = 0;
    memset(s->food, 0, sizeof(s->food));
}

void shoal_set_mode(Shoal *s, int mode)
{
    s->mode = ((mode % 3) + 3) % 3;
    if (s->mode == 2)
        begin_challenge(s);
}

void shoal_cycle_mode(Shoal *s)
{
    shoal_set_mode(s, (s->mode + 1) % 3);
}

void shoal_cycle_food_kind(Shoal *s)
{
    s->food_kind = (uint8_t)((s->food_kind + 1) % SHOAL_FOOD_KINDS);
}

void shoal_cycle_light_mode(Shoal *s)
{
    s->light_mode = (ShoalLightMode)((s->light_mode + 1) % SHOAL_LIGHT_MODES);
}

void shoal_startle(Shoal *s, int x, int y)
{
    s->scare_x = limit((float)x, 0, 1023);
    s->scare_y = limit((float)y, 0, 599);
    s->scare_age = 0;
    shoal_life_startle(&s->life, x, y);
    shoal_fauna_startle(&s->fauna, s->scene, x, y);
    shoal_ecology_knock(s, x, y);
    s->ripple_x = s->scare_x;
    s->ripple_y = s->scare_y;
    s->ripple_age = 0;
}

void shoal_pointer_lure(Shoal *s, int x, int y, bool active)
{
    s->lure_active = active;
    if (active) {
        s->lure_x = limit((float)x, 68.f, SHOAL_WIDTH - 68.f);
        s->lure_y = limit((float)y, 56.f, SHOAL_HEIGHT - 56.f);
    }
}

void shoal_set_camera(Shoal *s, float cam_x, float cam_y)
{
    if (!s)
        return;
    s->cam_target_x = limit(cam_x, -1.0f, 1.0f);
    s->cam_target_y = limit(cam_y, -1.0f, 1.0f);
    s->parallax_auto = false;
}

void shoal_set_parallax_auto(Shoal *s, bool enabled)
{
    if (!s)
        return;
    s->parallax_auto = enabled;
    if (!enabled) {
        s->cam_target_x = 0.0f;
        s->cam_target_y = 0.0f;
    }
}

void shoal_tap(Shoal *s, int x, int y)
{
    if (!s->hud_hidden && y >= 8 && y <= 44 && x >= 12 && x <= 307) {
        if (x <= 105)
            shoal_cycle_scene(s);
        else if (x >= 112 && x <= 204)
            shoal_cycle_stock(s);
        else if (x >= 211)
            shoal_cycle_mode(s);
        return;
    }
    // Optional v2 HUD pills on top-right: Food kind (x=760..856) & Light mode (x=864..960)
    if (!s->hud_hidden && s->v2_optics && y >= 8 && y <= 44 && x >= 760 && x <= 965) {
        if (x <= 858)
            shoal_cycle_food_kind(s);
        else
            shoal_cycle_light_mode(s);
        return;
    }
    if (s->mode == 1)
        shoal_startle(s, x, y);
    else {
        if (s->mode == 2 && (s->challenge_left <= 0 || s->challenge_meals >= 8))
            begin_challenge(s);
        shoal_feed_kind(s, x, y, (ShoalFoodKind)s->food_kind);
    }
}

bool shoal_spawn_fish(Shoal *s, int species)
{
    if (!s || s->count >= SHOAL_MAX_FISH)
        return false;
    int max_sp = s->species_count > 0 ? s->species_count : SHOAL_SPECIES;
    if (species < 0 || species >= max_sp)
        return false;
    ShoalFish *f = &s->fish[s->count++];
    memset(f, 0, sizeof(*f));
    const ShoalSpecies *sp = shoal_species_info(species);
    f->species = species;
    f->female = (s->count & 1) == 0;
    f->temperament = random_unit(s);
    f->x = sp->bottom ? 260.f + 460.f * random_unit(s) : 180.f + 640.f * random_unit(s);
    f->y = preferred_y_for_species(s, species);
    f->z = sp->bottom ? 45.f + random_unit(s) * 55.f : -90.f + random_unit(s) * 175.f;
    f->heading = (random_unit(s) - 0.5f) * TAU_F;
    f->phase = TAU_F * random_unit(s);
    f->size = fish_default_size(f, species);
    f->speed = 24.f + 16.f * random_unit(s);
    f->effort = 0.7f;
    f->breath_timer = 14.f + random_unit(s) * 28.f;
    f->goal_x = f->x;
    f->goal_y = f->y;
    f->goal_z = f->z;
    assign_fish_home(s, f, s->count - 1);
    return true;
}

bool shoal_remove_fish(Shoal *s, unsigned index)
{
    if (!s || s->count <= 1 || index >= s->count)
        return false;
    shoal_feeding_release(s);
    for (unsigned i = index; i + 1 < s->count; ++i)
        s->fish[i] = s->fish[i + 1];
    s->count--;
    return true;
}

bool shoal_trigger_breed(Shoal *s)
{
    if (!s)
        return false;
    ShoalNursery *nur = &s->ecology.nurseries[s->scene];
    unsigned male = 0, female = 0;
    bool has_m = false, has_f = false;
    int target_sp = -1;
    for (unsigned i = 0; i < s->count; ++i) {
        if (!(shoal_species_info(s->fish[i].species)->flags & SHOAL_SP_CAN_BREED))
            continue;
        if (target_sp < 0)
            target_sp = s->fish[i].species;
        if (s->fish[i].species != target_sp)
            continue;
        if (s->fish[i].female && !has_f) {
            female = i;
            has_f = true;
        } else if (!s->fish[i].female && !has_m) {
            male = i;
            has_m = true;
        }
    }
    if (!has_m || !has_f)
        return false;
    nur->parent[0] = male;
    nur->parent[1] = female;
    nur->fed = 3;
    nur->cooldown = 0;
    s->scare_age = 10.f;
    return true;
}

void shoal_init(Shoal *s, uint32_t seed, const ShoalConfig *config)
{
    memset(s, 0, sizeof(*s));
    shoal_optics_init();
    s->rng = seed ? seed : 1;
    s->scene_count = SHOAL_SCENES;
    s->stock_count = SHOAL_STOCKS;
    s->species_count = SHOAL_SPECIES;
    s->light_mode = SHOAL_LIGHT_DAY;
    s->day_phase = 0.25f;
    s->current_scale = 1.0f;
    s->food_kind = SHOAL_FOOD_PELLET;
    s->diffuser_on = true;
    s->algae_enabled = false;
    s->v2_optics = true;

    shoal_life_init(&s->life, s->rng);
    shoal_fauna_init(&s->fauna, s->rng);
    shoal_water_step_current(s, 0.f);
    s->config = config ? *config : shoal_default_config;
    s->config.school_size = (int)limit((float)s->config.school_size, 1, SHOAL_MAX_FISH - 1);
    s->config.cruise_speed = limit(s->config.cruise_speed, 12, 100);
    s->count = (unsigned)s->config.school_size + 1;
    s->school_x = 790;
    s->school_y = 217;
    s->school_z = 68;
    s->next_school_goal = 7;
    for (int sp = 0; sp < SHOAL_MAX_SPECIES; ++sp) {
        s->group_x[sp] = 220.f + random_unit(s) * 580.f;
        s->group_y[sp] = 140.f + random_unit(s) * 185.f;
        s->group_z[sp] = -85.f + random_unit(s) * 170.f;
        s->group_next_goal[sp] = 4.0 + random_unit(s) * 6.0;
    }
    s->ripple_age = s->scare_age = 10;

    // Seed glass micro-algae spot positions near corners/edges
    static const int16_t algae_xy[SHOAL_ALGAE_SPOTS][2] = {
        {28, 120}, {42, 260}, {34, 410}, {990, 145}, {982, 295}, {978, 430},
        {140, 562}, {310, 572}, {690, 568}, {860, 558}, {520, 574}, {950, 96}
    };
    for (int i = 0; i < SHOAL_ALGAE_SPOTS; ++i) {
        s->ecology.algae[i].x = algae_xy[i][0];
        s->ecology.algae[i].y = algae_xy[i][1];
        s->ecology.algae[i].density = 0;
    }

    unsigned seen[SHOAL_MAX_SPECIES] = {0};
    for (unsigned i = 0; i < s->count; ++i) {
        ShoalFish *f = &s->fish[i];
        f->species = species_for(0, i, s->count);
        f->female = (seen[f->species]++ % 2) == 0;
        const ShoalSpecies *sp = shoal_species_info(f->species);
        bool bottom = sp->bottom;
        f->x = bottom ? 350 + 195 * random_unit(s) : 178 + random_unit(s) * 375;
        f->y = bottom ? 473 + 34 * random_unit(s) : 165 + random_unit(s) * 130;
        f->z = bottom ? 83 : -105 + random_unit(s) * 184;
        f->heading = bottom ? 2.9f : -.45f + random_unit(s) * .95f;
        f->phase = TAU_F * random_unit(s);
        f->size = bottom ? 1.12f : f->species == HONEY ? 1.14f : .66f + .24f * random_unit(s);
        f->temperament = random_unit(s);
        f->speed = 26 + 19 * random_unit(s);
        f->effort = 0.7f;
        f->breath_timer = 18.f + random_unit(s) * 30.f;
        f->goal_x = f->x;
        f->goal_y = f->y;
        f->goal_z = f->z;
        assign_fish_home(s, f, i);
    }
}

void shoal_bind_assets(Shoal *world, const ShoalAssets *assets)
{
    if (!world || !assets)
        return;
    shoal_water_bind_current(world, assets);
    shoal_render_invalidate_assets();
    if (assets->scene_count > 0 && assets->scene_count <= SHOAL_MAX_SCENES)
        world->scene_count = assets->scene_count;
    if (assets->species_count > 0 && assets->species_count <= SHOAL_MAX_SPECIES)
        world->species_count = assets->species_count;
    if (assets->stock_count > 0 && assets->stock_count <= SHOAL_MAX_STOCKS)
        world->stock_count = assets->stock_count;
    world->v2_optics = true;
    world->diorama_3d = world->scene >= 0 && world->scene < world->scene_count &&
                        assets->scenes[world->scene].mid_layer.blob != NULL;
    memset(world->anim_meta, 0, sizeof(world->anim_meta));
    for (int i = 0; i < world->scene_count && i < SHOAL_MAX_SCENES; ++i) {
        const ShoalAnim *an = &assets->scenes[i].anim;
        if (an->blob && an->patch_count > 0) {
            world->anim_meta[i].patch_count = an->patch_count;
            world->anim_meta[i].fps_hz = an->fps_hz;
            for (uint8_t p = 0; p < an->patch_count && p < SHOAL_MAX_ANIM_PATCHES; ++p) {
                world->anim_meta[i].patches[p] = (ShoalAnimPatchMeta){
                    .x = an->patches[p].x, .y = an->patches[p].y,
                    .w = an->patches[p].w, .h = an->patches[p].h,
                    .frame_count = an->patches[p].frame_count,
                };
            }
        }
    }
}

void shoal_feed_kind(Shoal *s, int x, int y, ShoalFoodKind kind)
{
    x = (int)limit((float)x, 30, SHOAL_WIDTH - 30);
    y = (int)limit((float)y, 18, SHOAL_HEIGHT - 34);
    s->ripple_x = (float)x;
    s->ripple_y = (float)y;
    s->ripple_age = 0;
    int drop_y = kind == SHOAL_FOOD_FLAKE ? (int)limit((float)y, 18, 120) : (int)limit((float)y, 18, 518);
    int count = kind == SHOAL_FOOD_WAFER ? 2 : (kind == SHOAL_FOOD_LIVE ? 6 : 4);
    int spawned = 0;
    for (int i = 0; i < SHOAL_MAX_FOOD && spawned < count; ++i) {
        if (s->food[i].active)
            continue;
        float spread = kind == SHOAL_FOOD_LIVE ? 36.f : 22.f;
        s->food[i] = (ShoalFood){
            .x = x + (random_unit(s) - .5f) * spread,
            .y = drop_y - 4.f - random_unit(s) * 12.f,
            .z = 5.f + random_unit(s) * 35.f,
            .active = true,
            .kind = (uint8_t)kind,
        };
        ++spawned;
    }
    // Dropping food creates a couple tiny entry bubbles
    shoal_emit_bubble(s, (float)x, (float)drop_y + 4.f, 18.f, 1.8f, 2);
}

void shoal_feed(Shoal *s, int x, int y)
{
    shoal_feed_kind(s, x, y, SHOAL_FOOD_PELLET);
}

static void move_fish(Shoal *s, unsigned i, float dt, bool has_food, bool night)
{
    ShoalFish *f = &s->fish[i];
    double t = s->time;
    const ShoalSpecies *sp = shoal_species_info(f->species);
    bool bottom = sp->bottom;
    bool surface_breather = (sp->flags & SHOAL_SP_SURFACE_BREATHER) != 0;
    bool glass_grazer = (sp->flags & SHOAL_SP_GLASS_GRAZER) != 0;
    bool anemone_host = (sp->flags & SHOAL_SP_ANEMONE_HOST) != 0;
    bool centerpiece = (sp->flags & SHOAL_SP_CENTERPIECE) != 0;

    if (f->state == SHOAL_FISH_LURE)
        f->state = f->resume_state;
    float forward_x = cosf(f->heading), forward_z = sinf(f->heading);

    // Occasional natural surface air-gulp for Corydoras, Betta, and Gourami
    if (surface_breather && s->scare_age > 4.f) {
        f->breath_timer -= dt;
        if (f->breath_timer <= 0.f) {
            if (f->state != SHOAL_FISH_BREATHE) {
                f->state = SHOAL_FISH_BREATHE;
                f->goal_x = limit(f->x + forward_x * 95.f, 100.f, 924.f);
                f->goal_y = s->diorama_3d ? 54.f : 42.f;
                f->goal_z = limit(f->z + forward_z * 42.f, -95.f, 95.f);
            }
            if (f->y <= (s->diorama_3d ? 66.f : 56.f)) {
                // Gulp surface air and release bubbles; Betta & Gourami blow a cozy bubble-nest cluster!
                int nbub = (f->species == BETTA || f->species == HONEY) ? 3 : 2;
                for (int b = 0; b < nbub; ++b) {
                    shoal_emit_bubble(s, f->x + cosf(f->heading) * (14.f + b * 4.f),
                                      f->y + b * 2.f, f->z, 1.5f + 0.5f * (float)(b & 1), 2);
                }
                f->gape = 0.85f;
                f->state = SHOAL_FISH_CRUISE;
                f->breath_timer = 26.f + random_unit(s) * 34.f;
                f->next_goal = 0;
            }
        }
    }

    if (f->state != SHOAL_FISH_BREATHE && t >= f->next_goal) {
        f->next_goal = t + (centerpiece ? 3.2f : 1.8f) + 4.2f * random_unit(s);
        bool finished_grazing = f->state == SHOAL_FISH_GRAZE;
        f->state = SHOAL_FISH_CRUISE;
        f->graze_timer = 0.f;
        if (!finished_grazing && glass_grazer && s->algae_enabled) {
            // Seek the thickest algae spot to graze clean!
            int best = -1;
            uint8_t best_d = 18;
            for (int k = 0; k < SHOAL_ALGAE_SPOTS; ++k) {
                if (s->ecology.algae[k].density > best_d) {
                    best_d = s->ecology.algae[k].density;
                    best = k;
                }
            }
            if (best >= 0) {
                f->goal_x = (float)s->ecology.algae[best].x;
                f->goal_y = (float)s->ecology.algae[best].y;
                f->goal_z = 110.f;
                f->state = SHOAL_FISH_GRAZE;
            } else {
                f->state = SHOAL_FISH_CRUISE;
            }
        }
        if (f->state != SHOAL_FISH_GRAZE) {
            if (bottom) {
                f->goal_x = patrol_x(f, forward_x, 65.f + random_unit(s) * 135.f, 235.f);
                f->next_goal += 2.5;
                f->goal_z = 35.f + random_unit(s) * 80.f;
                f->goal_y = shoal_substrate_height(s->scene, f->goal_x, f->goal_z) - 9.f - random_unit(s) * 7.f;
            } else if (anemone_host) {
                // Clownfish alternate between playfully patrolling and nestling deep inside their Sea Anemone!
                bool nestle = (s->scene == 3) && (random_unit(s) < 0.46f);
                if (nestle) {
                    f->goal_x = f->home_x + (random_unit(s) - .5f) * 26.f;
                    f->goal_y = f->home_y + (random_unit(s) - .5f) * 20.f;
                    f->goal_z = f->home_z + (random_unit(s) - .5f) * 16.f;
                } else {
                    float lagoon = f->home_x < SHOAL_WIDTH * .5f ? 1.f : -1.f;
                    f->goal_x = f->home_x + lagoon * (85.f + random_unit(s) * 105.f);
                    f->goal_y = f->home_y + (random_unit(s) - .5f) * 110.f;
                    f->goal_z = f->home_z + (random_unit(s) - .5f) * 34.f;
                }
                f->state = SHOAL_FISH_HOST;
            } else if (!finished_grazing && s->v2_optics && s->scene_count > SHOAL_SCENES &&
                       (glass_grazer || centerpiece || f->species == BLUE_TANG ||
                        f->species == YELLOW_TANG || f->species == MOORISH_IDOL) &&
                       random_unit(s) < 0.34f) {
                // Deep Bio-Tank Interaction: swim right up to real driftwood, boulders, leaves & corals to peck biofilm!
                static const int16_t landmarks[4][4][3] = {
                    // 0 WOOD: mossy driftwood upper fork, mid trunk moss, lower roots, left mossy stones
                    {{560, 268, 16}, {710, 325, 18}, {600, 445, 22}, {220, 468, 28}},
                    // 1 RIVER: sunlit main boulder top, middle river stone, far pebble slope, right Vallisneria
                    {{250, 265, 18}, {380, 365, 24}, {625, 420, -15}, {885, 360, 12}},
                    // 2 AMBER: giant sunlit Catappa leaf peak, leaf curl shelter, hanging roots, dark sand floor
                    {{445, 275, 18}, {310, 375, 26}, {855, 255, 12}, {590, 465, 24}},
                    // 3 REEF: left branching staghorn, left soft anemone ledge, right purple sea fan, right LPS coral
                    {{160, 265, 18}, {275, 415, 24}, {825, 240, 18}, {740, 395, 24}},
                };
                int sc = s->scene >= 0 && s->scene < 4 ? s->scene : 0;
                int lm = (int)(random_unit(s) * 4.f) & 3;
                f->goal_x = (float)landmarks[sc][lm][0] + (random_unit(s) - 0.5f) * 32.f;
                f->goal_y = (float)landmarks[sc][lm][1] + (random_unit(s) - 0.5f) * 24.f;
                // Approach the exposed face from the current side of the hardscape.
                f->goal_z = copysignf(42.f + fabsf((float)landmarks[sc][lm][2]), f->z);
                f->state = SHOAL_FISH_GRAZE;
            } else if (centerpiece && !sp->schooling) {
                // Discus, Angelfish, Betta, Moorish Idol, Koi glide gracefully in full 3D depth!
                float r3d = random_unit(s);
                if (s->diorama_3d && s->scene == 0 && r3d < 0.35f) {
                    // Thread right through the mossy driftwood arch window!
                    f->goal_x = 555.f + (random_unit(s) - 0.5f) * 85.f;
                    f->goal_y = 305.f + (random_unit(s) - 0.5f) * 55.f;
                    f->goal_z = f->z < 0.f ? (48.f + random_unit(s) * 45.f) : (-68.f + random_unit(s) * 35.f);
                } else if (r3d < 0.36f) {
                    // Front-glass curiosity glide: swim diagonally toward the viewer showing 3/4 face & full 3D size!
                    f->goal_x = limit(f->x + (random_unit(s) - 0.5f) * 240.f, 185.f, 839.f);
                    f->goal_y = preferred_y_for_species(s, f->species);
                    f->goal_z = 98.f + random_unit(s) * 40.f;
                } else if (r3d < 0.70f) {
                    // Deep-tank recess weave: bank smoothly behind driftwood/corals into far underwater depth!
                    f->goal_x = patrol_x(f, forward_x, 95.f + random_unit(s) * 190.f, 195.f);
                    f->goal_y = preferred_y_for_species(s, f->species);
                    f->goal_z = -140.f + random_unit(s) * 65.f;
                } else {
                    f->goal_x = patrol_x(f, forward_x, 115.f + random_unit(s) * 225.f, 200.f);
                    f->goal_y = preferred_y_for_species(s, f->species);
                    f->goal_z = -128.f + random_unit(s) * 260.f;
                }
                f->state = SHOAL_FISH_CRUISE;
            } else {
                // Reef Tangs occasionally visit the sandy cleaner shrimp station!
                if (s->scene == 3 && (f->species == BLUE_TANG || f->species == YELLOW_TANG) &&
                    random_unit(s) < 0.16f) {
                    f->goal_x = 512.f - s->group_x[f->species] + (random_unit(s) - .5f) * 80.f;
                    f->goal_y = 465.f - s->group_y[f->species];
                    f->goal_z = 35.f - s->group_z[f->species];
                } else {
                    f->goal_x = (random_unit(s) - .5f) * 134.f;
                    f->goal_y = (random_unit(s) - .5f) * 96.f;
                    f->goal_z = (random_unit(s) - .5f) * 90.f;
                }
                f->state = SHOAL_FISH_CRUISE;
            }
        }
        if (f->state == SHOAL_FISH_GRAZE)
            f->next_goal += 5.0;
    }

    float target_x, target_y, target_z;
    if (f->state == SHOAL_FISH_BREATHE || f->state == SHOAL_FISH_GRAZE ||
        bottom || anemone_host || (centerpiece && !sp->schooling)) {
        target_x = f->goal_x;
        target_y = f->goal_y;
        target_z = f->goal_z;
    } else if (s->species_count > SHOAL_SPECIES || f->species != NEON) {
        // Independent species-level shoaling center (mixed species don't merge into one blob)
        int sp_idx = f->species >= 0 && f->species < SHOAL_MAX_SPECIES ? f->species : 0;
        target_x = s->group_x[sp_idx] + f->goal_x;
        target_y = s->group_y[sp_idx] + f->goal_y;
        target_z = s->group_z[sp_idx] + f->goal_z;
    } else {
        target_x = s->school_x + f->goal_x;
        target_y = s->school_y + f->goal_y;
        target_z = s->school_z + f->goal_z;
    }

    float dx = target_x - f->x;
    float dy = target_y - f->y;
    float dz = target_z - f->z;

    // Interactive glass finger lure: curious fish swim over to inspect the user's fingertip!
    bool lured = false;
    if (s->lure_active && s->scare_age > 2.f && f->state != SHOAL_FISH_BREATHE) {
        float lx = s->lure_x - f->x, ly = s->lure_y - f->y;
        float ld = sqrtf(lx * lx + ly * ly);
        if (ld < 360.f && (!bottom || s->lure_y > 380.f)) {
            dx = lx;
            dy = ly;
            dz = 95.f - f->z; // Approach the front glass!
            lured = true;
        }
    }

    shoal_ecology_target(s, i, &dx, &dy, &dz);
    float distance = sqrtf(dx * dx + dy * dy + dz * dz);
    float speed = s->config.cruise_speed * (.79f + .31f * f->temperament);
    float thrust = 1.f;
    if (f->state == SHOAL_FISH_BREATHE) {
        speed *= 1.95f;
    } else if (bottom) {
        speed *= distance < 42.f ? .12f : .52f;
    } else if (centerpiece && !sp->schooling) {
        // Graceful hover-and-inspect cadence for Discus, Angelfish, Betta, Moorish Idol, Koi
        float hover = 0.5f + 0.5f * sinf(0.58f * (float)t + 5.f * f->temperament);
        speed *= distance < 36.f ? 0.24f : (0.55f + 0.62f * hover);
    } else if (sp->schooling) {
        // A powered bout accelerates the body; tail cadence relaxes during the coast.
        float rhythm = (2.7f + 1.8f * f->temperament) * (float)t + i * 1.1f;
        float kick = fmaxf(0.f, sinf(rhythm));
        thrust = .42f + .85f * kick;
        speed *= .76f + .68f * kick * kick;
    }
    speed *= sp->cruise_factor;

    // Subtle circadian rest slowdown at night (diurnal species rest calmer; bottom feeders stay active!)
    const ShoalWaterOptics *opt = shoal_optics_preset(s->scene);
    if (night && !bottom)
        speed *= 0.68f;

    bool feeding = shoal_feeding_approach(s, i, dt, has_food, &dx, &dy, &dz, &speed);
    // A target above or below the fish calls for lift, with little forward thrust.
    float horizontal = sqrtf(dx * dx + dz * dz);
    float arrival_radius = 26.f + f->speed * .55f;
    float approach = limit((horizontal - 5.f) / arrival_radius, 0.f, 1.f);
    bool can_hold = bottom || anemone_host || lured || f->state == SHOAL_FISH_GRAZE ||
                    f->state == SHOAL_FISH_BREATHE;
    f->holding = can_hold && !feeding && s->scare_age > 2.f &&
                 horizontal < (f->holding ? 52.f : 24.f);
    float inv = 1.f / fmaxf(1.f, sqrtf(dx * dx + dy * dy + dz * dz));
    dx *= inv;
    dy *= inv;
    dz *= inv;
    dx = dx * approach + forward_x * (1.f - approach);
    dz = dz * approach + forward_z * (1.f - approach);

    const ShoalNursery *nursery = &s->ecology.nurseries[s->scene];
    bool courting = nursery->stage == SHOAL_NEST_COURT &&
                    (nursery->parent[0] == i || nursery->parent[1] == i);

    // Organic Boids: gentle separation + cohesive same-species heading alignment for synchronized shoals
    if (!courting) {
        for (unsigned j = 0; j < s->count; ++j) {
            if (j == i)
                continue;
            const ShoalFish *n = &s->fish[j];
            bool same_species = n->species == f->species;
            float ax = f->x - n->x, ay = f->y - n->y, az = f->z - n->z;
            float d2 = ax * ax + ay * ay + az * az;
            float sep_r = same_species ? 58.f : 74.f;
            if (d2 < 24.f * 24.f)
                f->holding = false;
            if (d2 < sep_r * sep_r) {
                float force = (1.f - d2 / (sep_r * sep_r)) / fmaxf(3.f, sqrtf(d2));
                dx += 1.30f * ax * force;
                dy += 1.35f * ay * force;
                dz += 1.25f * az * force;
            } else if (sp->schooling && !bottom && same_species && d2 < 190.f * 190.f && !feeding) {
                // Coordinated same-species heading & depth ribbons
                dx += .36f * cosf(n->heading) - .0016f * ax;
                dy -= .0014f * ay;
                dz += .36f * sinf(n->heading) - .0016f * az;
            }
        }
    }

    // Playful interaction with air-stone bubble stream (fish occasionally curve around or ride it)
    if (s->diffuser_on && opt->diffuser_x > 0 && !bottom && !feeding) {
        float bx = f->x - (float)opt->diffuser_x;
        if (fabsf(bx) < 34.f && f->y < opt->diffuser_y && fabsf(f->z) < 42.f) {
            dy -= 0.25f;
        }
    }

    // Soft 3D hardscape obstacle avoidance matched to our 4 unified single-exposure glass aquariums!
    if (s->diorama_3d) {
        if (s->scene == 0) {
            // Unified ADA Driftwood arch: leave central arch window (x=450..660, y=225..420) wide open for swim-through!
            bool in_arch_window = (f->x > 450.f && f->x < 660.f && f->y > 225.f && f->y < 420.f);
            if (!in_arch_window && f->x > 250.f && f->x < 860.f && f->y > 140.f && f->y < 490.f && fabsf(f->z) < 34.f) {
                dz += (f->z >= 0.f ? 0.85f : -0.85f);
            }
        } else if (!courting && s->scene == 1) {
            // Unified ADA Iwagumi: three Seiryu Dragon Stones (Oyaishi left, Fukuishi center, Soeishi right)
            if (f->x > 165.f && f->x < 425.f && f->y > 125.f && fabsf(f->z) < 40.f)
                dz += f->z < 0.f ? -0.95f : 0.95f;
            if (f->x > 435.f && f->x < 635.f && f->y > 245.f && fabsf(f->z) < 36.f)
                dz += f->z < 0.f ? -0.80f : 0.80f;
        } else if (!courting && s->scene == 2) {
            // Unified Amazon Blackwater: weave organically between descending spiderwood roots (right) & mossy cave (left)
            if (f->x > 555.f && f->x < 920.f && f->y < 480.f && fabsf(f->z) < 26.f)
                dz += f->z < 0.f ? -0.60f : 0.60f;
            if (f->x > 95.f && f->x < 410.f && f->y > 350.f && fabsf(f->z) < 35.f)
                dz += 0.85f;
        } else if (!courting && s->scene == 3) {
            // Unified Rimless Coral Reef: twin branching Acropora live-rock islands framing wide sapphire lagoon
            if (f->x < 390.f && f->y > 160.f && fabsf(f->z) < 46.f)
                dz += f->z < 0.f ? -0.90f : 0.90f;
            if (f->x > 610.f && f->y > 145.f && fabsf(f->z) < 46.f)
                dz += f->z < 0.f ? -0.90f : 0.90f;
        }
    } else {
        float root_y = 277.f + (f->x - 575.f) * .34f;
        if (s->scene == 0 && f->x > 420 && f->x < 870 && fabsf(f->y - root_y) < 48 &&
            fabsf(f->z) < 48) {
            dz += (f->z >= 0 ? 1 : -1) * .9f;
            dy -= .38f;
        }
        if (!courting && s->scene == 1 && f->x < 615 && f->y > 143 && fabsf(f->z) < 46)
            dz += f->z < 0 ? -.95f : .95f;
        if (!courting && s->scene == 2 && f->x > 125 && f->x < 505 && f->y > 252 && fabsf(f->z) < 35)
            dz += .8f;
        if (!courting && s->scene == 3) {
            if (f->x < 290 && f->y > 235 && fabsf(f->z) < 55)
                dz += f->z < 0 ? -0.9f : 0.9f;
            if (f->x > 730 && f->y > 255 && fabsf(f->z) < 55)
                dz += f->z < 0 ? -0.9f : 0.9f;
        }
    }

    if (f->state == SHOAL_FISH_GRAZE && distance < 34.f && !feeding && !lured) {
        speed *= .3f;
        float previous = f->graze_timer;
        f->graze_timer += dt;
        if ((previous < .45f && f->graze_timer >= .45f) ||
            (previous < 1.15f && f->graze_timer >= 1.15f)) {
            f->gape = .68f;
            if (random_unit(s) < .45f)
                shoal_emit_bubble(s, f->x + forward_x * 14.f, f->y - 2.f, f->z, 1.3f, 1);
        }
        if (f->graze_timer >= 1.45f)
            f->next_goal = t;
    }

    if (bottom && s->ecology.sifts && s->ecology.sand_fish == i &&
        s->ecology.sand_age < .8f && !feeding) {
        float dip = sinf(s->ecology.sand_age * (PI_F / .8f));
        dy += .65f * dip;
        speed *= 1.f - .65f * dip;
    }
    // Predator bait-ball reaction: when Bull Shark (River) or Stingray (Reef) enters,
    // small schooling fish tighten formation and bank smoothly clear of the predator!
    if (s->fauna.shark_age >= 0.f && !bottom && !feeding) {
        const ShoalFaunaPose *pred = &s->fauna.objects[SHOAL_FAUNA_SHARK];
        if (pred->w > 0) {
            float px = pred->x + pred->w * 0.5f;
            float py = pred->y + pred->h * 0.5f;
            float ex = f->x - px, ey = f->y - py;
            float dist = sqrtf(ex * ex + ey * ey);
            if (dist < 220.f) {
                f->holding = false;
                float evade = 1.f - dist / 220.f;
                dx += (ex / fmaxf(12.f, dist)) * evade * 2.2f;
                dy += (ey / fmaxf(12.f, dist)) * evade * 1.6f;
                dz += (f->z >= 0 ? 0.8f : -0.8f) * evade;
                speed *= 1.f + 0.55f * evade;
            }
        }
    }

    if (s->scare_age < 1.7f) {
        float ax = f->x - s->scare_x, ay = f->y - s->scare_y;
        float dist = sqrtf(ax * ax + ay * ay);
        float force = limit(1 - dist / 320, 0, 1) * limit(1 - s->scare_age / 1.7f, 0, 1);
        dx += ax / fmaxf(1, dist) * force * 4;
        dy += ay / fmaxf(1, dist) * force * 2.8f;
        dz += (f->z > 0 ? 1 : -1) * force;
        speed += 100 * force;
    }

    // Wide predictive wall cushions produce graceful, unhurried arcs instead of sharp wall bounces!
    float wall_l = s->diorama_3d ? 115.f : 92.f;
    float wall_r = s->diorama_3d ? 909.f : 932.f;
    dx += limit((wall_l - f->x) / 95.f, 0, 1.8f) - limit((f->x - wall_r) / 95.f, 0, 1.8f);
    // Full front-to-back 3D Z traversal (-142..+138) for dramatic 2.3x pinhole depth zoom & 4-tier occlusion!
    dz += limit((-142.f - f->z) / 42.f, 0, 1.8f) - limit((f->z - 138.f) / 42.f, 0, 1.8f);

    float turn = 0.f;
    if (!f->holding && dx * dx + dz * dz > .025f)
        turn = angle_error(atan2f(dz, dx), f->heading);
    // Weighted hydrodynamic yaw rate: regal centerpiece arcs, crisp agile schooling turns!
    float yaw_speed = bottom ? 1.05f : (s->scare_age < 1.2f ? 3.0f : (centerpiece ? 1.15f : 1.65f));
    float target_yaw = limit(turn * 2.4f, -yaw_speed, yaw_speed);
    f->turn_rate += (target_yaw - f->turn_rate) * fminf(1.f, 4.2f * dt);
    f->heading += f->turn_rate * dt;
    if (f->heading > PI_F)
        f->heading -= TAU_F;
    if (f->heading < -PI_F)
        f->heading += TAU_F;

    // Continuous organic spine curvature (C-bend during turns, smoothly damped)
    float target_bend = limit(f->turn_rate * 0.52f * sp->body_flex, -1.0f, 1.0f);
    f->bend += (target_bend - f->bend) * fminf(1.f, 5.5f * dt);

    // Smooth vertical lift and body pitch angle (damped cleanly to eliminate bobbing jitter)
    f->lift += (limit(dy, -.68f, .68f) - f->lift) * fminf(1.f, dt * 2.1f);
    float target_pitch = limit(f->lift * 0.48f, -0.42f, 0.42f);
    f->pitch += (target_pitch - f->pitch) * fminf(1.f, dt * 3.2f);

    float vertical_pace = speed;
    if (f->holding)
        speed = 0.f;
    else if (!feeding && s->scare_age > 1.7f && s->fauna.shark_age < 0.f)
        speed *= .08f + .92f * approach;
    float prev_speed = f->speed;
    // Naturally decelerate into tight turns, then power out smoothly
    speed *= 1.f - .38f * fminf(1.f, fabsf(turn));
    f->speed += (speed - f->speed) * fminf(1.f, dt * 1.85f);

    // Synchronize caudal stroke effort & phase with actual forward propulsion + turning work
    if (feeding || s->scare_age < 1.2f) thrust = 1.f;
    float accel = fmaxf(0.f, (f->speed - prev_speed) / fmaxf(0.005f, dt));
    float target_effort = limit(.22f + thrust * (.10f + f->speed * .015f + accel * .014f)
                                + fabsf(f->turn_rate) * .32f, .22f, 2.f);
    f->effort += (target_effort - f->effort) * fminf(1.f, dt * 4.2f);

    float flex_tempo = 0.72f + 0.36f * sp->body_flex;
    f->phase = fmodf(f->phase + dt * thrust * flex_tempo * (1.55f + f->speed * .125f + f->effort * 1.15f), TAU_F);
    // Hydrodynamic tail-beat surge: subtle +7% forward impulse locked to caudal downstrokes!
    float surge = 1.f + 0.07f * sinf(f->phase * 2.f) * fminf(1.f, f->effort);
    float move_speed = f->speed * surge;
    float facing = cosf(f->heading);
    float vx = facing * move_speed;

    // Subtle ambient water current gently nudges midwater fish; keep strictly inside glass tank walls!
    float cur_push = bottom ? 0.f : s->life.current_speed * .14f;
    float min_x = s->diorama_3d ? 68.f : 42.f;
    float max_x = s->diorama_3d ? 956.f : 982.f;
    float min_y = s->diorama_3d ? 54.f : 38.f;
    // Couple vertical cruising directly to forward speed (eliminates "elevator drifting"!),
    // while keeping vertical ascent responsive for breathing/grazing/lure/feeding.
    float vy_pace = (f->state == SHOAL_FISH_CRUISE && !feeding)
                        ? (move_speed * 0.88f + 5.f)
                        : vertical_pace;
    // Lifelike swim-bladder hover micro-bob when hovering/cruising slowly
    float hover_bob = (!bottom && f->speed < 26.f)
                          ? sinf((float)t * 2.0f + f->temperament * 6.28f + (float)i) * (1.6f * (1.f - f->speed * (1.f / 26.f)))
                          : 0.f;
    f->x = limit(f->x + (vx + cur_push) * dt, min_x, max_x);
    f->y = limit(f->y + (f->lift * vy_pace + hover_bob) * dt, min_y,
                 shoal_substrate_height(s->scene, f->x, f->z) - f->size * 8);
    f->z = limit(f->z + sinf(f->heading) * move_speed * dt, -152, 152);
    // Natural surface wake ripple when an upper-tank fish brushes near the water meniscus
    if (!bottom && f->y < 58.f && s->ripple_age > 3.2f && f->speed > 18.f) {
        s->ripple_x = limit(f->x + facing * 18.f, 40.f, SHOAL_WIDTH - 40.f);
        s->ripple_y = 32.f;
        s->ripple_age = 0.25f;
    }

    if (lured && !feeding) {
        f->resume_state = f->state;
        f->state = SHOAL_FISH_LURE;
    }
    float screen_y = f->y + .12f * f->z;
    shoal_life_brush(&s->life, f->x, screen_y, f->z, vx, dt);
    if (bottom)
        shoal_ecology_sift(s, f, f->x + 29 * f->size * facing, screen_y);

    // Plecos & glass grazers clean any algae spot they pass over
    if (glass_grazer && s->algae_enabled) {
        for (int k = 0; k < SHOAL_ALGAE_SPOTS; ++k) {
            ShoalAlgae *al = &s->ecology.algae[k];
            if (al->density == 0)
                continue;
            float adx = f->x - al->x, ady = screen_y - al->y;
            if (adx * adx + ady * ady < 42.f * 42.f) {
                int dec = (int)(110.f * dt) + 1;
                if (al->density <= dec) {
                    al->density = 0;
                    s->ecology.algae_cleaned++;
                } else {
                    al->density = (uint8_t)(al->density - dec);
                }
            }
        }
    }
}

void shoal_step(Shoal *s, float dt)
{
    if (!(dt > 0 && dt <= .1f))
        return;
    s->time += dt;
    // Advance circadian clock smoothly when in AUTO mode (~4 min full day-night cycle)
    if (s->light_mode == SHOAL_LIGHT_AUTO) {
        s->day_phase = fmodf(s->day_phase + dt * (1.0f / 240.0f), 1.0f);
    }
    // Smooth spring-damped 3D parallax camera (locks still at target for max-FPS dirty-rect caching!)
    if (s->parallax_auto) {
        s->cam_target_x = 0.85f * sinf((float)s->time * 0.45f);
        s->cam_target_y = 0.25f * sinf((float)s->time * 0.30f);
    }
    float dcx = s->cam_target_x - s->cam_x;
    float dcy = s->cam_target_y - s->cam_y;
    if (fabsf(dcx) < 0.0008f) s->cam_x = s->cam_target_x;
    else s->cam_x += dcx * fminf(1.0f, 5.5f * dt);
    if (fabsf(dcy) < 0.0008f) s->cam_y = s->cam_target_y;
    else s->cam_y += dcy * fminf(1.0f, 5.5f * dt);
    shoal_water_step_current(s, dt);
    step_bubbles(s, dt);
    shoal_fauna_step(&s->fauna, dt, s->scene);
    shoal_ecology_step(s, dt);
    s->scare_age = fminf(10, s->scare_age + dt);
    if (s->mode == 2 && s->challenge_meals < 8)
        s->challenge_left = fmaxf(0, s->challenge_left - dt);
    s->ripple_age = fminf(10, s->ripple_age + dt);
    if (s->time > s->next_school_goal) {
        s->school_x = s->school_x > 512 ? 160 + random_unit(s) * 200 : 660 + random_unit(s) * 205;
        s->school_y = 138 + random_unit(s) * 180;
        s->school_z = (random_unit(s) - .5f) * 255.f;
        s->next_school_goal = s->time + 7 + random_unit(s) * 6;
    }
    for (int sp = 0; sp < s->species_count && sp < SHOAL_MAX_SPECIES; ++sp) {
        if (s->time > s->group_next_goal[sp]) {
            s->group_x[sp] = s->group_x[sp] > 512.f ? 140.f + random_unit(s) * 250.f
                                                    : 610.f + random_unit(s) * 250.f;
            s->group_y[sp] = preferred_y_for_species(s, sp);
            s->group_z[sp] = (random_unit(s) - .5f) * 255.f;
            s->group_next_goal[sp] = s->time + 6.0 + random_unit(s) * 7.0;
        }
    }
    bool has_food = shoal_feeding_step(s, dt);
    ShoalLightingState light = shoal_optics_lighting(shoal_optics_preset(s->scene),
                                                  s->light_mode, s->day_phase);
    for (unsigned i = 0; i < s->count; ++i)
        move_fish(s, i, dt, has_food, light.night_factor > 120);
}
