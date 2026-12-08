// SPDX-License-Identifier: Apache-2.0
#include "shoal_feeding.h"
#include "shoal_catalog.h"
#include "shoal_ecology.h"
#include <math.h>

static void eat(Shoal *world, ShoalFood *pellet)
{
    pellet->active = false;
    pellet->eater = 0;
    ++world->meals;
    if (world->mode == 2 && world->challenge_left > 0 && world->challenge_meals < 8)
        ++world->challenge_meals;
}

void shoal_feeding_release(Shoal *world)
{
    for (unsigned i = 0; i < world->count; ++i) {
        world->fish[i].gape = 0;
        world->fish[i].swallow_left = 0;
    }
    for (unsigned i = 0; i < SHOAL_MAX_FOOD; ++i)
        world->food[i].eater = 0;
}

bool shoal_feeding_step(Shoal *s, float dt)
{
    const ShoalFood *lowest = NULL;
    bool has_capture = false;
    const ShoalWaterOptics *opt = shoal_optics_preset(s->scene);
    float cur = opt->current_vx * 0.14f * (s->current_scale > 0.f ? s->current_scale : 1.f);

    for (int j = 0; j < SHOAL_MAX_FOOD; ++j) {
        ShoalFood *p = &s->food[j];
        if (!p->active)
            continue;
        if (p->eater) {
            has_capture = true;
            continue;
        }
        p->age += dt;
        float floor_y = shoal_substrate_height(s->scene, p->x, p->z);
        if (p->kind == SHOAL_FOOD_FLAKE) {
            // Surface flakes float near the top meniscus, drifting gently before slowly waterlogging
            p->x += dt * (3.2f * sinf(p->age * 1.1f + j * 1.7f) + 1.4f + cur);
            float sink = p->age < 8.f ? 1.1f : 4.2f;
            p->y = fminf(floor_y, p->y + dt * sink);
        } else if (p->kind == SHOAL_FOOD_WAFER) {
            // Heavy sinking algae wafers drop quickly straight to the substrate for bottom dwellers
            p->x += dt * (0.7f * sinf(p->age * 0.9f + j) + 0.3f * cur);
            p->y = fminf(floor_y, p->y + dt * 38.f);
        } else if (p->kind == SHOAL_FOOD_LIVE) {
            // Live brine shrimp dart erratically in short jerks!
            float dart = sinf(p->age * 7.5f + j * 2.3f);
            p->x += dt * (18.f * dart + cur);
            p->y = fminf(floor_y - 4.f, fmaxf(28.f, p->y + dt * (6.f + 14.f * cosf(p->age * 5.2f + j))));
        } else {
            // Classic slow-sinking community pellets
            p->x += dt * (2.4f * sinf(p->age * 1.3f + j) + .8f + 0.4f * cur);
            p->y = fminf(floor_y, p->y + dt * (10.f + j % 4));
        }
        if (p->x < 24.f) p->x = 24.f;
        if (p->x > SHOAL_WIDTH - 24.f) p->x = SHOAL_WIDTH - 24.f;

        if (p->age > 42.f)
            p->active = false;
        else if (shoal_life_graze(&s->life, (int)p->x, (int)(p->y + .12f * p->z)))
            eat(s, p);
        else if (!lowest || p->y > lowest->y)
            lowest = p;
    }
    shoal_life_step(&s->life, dt, s->scene, lowest ? lowest->x : 0,
                    lowest ? lowest->y + .12f * lowest->z : 0, lowest != NULL);
    return lowest != NULL || has_capture;
}

typedef struct {
    float x, y, z;
} Mouth;

static ShoalFood *choose_pellet(Shoal *w, unsigned index, Mouth mouth, float radius)
{
    const ShoalFish *f = &w->fish[index];
    const ShoalSpecies *sp = shoal_species_info(f->species);
    bool bottom = sp->bottom;
    float range2 = bottom ? 225.f * 225.f : 440.f * 440.f;
    float strike2 = radius * radius;
    ShoalFood *near_body = NULL, *near_lips = NULL;
    for (int j = 0; j < SHOAL_MAX_FOOD; ++j) {
        ShoalFood *p = &w->food[j];
        if (!p->active)
            continue;
        if (p->eater == index + 1)
            return p;
        if (p->eater)
            continue;
        // Bottom dwellers wait until food sinks near the lower zone (except wafers they rush immediately)
        if (bottom && p->kind != SHOAL_FOOD_WAFER && p->y < 405.f)
            continue;
        // Surface/midwater fish prefer flakes/live/pellets; ignore sunk wafers unless very close
        float pref_scale = (sp->preferred_food & (1u << p->kind)) ? 1.0f : 2.1f;
        float x = p->x - f->x, y = p->y - f->y, z = p->z - f->z;
        float d2 = (x * x + y * y + z * z) * pref_scale;
        if (d2 < range2) {
            range2 = d2;
            near_body = p;
        }
        if (x * x + y * y + z * z < 125.f * 125.f) {
            x = p->x - mouth.x;
            y = p->y - mouth.y;
            z = p->z - mouth.z;
            float md2 = x * x + y * y + z * z;
            if (md2 < strike2) {
                strike2 = md2;
                near_lips = p;
            }
        }
    }
    if (near_lips) {
        near_lips->eater = (uint8_t)(index + 1);
        return near_lips;
    }
    return near_body;
}

// A fish keeps its pellet through a single suction stroke.
bool shoal_feeding_approach(Shoal *w, unsigned index, float dt, bool has_food, float *dx, float *dy,
                            float *dz, float *speed)
{
    ShoalFish *f = &w->fish[index];
    if (f->swallow_left > 0 || !has_food) {
        f->swallow_left = fmaxf(0, f->swallow_left - dt);
        f->gape = fmaxf(0, f->gape - dt * 3.8f);
        return false;
    }

    float scale = f->size * (1.f + f->z * .0015f);
    ShoalLip lip = shoal_lip_for(f->species, SHOAL_SIDE_VIEW, NULL);
    float lip_x = (float)lip.x - SHOAL_ATLAS_W / 2.f;
    float reach = lip_x * scale;
    float facing = cosf(f->heading), depth = sinf(f->heading);
    Mouth mouth = {
        .x = f->x + reach * facing,
        .y = f->y + (lip.y - SHOAL_ATLAS_H / 2.f) * scale + f->lift * (lip_x / 5.f) * fabsf(facing),
        .z = f->z + reach * depth,
    };
    ShoalFood *pellet = choose_pellet(w, index, mouth, 11.f + 15.f * scale);
    if (!pellet) {
        f->gape = fmaxf(0, f->gape - 4.f * dt);
        return false;
    }
    *dx = pellet->x - f->x;
    *dy = pellet->y - mouth.y;
    *dz = pellet->z - f->z;
    float x = pellet->x - mouth.x, y = pellet->y - mouth.y, z = pellet->z - mouth.z;
    float gap2 = x * x + y * y + z * z;

    if (pellet->eater) {
        f->gape = fminf(1.f, f->gape + 7.5f * dt);
        float pull = fminf(1.f, dt * (5.f + 16.f * f->gape));
        pellet->x -= x * pull;
        pellet->y -= y * pull;
        pellet->z -= z * pull;
        *speed *= .55f;
        if (f->gape >= .98f && gap2 < 3.5f * 3.5f) {
            eat(w, pellet);
            shoal_ecology_feed(w, index);
            // Tiny mouth bubble on energetic strike!
            if (pellet->kind == SHOAL_FOOD_FLAKE || pellet->kind == SHOAL_FOOD_LIVE)
                shoal_emit_bubble(w, mouth.x, mouth.y - 2.f, mouth.z, 1.5f, 2);
            f->swallow_left = .29f;
        }
    } else {
        f->gape = fmaxf(0, f->gape - 4.f * dt);
        float distance2 = *dx * *dx + *dy * *dy + *dz * *dz;
        float burst = pellet->kind == SHOAL_FOOD_LIVE ? 2.15f : 1.85f;
        *speed *= distance2 > 3200 ? burst : .85f;
    }
    return true;
}
