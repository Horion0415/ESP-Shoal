// SPDX-License-Identifier: Apache-2.0
#include "../main/shoal_wide_view.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "%d: %s\n", __LINE__, #expr); exit(1); } } while (0)

static uint16_t pixel(int x, int y)
{
    return (uint16_t)(x * 179 + y * 281);
}

static uint16_t landscape[SHOAL_WIDTH * SHOAL_HEIGHT];

static void check_tile(ShoalRect r)
{
    int stride = r.w + 3;
    uint16_t *buf = calloc((size_t)stride * (r.h + 1), sizeof(*buf));
    CHECK(buf);
    shoal_wide_draw(landscape, buf, stride, r);
    for (int row = 0; row <= r.h; ++row) {
        for (int col = 0; col < stride; ++col) {
            uint16_t expected = row < r.h && col < r.w ?
                pixel((r.y + row) * SHOAL_WIDTH / SHOAL_WIDE_WIDTH,
                      (SHOAL_WIDE_HEIGHT - 1 - (r.x + col)) * SHOAL_HEIGHT / SHOAL_WIDE_HEIGHT) : 0;
            CHECK(buf[row * stride + col] == expected);
        }
    }
    free(buf);
}

int main(void)
{
    for (int y = 0; y < SHOAL_HEIGHT; ++y)
        for (int x = 0; x < SHOAL_WIDTH; ++x)
            landscape[y * SHOAL_WIDTH + x] = pixel(x, y);
    for (int i = 0; i < 5; ++i)
        for (int j = 0; j < 5; ++j)
            for (int w = 1; w <= 12; ++w)
                check_tile((ShoalRect){i, j, w, 11});
    check_tile((ShoalRect){0, 0, SHOAL_WIDE_HEIGHT, SHOAL_WIDE_WIDTH});
    check_tile((ShoalRect){744, 1272, 6, 8});

    for (int sx = 0; sx < SHOAL_WIDTH; ++sx) {
        int sy = sx % SHOAL_HEIGHT;
        ShoalRect r = shoal_wide_dirty((ShoalRect){sx, sy, 1, 1});
        for (int y = r.y - 1; y <= r.y + r.h; ++y) {
            for (int x = r.x - 1; x <= r.x + r.w; ++x) {
                int32_t wx = x + SHOAL_WIDE_TOP, wy = y;
                bool valid = shoal_wide_pointer(&wx, &wy);
                CHECK((valid && wx == sx && wy == sy) ==
                      (x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h));
            }
        }
    }
    return 0;
}
