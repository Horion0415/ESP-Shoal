// SPDX-License-Identifier: Apache-2.0
#include "shoal_footprints.h"
#include <math.h>
#include <string.h>

static int min(int a, int b) { return a < b ? a : b; }
static int max(int a, int b) { return a > b ? a : b; }

static ShoalRect bounds(ShoalFootprint v)
{
    int x = max(0, v.x), y = max(0, v.y);
    return (ShoalRect){(int16_t)x, (int16_t)y,
                       (int16_t)max(0, min(SHOAL_WIDTH, v.x + v.w) - x),
                       (int16_t)max(0, min(SHOAL_HEIGHT, v.y + v.h) - y)};
}

static ShoalRect combine(ShoalRect a, ShoalRect b)
{
    int x = min(a.x, b.x), y = min(a.y, b.y);
    return (ShoalRect){(int16_t)x, (int16_t)y,
                       (int16_t)(max(a.x + a.w, b.x + b.w) - x),
                       (int16_t)(max(a.y + a.h, b.y + b.h) - y)};
}

static void append(ShoalRect *out, unsigned *count, ShoalRect r)
{
    if (!r.w || !r.h)
        return;
    int best_cost = SHOAL_WIDTH * SHOAL_HEIGHT + 1;
    unsigned best = 0;
    for (unsigned i = 0; i < *count; ++i) {
        ShoalRect pair = combine(r, out[i]);
        int cost = pair.w * pair.h - out[i].w * out[i].h - r.w * r.h;
        if (cost < best_cost) {
            best_cost = cost;
            best = i;
        }
    }
    // Keep dirty regions tight like v1 so distant fish never merge into huge blank rects!
    if (*count && (best_cost <= 256 || *count == SHOAL_DAMAGE_MAX))
        out[best] = combine(r, out[best]);
    else
        out[(*count)++] = r;
}

unsigned shoal_damage_update(ShoalDamage *history, const Shoal *world, const ShoalAssets *assets,
                             ShoalRect out[SHOAL_DAMAGE_MAX])
{
    ShoalFootprint current[SHOAL_DAMAGE_OBJECTS] = {0};
    shoal_frame_footprints(world, assets, current);
    unsigned count = 0;
    bool global_redraw = !history->initialized ||
                         history->scene != world->scene ||
                         history->light_mode != (int)world->light_mode ||
                         history->debug_overlay != world->debug_overlay ||
                         history->hud_hidden != world->hud_hidden ||
                         fabsf(history->day_phase - world->day_phase) > 0.004f ||
                         history->cam_x != world->cam_x ||
                         history->cam_y != world->cam_y ||
                         world->debug_overlay != 0;

    if (global_redraw) {
        out[count++] = (ShoalRect){0, 0, SHOAL_WIDTH, SHOAL_HEIGHT};
    } else {
        bool advanced = history->time != world->time;
        for (unsigned i = 0; i < SHOAL_DAMAGE_OBJECTS; ++i) {
            ShoalFootprint old = history->previous[i], now = current[i];
            bool fish = i < SHOAL_MAX_FISH;
            bool shadow = i >= SHOAL_SHADOW_SLOT && i < SHOAL_FOOD_SLOT;
            bool reflect = i >= SHOAL_REFLECT_SLOT;
            bool animated = fish || i == SHOAL_RIPPLE_SLOT;
            bool can_change_in_place = (advanced && animated) || ((fish || shadow || reflect) && history->stock != world->stock);
            if (!can_change_in_place && old.x == now.x && old.y == now.y && old.w == now.w && old.h == now.h &&
                old.pose == now.pose)
                continue;
            append(out, &count, bounds(old));
            append(out, &count, bounds(now));
        }
        // Top-right v2 HUD pills invalidate when food_kind changes
        if ((assets->has_v2_pack || world->food_kind != SHOAL_FOOD_PELLET ||
             world->light_mode != SHOAL_LIGHT_DAY) &&
            history->food_kind != world->food_kind) {
            append(out, &count, (ShoalRect){760, 8, 200, 37});
        }
    }
    memcpy(history->previous, current, sizeof(current));
    history->initialized = true;
    history->scene = world->scene;
    history->stock = world->stock;
    history->light_mode = (int)world->light_mode;
    history->day_phase = world->day_phase;
    history->food_kind = world->food_kind;
    history->debug_overlay = world->debug_overlay;
    history->hud_hidden = world->hud_hidden;
    history->cam_x = world->cam_x;
    history->cam_y = world->cam_y;
    history->time = world->time;
    return count;
}
