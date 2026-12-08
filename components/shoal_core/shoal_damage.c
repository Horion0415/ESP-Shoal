// SPDX-License-Identifier: Apache-2.0
#include "shoal_footprints.h"
#include <string.h>

static int min(int a, int b) { return a < b ? a : b; }
static int max(int a, int b) { return a > b ? a : b; }

static ShoalRect bounds(ShoalFootprint v)
{
    int x = max(0, v.x), y = max(0, v.y);
    return (ShoalRect){x, y, max(0, min(SHOAL_WIDTH, v.x + v.w) - x),
                            max(0, min(SHOAL_HEIGHT, v.y + v.h) - y)};
}

static ShoalRect combine(ShoalRect a, ShoalRect b)
{
    int x = min(a.x, b.x), y = min(a.y, b.y);
    return (ShoalRect){x, y, max(a.x + a.w, b.x + b.w) - x,
                            max(a.y + a.h, b.y + b.h) - y};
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
    // A short clean gap is cheaper than an extra presenter transaction.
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
    if (!history->initialized || history->scene != world->scene) {
        out[count++] = (ShoalRect){0, 0, SHOAL_WIDTH, SHOAL_HEIGHT};
    } else {
        bool advanced = history->time != world->time;
        for (unsigned i = 0; i < SHOAL_DAMAGE_OBJECTS; ++i) {
            ShoalFootprint old = history->previous[i], now = current[i];
            bool fish = i < SHOAL_MAX_FISH;
            bool animated = fish || i == SHOAL_CURRENT_SLOT || i == SHOAL_RIPPLE_SLOT;
            bool can_change_in_place = (advanced && animated) || (fish && history->stock != world->stock);
            if (!can_change_in_place && old.x == now.x && old.y == now.y && old.w == now.w && old.h == now.h &&
                old.pose == now.pose)
                continue;
            append(out, &count, bounds(old));
            append(out, &count, bounds(now));
        }
    }
    memcpy(history->previous, current, sizeof(current));
    history->initialized = true;
    history->scene = world->scene;
    history->stock = world->stock;
    history->time = world->time;
    return count;
}
