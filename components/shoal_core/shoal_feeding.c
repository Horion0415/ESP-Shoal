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
    for (int j = 0; j < SHOAL_MAX_FOOD; ++j) {
        ShoalFood *p = &s->food[j];
        if (!p->active)
            continue;
        if (p->eater) {
            has_capture = true;
            continue;
        }
        p->age += dt;
        p->x += dt * (2.4f * sinf(p->age * 1.3f + j) + .8f);
        p->y = fminf(shoal_substrate_height(s->scene, p->x, p->z), p->y + dt * (10.f + j % 4));
        if (p->age > 40)
            p->active = 0;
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
    bool bottom = shoal_species[f->species].bottom;
    float range2 = bottom ? 205.f * 205.f : 420.f * 420.f;
    float strike2 = radius * radius;
    ShoalFood *near_body = NULL, *near_lips = NULL;
    for (int j = 0; j < SHOAL_MAX_FOOD; ++j) {
        ShoalFood *p = &w->food[j];
        if (!p->active)
            continue;
        if (p->eater == index + 1)
            return p;
        if (p->eater || (bottom && p->y < 405))
            continue;
        float x = p->x - f->x, y = p->y - f->y, z = p->z - f->z;
        float d2 = x * x + y * y + z * z;
        if (d2 < range2) {
            range2 = d2;
            near_body = p;
        }
        if (d2 < 120.f * 120.f) {
            x = p->x - mouth.x;
            y = p->y - mouth.y;
            z = p->z - mouth.z;
            d2 = x * x + y * y + z * z;
            if (d2 < strike2) {
                strike2 = d2;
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
    ShoalLip lip = shoal_lips[f->species][SHOAL_SIDE_VIEW - SHOAL_FIRST_LIP_VIEW];
    float lip_x = lip.x - SHOAL_ATLAS_W / 2;
    float reach = lip_x * scale;
    float facing = cosf(f->heading), depth = sinf(f->heading);
    Mouth mouth = {
        .x = f->x + reach * facing,
        .y = f->y + (lip.y - SHOAL_ATLAS_H / 2) * scale + f->lift * (lip_x / 5.f) * fabsf(facing),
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
        f->gape = fminf(1, f->gape + 7.5f * dt);
        float pull = fminf(1, dt * (5.f + 16.f * f->gape));
        pellet->x -= x * pull;
        pellet->y -= y * pull;
        pellet->z -= z * pull;
        *speed *= .55f;
        if (f->gape >= .98f && gap2 < 3.5f * 3.5f) {
            eat(w, pellet);
            shoal_ecology_feed(w, index);
            f->swallow_left = .29f;
        }
    } else {
        f->gape = fmaxf(0, f->gape - 4.f * dt);
        float distance2 = *dx * *dx + *dy * *dy + *dz * *dz;
        *speed *= distance2 > 3200 ? 1.85f : .85f;
    }
    return true;
}
