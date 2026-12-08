// SPDX-License-Identifier: Apache-2.0
#include "shoal_catalog.h"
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

// Water-column particles have the same position in every clip of a frame.
static void update_motes(Shoal *s)
{
    for (int i = 0; i < SHOAL_MOTES; ++i) {
        float phase = i * 2.39996f;
        int px = (int)fmodf(47 * i + s->time * (1.7f + i % 3) + 5 * sinf(phase + s->time * .23f) +
                    SHOAL_WIDTH,
                    SHOAL_WIDTH);
        int py = (int)(75 + (i * 83) % 345 + 7 * sinf(phase + s->time * .14f));
        s->motes[i].x = px;
        s->motes[i].y = py;
    }
}

static int species_for(int stock, unsigned index, unsigned population)
{
    const ShoalStock *preset = &shoal_stocks[stock];
    return index + 1 == population ? preset->bottom : preset->members[index % preset->member_count];
}

void shoal_cycle_scene(Shoal *s) { s->scene = (s->scene + 1) % SHOAL_SCENES; }

void shoal_cycle_stock(Shoal *s)
{
    s->stock = (s->stock + 1) % SHOAL_STOCKS;
    for (unsigned i = 0; i < s->count; ++i) {
        ShoalFish *f = &s->fish[i];
        int species = species_for(s->stock, i, s->count);
        if (shoal_species[species].bottom != shoal_species[f->species].bottom)
            f->y = shoal_species[species].bottom ? 475 + 23 * random_unit(s)
                                                 : 156 + 90 * random_unit(s);
        f->species = species;
        f->size = shoal_species[species].bottom ? 1.10f
                  : species == HONEY            ? 1.14f
                                                : .71f + .19f * f->temperament;
        f->next_goal = 0;
    }
}

static void begin_challenge(Shoal *s)
{
    s->challenge_left = 45;
    s->challenge_meals = 0;
    memset(s->food, 0, sizeof(s->food));
}

void shoal_cycle_mode(Shoal *s)
{
    s->mode = (s->mode + 1) % 3;
    if (s->mode == 2)
        begin_challenge(s);
}

void shoal_startle(Shoal *s, int x, int y)
{
    s->scare_x = limit(x, 0, 1023);
    s->scare_y = limit(y, 0, 599);
    s->scare_age = 0;
    shoal_life_startle(&s->life, x, y);
    s->ripple_x = s->scare_x;
    s->ripple_y = s->scare_y;
    s->ripple_age = 0;
}

void shoal_tap(Shoal *s, int x, int y)
{
    if (y >= 8 && y <= 44 && x >= 12 && x <= 307) {
        if (x <= 105)
            shoal_cycle_scene(s);
        else if (x >= 112 && x <= 204)
            shoal_cycle_stock(s);
        else if (x >= 211)
            shoal_cycle_mode(s);
        return;
    }
    if (s->mode == 1)
        shoal_startle(s, x, y);
    else {
        if (s->mode == 2 && (s->challenge_left <= 0 || s->challenge_meals >= 8))
            begin_challenge(s);
        shoal_feed(s, x, y);
    }
}

void shoal_init(Shoal *s, uint32_t seed, const ShoalConfig *config)
{
    memset(s, 0, sizeof(*s));
    s->rng = seed ? seed : 1;
    shoal_life_init(&s->life, s->rng);
    update_motes(s);
    s->config = config ? *config : shoal_default_config;
    s->config.school_size = (int)limit(s->config.school_size, 1, SHOAL_MAX_FISH - 1);
    s->config.cruise_speed = limit(s->config.cruise_speed, 12, 100);
    s->count = (unsigned)s->config.school_size + 1;
    s->school_x = 790;
    s->school_y = 217;
    s->school_z = 68;
    s->next_school_goal = 7;
    s->ripple_age = s->scare_age = 10;
    for (unsigned i = 0; i < s->count; ++i) {
        ShoalFish *f = &s->fish[i];
        f->species = species_for(0, i, s->count);
        bool bottom = shoal_species[f->species].bottom;
        f->x = bottom ? 350 + 195 * random_unit(s) : 178 + random_unit(s) * 375;
        f->y = bottom ? 473 + 34 * random_unit(s) : 165 + random_unit(s) * 130;
        f->z = bottom ? 83 : -105 + random_unit(s) * 184;
        f->heading = bottom ? 2.9f : -.45f + random_unit(s) * .95f;
        f->phase = TAU_F * random_unit(s);
        f->size = bottom ? 1.12f : f->species == HONEY ? 1.14f : .66f + .24f * random_unit(s);
        f->temperament = random_unit(s);
        f->speed = 26 + 19 * random_unit(s);
        f->goal_x = f->x;
        f->goal_y = f->y;
        f->goal_z = f->z;
    }
}

void shoal_feed(Shoal *s, int x, int y)
{
    x = (int)limit(x, 30, SHOAL_WIDTH - 30);
    y = (int)limit(y, 18, SHOAL_HEIGHT - 34);
    s->ripple_x = x;
    s->ripple_y = y;
    s->ripple_age = 0;
    y = (int)limit(y, 18, 518);
    int spawned = 0;
    for (int i = 0; i < SHOAL_MAX_FOOD && spawned < 4; ++i) {
        if (s->food[i].active)
            continue;
        s->food[i] = (ShoalFood){.x = x + (random_unit(s) - .5f) * 22,
                                 .y = y - 4 - random_unit(s) * 12,
                                 .z = 5 + random_unit(s) * 30,
                                 .active = 1};
        ++spawned;
    }
}

static void eat(Shoal *world, ShoalFood *pellet)
{
    pellet->active = 0;
    ++world->meals;
    if (world->mode == 2 && world->challenge_left > 0 && world->challenge_meals < 8)
        ++world->challenge_meals;
}

static void move_fish(Shoal *s, unsigned i, float dt)
{
    ShoalFish *f = &s->fish[i];
    double t = s->time;
    bool bottom = shoal_species[f->species].bottom;
    if (t >= f->next_goal) {
        f->next_goal = t + 1.8f + 4 * random_unit(s);
        if (bottom) {
            f->goal_x = limit(f->x + (random_unit(s) - .5f) * 385, 235, 802);
            f->goal_y = 482 + random_unit(s) * 26;
            f->goal_z = 50 + random_unit(s) * 65;
        } else {
            f->goal_x = (random_unit(s) - .5f) * 134;
            f->goal_y = (random_unit(s) - .5f) * 108;
            f->goal_z = (random_unit(s) - .5f) * 96;
        }
    }
    float dx = (bottom ? f->goal_x : s->school_x + f->goal_x) - f->x;
    float dy = (bottom ? f->goal_y : s->school_y + f->goal_y) - f->y;
    float dz = (bottom ? f->goal_z : s->school_z + f->goal_z) - f->z;
    float distance = sqrtf(dx * dx + dy * dy + dz * dz);
    float speed = s->config.cruise_speed * (.79f + .31f * f->temperament);
    if (bottom)
        speed *= distance < 45 ? .12f : .52f;
    else
        speed *= .94f + .17f * sinf(.95f * t + 7 * f->temperament);

    speed *= shoal_species[f->species].cruise_factor;
    float best = bottom ? 205.f * 205.f : 420.f * 420.f;
    int food_index = -1;
    for (int j = 0; j < SHOAL_MAX_FOOD; ++j) {
        const ShoalFood *p = &s->food[j];
        if (!p->active || (bottom && p->y < 405))
            continue;
        float ax = p->x - f->x, ay = p->y - f->y, az = p->z - f->z;
        float d = ax * ax + ay * ay + az * az;
        if (d < best) {
            best = d;
            food_index = j;
        }
    }
    if (food_index >= 0) {
        ShoalFood *p = &s->food[food_index];
        dx = p->x - f->x;
        dy = p->y - f->y;
        dz = p->z - f->z;
        speed = best > 3200 ? speed * 1.85f : speed * .85f;
        // Eat at the mouth; the turn limit prevents a fish from snapping to a pellet.
        float mouth = f->size * 38;
        float mx = dx - mouth * cosf(f->heading), mz = dz - mouth * sinf(f->heading);
        if (mx * mx + mz * mz + dy * dy < 24 * 24 || best < 13 * 13) {
            eat(s, p);
        }
    }
    float inv = 1 / fmaxf(1, sqrtf(dx * dx + dy * dy + dz * dz));
    dx *= inv;
    dy *= inv;
    dz *= inv;
    if (shoal_species[f->species].schooling) {
        for (unsigned j = 0; j < s->count; ++j) {
            if (j == i || shoal_species[s->fish[j].species].bottom)
                continue;
            const ShoalFish *n = &s->fish[j];
            float ax = f->x - n->x, ay = f->y - n->y, az = f->z - n->z;
            float d2 = ax * ax + ay * ay + az * az;
            if (d2 < 80 * 80) {
                float force = (1 - d2 / (80 * 80)) / fmaxf(3, sqrtf(d2));
                dx += 1.65f * ax * force;
                dy += 1.7f * ay * force;
                dz += 1.4f * az * force;
            } else if (d2 < 165 * 165 && food_index < 0) {
                dx += .10f * cosf(n->heading);
                dz += .10f * sinf(n->heading);
            }
        }
    }
    // Sloping central root occupies a band in depth. Nearby fish steer around it.
    float root_y = 277.f + (f->x - 575.f) * .34f;
    if (s->scene == 0 && f->x > 420 && f->x < 870 && fabsf(f->y - root_y) < 48 &&
        fabsf(f->z) < 48) {
        dz += (f->z >= 0 ? 1 : -1) * .9f;
        dy -= .38f;
    }
    if (s->scene == 1 && f->x < 615 && f->y > 143 && fabsf(f->z) < 46)
        dz += f->z < 0 ? -.95f : .95f;
    if (s->scene == 2 && f->x > 125 && f->x < 505 && f->y > 252 && fabsf(f->z) < 35)
        dz += .8f;
    if (s->scare_age < 1.7f) {
        float ax = f->x - s->scare_x, ay = f->y - s->scare_y;
        float dist = sqrtf(ax * ax + ay * ay);
        float force = limit(1 - dist / 320, 0, 1) * limit(1 - s->scare_age / 1.7f, 0, 1);
        dx += ax / fmaxf(1, dist) * force * 4;
        dy += ay / fmaxf(1, dist) * force * 2.8f;
        dz += (f->z > 0 ? 1 : -1) * force;
        speed += 100 * force;
    }
    dx += limit((80 - f->x) / 48, 0, 2) - limit((f->x - 945) / 48, 0, 2);
    dz += limit((-100 - f->z) / 32, 0, 2) - limit((f->z - 100) / 32, 0, 2);
    float turn = angle_error(atan2f(dz, dx), f->heading);
    float turn_limit = (bottom ? 1.0f : 1.9f) * dt;
    f->heading += limit(turn, -turn_limit, turn_limit);
    if (f->heading > PI_F)
        f->heading -= TAU_F;
    if (f->heading < -PI_F)
        f->heading += TAU_F;
    f->lift += (limit(dy, -.75f, .75f) - f->lift) * fminf(1, dt * 2);
    speed *= 1 - .28f * fminf(1, fabsf(turn));
    f->speed += (speed - f->speed) * fminf(1, dt * 1.45f);
    f->phase = fmodf(f->phase + dt * (2.5f + f->speed * .17f), TAU_F);
    f->x = limit(f->x + cosf(f->heading) * f->speed * dt, 42, 982);
    f->y = limit(f->y + f->lift * f->speed * dt, 38, 518);
    f->z = limit(f->z + sinf(f->heading) * f->speed * dt, -152, 152);
}

void shoal_step(Shoal *s, float dt)
{
    if (!(dt > 0 && dt <= .1f))
        return;
    s->time += dt;
    update_motes(s);
    s->scare_age = fminf(10, s->scare_age + dt);
    if (s->mode == 2 && s->challenge_meals < 8)
        s->challenge_left = fmaxf(0, s->challenge_left - dt);
    s->ripple_age = fminf(10, s->ripple_age + dt);
    if (s->time > s->next_school_goal) {
        s->school_x = s->school_x > 512 ? 160 + random_unit(s) * 200 : 660 + random_unit(s) * 205;
        s->school_y = 138 + random_unit(s) * 180;
        s->school_z = (random_unit(s) - .5f) * 205;
        s->next_school_goal = s->time + 7 + random_unit(s) * 6;
    }
    const ShoalFood *lowest = NULL;
    for (int j = 0; j < SHOAL_MAX_FOOD; ++j) {
        ShoalFood *p = &s->food[j];
        if (!p->active)
            continue;
        p->age += dt;
        p->x += dt * (2.4f * sinf(p->age * 1.3f + j) + .8f);
        p->y = fminf(518, p->y + dt * (10.f + j % 4));
        if (p->age > 40)
            p->active = 0;
        else if (shoal_life_graze(&s->life, (int)p->x, (int)(p->y + .12f * p->z)))
            eat(s, p);
        else if (!lowest || p->y > lowest->y)
            lowest = p;
    }
    shoal_life_step(&s->life, dt, s->scene, lowest ? lowest->x : 0,
                    lowest ? lowest->y + .12f * lowest->z : 0, lowest != NULL);
    for (unsigned i = 0; i < s->count; ++i)
        move_fish(s, i, dt);
}
