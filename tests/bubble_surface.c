// SPDX-License-Identifier: Apache-2.0
#include "shoal_pack.h"
#include "../components/shoal_core/shoal_footprints.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "Failed %s on line %d\n", #c, __LINE__); exit(1); } } while (0)

static void check_slots(void)
{
    Shoal w;
    shoal_init(&w, 12, &shoal_default_config);
    for (int i = 0; i < SHOAL_MAX_BUBBLES + 1; ++i)
        shoal_emit_bubble(&w, 100 + i, 450, 0, 2, 0);
    for (int i = 0; i < SHOAL_MAX_BUBBLES - 1; ++i)
        CHECK(w.bubbles[i].active && w.bubbles[i].x == 100 + i);
    CHECK(!w.bubbles[SHOAL_MAX_BUBBLES - 1].active);
    shoal_emit_bubble(&w, 430, 65, 0, 2, 2);
    CHECK(w.bubbles[SHOAL_MAX_BUBBLES - 1].x == 430);
    ShoalBubble prev[SHOAL_MAX_BUBBLES];
    memcpy(prev, w.bubbles, sizeof(prev));
    shoal_emit_bubble(&w, 470, 85, 0, 3, 2);
    CHECK(memcmp(prev, w.bubbles, sizeof(prev)) == 0);
}

static void check_visible_crest(Shoal *w, const ShoalAssets *assets, int scene)
{
    enum { X = 473, Y = 0, W = 79, H = 42 };
    uint16_t real[W*H], bare[W*H], tiled[W*H];
    int peak_pixels = 0, phases = 0, widest = 0;
    uint32_t last_pose = 0;
    w->diffuser_on = false;
    shoal_emit_bubble(w, 512, 26, 0, 3, 2);
    for (int frame = 0; frame < 60; ++frame) {
        shoal_step(w, 1.f/60);
        const ShoalBubble *b = &w->bubbles[0];
        if (!b->active || !b->surfaced) continue;
        ShoalFootprint objects[SHOAL_DAMAGE_OBJECTS] = {0};
        shoal_frame_footprints(w, assets, objects);
        ShoalFootprint box = objects[SHOAL_BUBBLE_SLOT];
        CHECK(box.x >= X && box.y >= Y && box.x+box.w <= X+W && box.y+box.h <= Y+H);
        CHECK(box.w <= 47 && box.h <= 11);
        if (box.w > widest) widest = box.w;
        if (box.pose != last_pose) ++phases;
        last_pose = box.pose;
        Shoal control = *w;
        control.bubbles[0].active = false;
        shoal_render(w, assets, real, W, X, Y, W, H);
        shoal_render(&control, assets, bare, W, X, Y, W, H);
        for (int y = 0; y < H; y += 7)
            shoal_render(w, assets, tiled + y*W, W, X, Y+y, W, 7);
        CHECK(memcmp(real, tiled, sizeof(real)) == 0);
        int changed = 0;
        for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
            if (real[y*W+x] == bare[y*W+x]) continue;
            ++changed;
            CHECK(X+x >= box.x && X+x < box.x+box.w && Y+y >= box.y && Y+y < box.y+box.h);
        }
        if (changed > peak_pixels) peak_pixels = changed;
    }
    CHECK(phases >= 12 && peak_pixels >= 14 && widest > 23);
    printf("scene %d: %d surface states, peak %d visible pixels, max width %d\n",
           scene, phases, peak_pixels, widest);
}

static void check_default_stream(Shoal *w, int scene)
{
    int popped = 0, cuts = 0;
    for (int frame = 0; frame < 60*45; ++frame) {
        ShoalBubble old[SHOAL_MAX_BUBBLES];
        memcpy(old, w->bubbles, sizeof(old));
        shoal_step(w, 1.f/60);
        for (int i = 0; i < SHOAL_MAX_BUBBLES; ++i) {
            const ShoalBubble *b = &w->bubbles[i];
            if (b->active && b->surfaced && !old[i].surfaced) ++popped;
            if (old[i].active && old[i].y > 30 && b->active && b->age < old[i].age) ++cuts;
        }
    }
    CHECK(popped >= 20 && cuts == 0);
    printf("scene %d: %d natural surface arrivals in 45 s, %d replaced underwater\n", scene, popped, cuts);
}

int main(void)
{
    check_slots();
    ShoalPack p;
    CHECK(shoal_pack_open(&p, "assets/pack", NULL, NULL, false));
    for (int scene = 0; scene < 4; ++scene) {
        Shoal w;
        shoal_init(&w, 0x53484f41, &shoal_default_config);
        shoal_bind_assets(&w, &p.assets);
        shoal_set_scene(&w, scene);
        CHECK(shoal_pack_select_scene(&p, scene));
        shoal_bind_assets(&w, &p.assets);
        CHECK(p.assets.scenes[scene].anim.blob);
        Shoal natural = w;
        check_visible_crest(&w, &p.assets, scene);
        check_default_stream(&natural, scene);
    }
    shoal_pack_close(&p);
    return 0;
}
