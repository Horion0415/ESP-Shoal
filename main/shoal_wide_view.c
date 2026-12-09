// SPDX-License-Identifier: Apache-2.0
#include "shoal_wide_view.h"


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
    int end_y = canvas_edge(world.y + world.h);
    return (ShoalRect){SHOAL_WIDE_HEIGHT - end_y, x, end_y - y, canvas_edge(world.x + world.w) - x};
}

bool shoal_wide_pointer(int32_t *x, int32_t *y)
{
    int px = *y, py = SHOAL_WIDE_HEIGHT + SHOAL_WIDE_TOP - 1 - *x;
    bool inside = px >= 0 && px < SHOAL_WIDE_WIDTH && py >= 0 && py < SHOAL_WIDE_HEIGHT;
    px = px < 0 ? 0 : (px >= SHOAL_WIDE_WIDTH ? SHOAL_WIDE_WIDTH - 1 : px);
    py = py < 0 ? 0 : (py >= SHOAL_WIDE_HEIGHT ? SHOAL_WIDE_HEIGHT - 1 : py);
    *x = source_pixel(px);
    *y = source_pixel(py);
    return inside;
}

// Transpose five output rows together so each group reads four adjacent world pixels.
void shoal_wide_draw(const uint16_t *landscape, uint16_t *out, int stride, ShoalRect tile)
{
    int row = 0;
    while (row < tile.h) {
        int y = tile.y + row;
        int sx = source_pixel(y);
        int rows = (y % 5 == 0 && tile.h - row >= 5) ? 5 : 1;
        uint16_t *dst = out + row * stride;
        for (int col = 0; col < tile.w; ++col) {
            int sy = source_pixel(SHOAL_WIDE_HEIGHT - 1 - (tile.x + col));
            const uint16_t *src = landscape + sy * SHOAL_WIDTH + sx;
            dst[col] = src[0];
            if (rows == 5) {
                dst[stride + col] = src[0];
                dst[2 * stride + col] = src[1];
                dst[3 * stride + col] = src[2];
                dst[4 * stride + col] = src[3];
            }
        }
        row += rows;
    }
}
