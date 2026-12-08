// SPDX-License-Identifier: Apache-2.0
#include "../components/shoal_core/shoal_catalog.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "line %d: %s\n", __LINE__, #c); exit(1); } } while (0)

static ShoalFish *isolated(Shoal *world, int species)
{
    shoal_init(world, 0x53484f41u, NULL);
    world->scene_count = 4;
    world->count = 1;
    world->current_scale = 0.f;
    world->diffuser_on = false;
    ShoalFish *f = &world->fish[0];
    f->species = species;
    f->x = f->goal_x = 480.f;
    f->y = f->goal_y = 210.f;
    f->z = f->goal_z = 70.f;
    f->speed = 12.f;
    f->heading = 0.f;
    return f;
}

static void check_grazing(void)
{
    Shoal world;
    ShoalFish *f = isolated(&world, DISCUS);
    f->state = SHOAL_FISH_GRAZE;
    f->next_goal = 10.;
    bool pecked = false;
    for (int i = 0; i < 180; ++i) {
        shoal_step(&world, 1.f / 60.f);
        if (f->gape > .5f) pecked = true;
    }
    CHECK(pecked && f->state == SHOAL_FISH_CRUISE);
    CHECK(fabsf(f->goal_x - f->x) > 40.f);

    // An unreachable feeding surface must also release its visitor.
    f->state = SHOAL_FISH_GRAZE;
    f->goal_x = 120.f;
    f->next_goal = world.time + .1;
    for (int i = 0; i < 12; ++i) shoal_step(&world, 1.f / 60.f);
    CHECK(f->state == SHOAL_FISH_CRUISE);
}

static void check_ascent(void)
{
    Shoal world;
    ShoalFish *f = isolated(&world, BRONZE_CORY);
    f->state = SHOAL_FISH_BREATHE;
    f->goal_y = 42.f;
    f->breath_timer = 0.f;
    f->next_goal = 15.;
    float swept = 0.f;
    for (int i = 0; i < 600 && f->state == SHOAL_FISH_BREATHE; ++i) {
        shoal_step(&world, 1.f / 60.f);
        swept += fabsf(f->turn_rate) / 60.f;
    }
    CHECK(f->y < 57.f && f->state == SHOAL_FISH_CRUISE);
    CHECK(swept < 1.f && fabsf(f->x - 480.f) < 20.f);
}

static void check_lure(void)
{
    Shoal world;
    ShoalFish *f = isolated(&world, ANGELFISH);
    f->state = SHOAL_FISH_GRAZE;
    f->next_goal = 8.;
    shoal_pointer_lure(&world, 525, 240, true);
    shoal_step(&world, 1.f / 60.f);
    CHECK(f->state == SHOAL_FISH_LURE);
    shoal_pointer_lure(&world, 525, 240, false);
    shoal_step(&world, 1.f / 60.f);
    CHECK(f->state == SHOAL_FISH_GRAZE && f->goal_x == 480.f);
}

int main(void)
{
    check_grazing();
    check_ascent();
    check_lure();
    puts("Grazing, vertical ascent and lure recovery passed");
    return 0;
}
