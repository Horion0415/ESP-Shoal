// SPDX-License-Identifier: Apache-2.0
// SHAN visibility, signed water flow, pump transitions and rooted plant contact.
#include "shoal_pack.h"
#include "shoal_water.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "Failed %s at %d\n", #c, __LINE__); exit(1); } } while (0)

static int across_glass(int from, int to)
{
    int dx = to - from;
    if (dx > SHOAL_WIDTH / 2) dx -= SHOAL_WIDTH;
    if (dx < -SHOAL_WIDTH / 2) dx += SHOAL_WIDTH;
    return dx;
}

static void advance(Shoal *s, int frames)
{
    for (int i = 0; i < frames; ++i) shoal_step(s, 1.f / 60.f);
}

static float sample_drift(Shoal *s)
{
    int old[SHOAL_MOTES], dx = 0;
    for (int i = 0; i < SHOAL_MOTES; ++i) old[i] = s->motes[i].x;
    advance(s, 240);
    for (int i = 0; i < SHOAL_MOTES; ++i) dx += across_glass(old[i], s->motes[i].x);
    return dx / (4.f * SHOAL_MOTES);
}

static int visible_motes(const Shoal *s, const ShoalAssets *assets)
{
    Shoal empty = *s;
    int visible = 0;
    for (int i = 0; i < SHOAL_MOTES; ++i) empty.motes[i].x = -100;
    for (int i = 0; i < SHOAL_MOTES; ++i) {
        uint16_t a, b;
        int x = s->motes[i].x, y = s->motes[i].y;
        shoal_render(s, assets, &a, 1, x, y, 1, 1);
        shoal_render(&empty, assets, &b, 1, x, y, 1, 1);
        visible += a != b;
    }
    return visible;
}

static int compare_leaves(const Shoal *a, const Shoal *b, const ShoalAssets *assets, int x, int y, int h)
{
    enum { W = 128 };
    uint16_t aw[W * 64], bw[W * 64];
    CHECK(h <= 64);
    shoal_render(a, assets, aw, W, x - W/2, y, W, h);
    shoal_render(b, assets, bw, W, x - W/2, y, W, h);
    int changed = 0;
    for (int i = 0; i < W*h; ++i) changed += aw[i] != bw[i];
    return changed;
}

int main(void)
{
    ShoalPack pack;
    CHECK(shoal_pack_open(&pack, "assets/pack", NULL, NULL, false));
    float drift[4];
    int smallest_visible = SHOAL_MOTES;
    unsigned min_tip = 99999, max_root = 0;
    for (int scene = 0; scene < 4; ++scene) {
        Shoal w;
        shoal_init(&w, 12, &shoal_default_config);
        shoal_bind_assets(&w, &pack.assets);
        shoal_set_scene(&w, scene);
        CHECK(shoal_pack_select_scene(&pack, scene));
        shoal_bind_assets(&w, &pack.assets);
        CHECK(pack.assets.scenes[scene].anim.blob);
        advance(&w, 150);
        drift[scene] = sample_drift(&w);
        int visible = visible_motes(&w, &pack.assets);
        if (visible < smallest_visible) smallest_visible = visible;
        printf("scene %d: %.2f px/s, %d/16 motes visible on SHAN\n", scene, drift[scene], visible);
        if (scene == 3) continue;
        int x, y;
        shoal_life_root(scene, 2, &x, &y);
        Shoal quiet = w, touched = w;
        shoal_life_startle(&touched.life, x - 24, y - 110);
        for (int i = 0; i < 12; ++i) {
            shoal_life_step(&quiet.life, 1.f/60, scene, 0, 0, false);
            shoal_life_step(&touched.life, 1.f/60, scene, 0, 0, false);
        }
        // Hold benthic animals fixed to isolate the silhouette that the knock changed.
        memcpy(touched.life.shrimp, quiet.life.shrimp, sizeof(quiet.life.shrimp));
        int tip = compare_leaves(&quiet, &touched, &pack.assets, x, y-137, 64);
        int root = compare_leaves(&quiet, &touched, &pack.assets, x, y-4, 4);
        if ((unsigned)tip < min_tip) min_tip = (unsigned)tip;
        if ((unsigned)root > max_root) max_root = (unsigned)root;
        printf("scene %d: knock changed %d tip pixels and %d root pixels\n", scene, tip, root);
        float initial = quiet.life.brush[2];
        shoal_life_brush(&quiet.life, x, y-110, -90.f, 65.f, .05f);
        CHECK(quiet.life.brush[2] == initial);
        shoal_life_brush(&quiet.life, x, y-110, 85.f, 65.f, .05f);
#ifndef MEASURE_BASELINE
        CHECK(quiet.life.brush[2] > initial);
#endif
    }
    Shoal w;
    shoal_init(&w, 12, &shoal_default_config);
    int span_min = SHOAL_WIDTH, span_max = 0;
    for (int i=0; i<SHOAL_MOTES; ++i) {
        if (w.motes[i].x < span_min) span_min = w.motes[i].x;
        if (w.motes[i].x > span_max) span_max = w.motes[i].x;
    }
    CHECK(shoal_pack_select_scene(&pack, 0));
    ShoalHabitatSpec left = *pack.assets.scenes[0].spec;
    left.optics.current_vx = -14;
    pack.assets.scenes[0].spec = &left;
    shoal_bind_assets(&w, &pack.assets);
    advance(&w, 60*65);
    float reverse = sample_drift(&w);
    int old[SHOAL_MOTES], jump=0;
    for (int i=0; i<SHOAL_MOTES; ++i) old[i] = w.motes[i].x;
    w.current_scale = 2.5f;
    advance(&w, 6);
    for (int i=0; i<SHOAL_MOTES; ++i) {
        int distance = abs(across_glass(old[i], w.motes[i].x));
        if (jump < distance) jump = distance;
    }
    w.current_scale = 0.f;
    advance(&w, 240);
    float off = sample_drift(&w);
    printf("initial span %d px; reverse %.2f px/s; speed-change jump %d px/0.1s; pump-off %.2f px/s\n",
           span_max-span_min, reverse, jump, off);
#ifndef MEASURE_BASELINE
    CHECK(span_max-span_min > 880 && smallest_visible >= 10);
    CHECK(drift[1] > drift[2] + 2.f && reverse < -5.f && jump <= 4 && fabsf(off) < 1.f);
    CHECK(min_tip >= 50 && max_root == 0);
#endif
    shoal_pack_close(&pack);
    return 0;
}
