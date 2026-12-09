// SPDX-License-Identifier: Apache-2.0
#include "shoal_wide_view.h"
#include <string.h>

_Static_assert(SHOAL_WIDTH * 5 == SHOAL_WIDE_WIDTH * 4 &&
               SHOAL_HEIGHT * 5 == SHOAL_WIDE_HEIGHT * 4, "Expected a 5:4 canvas scale");

static int source_pixel(int p)
{
    return p * 4 / 5;
}

static int canvas_edge(int p)
{
    return (p * 5 + 3) / 4;
}

ShoalRect shoal_wide_dirty(ShoalRect world)
{
    int x = canvas_edge(world.x), y = canvas_edge(world.y);
    return (ShoalRect){x, y, canvas_edge(world.x + world.w) - x,
                            canvas_edge(world.y + world.h) - y};
}

bool shoal_wide_pointer(int32_t *x, int32_t *y)
{
    int px = *x, py = *y - SHOAL_WIDE_TOP;
    bool inside = px >= 0 && px < SHOAL_WIDE_WIDTH && py >= 0 && py < SHOAL_WIDE_HEIGHT;
    px = px < 0 ? 0 : (px >= SHOAL_WIDE_WIDTH ? SHOAL_WIDE_WIDTH - 1 : px);
    py = py < 0 ? 0 : (py >= SHOAL_WIDE_HEIGHT ? SHOAL_WIDE_HEIGHT - 1 : py);
    *x = source_pixel(px);
    *y = source_pixel(py);
    return inside;
}

static void expand_row(uint16_t *dst, const uint16_t *src, int x, int w, int sx)
{
    // Work backwards: the first output rows can overlap the source tile.
    int end = x + w;
    while (end > x && end % 5) {
        --end;
        dst[end - x] = src[source_pixel(end) - sx];
    }
    while (end - x >= 5) {
        end -= 5;
        int i = end - x, j = source_pixel(end) - sx;
        dst[i + 4] = src[j + 3];
        dst[i + 3] = src[j + 2];
        dst[i + 2] = src[j + 1];
        dst[i + 1] = src[j];
        dst[i] = src[j];
    }
    while (end > x) {
        --end;
        dst[end - x] = src[source_pixel(end) - sx];
    }
}

void shoal_wide_draw(const Shoal *world, const ShoalAssets *assets, uint16_t *out, int stride,
                     ShoalRect tile)
{
    const int sx = source_pixel(tile.x), sy = source_pixel(tile.y);
    int sw = source_pixel(tile.x + tile.w - 1) - sx + 1;
    int sh = source_pixel(tile.y + tile.h - 1) - sy + 1;
    shoal_render(world, assets, out, stride, sx, sy, sw, sh);
    int previous = -1;
    for (int row = tile.h - 1; row >= 0; --row) {
        int source = source_pixel(tile.y + row) - sy;
        uint16_t *dest = out + row * stride;
        if (source == previous)
            memcpy(dest, dest + stride, tile.w * sizeof(*dest));
        else
            expand_row(dest, out + source * stride, tile.x, tile.w, sx);
        previous = source;
    }
}
