// SPDX-License-Identifier: Apache-2.0
/*
 * The MM21 conversion (src/c2/mtkoss_detile.c) against a per-sample model of
 * the layout, for picture sizes that end in partial tiles and for planar and
 * semi-planar destinations.  Prints one line per case and "detile ok" at the
 * end; exit status 1 on any difference.
 */
#include "mtkoss_detile.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static size_t luma_off(uint32_t pitch, uint32_t x, uint32_t y)
{
    return (size_t)(y / 32) * pitch * 32 + (x / 16) * 512 + (y % 32) * 16 + x % 16;
}

static size_t chroma_off(uint32_t pitch, uint32_t x, uint32_t y)
{
    return (size_t)(y / 16) * pitch * 16 + (x / 16) * 256 + (y % 16) * 16 + x % 16;
}

static int one(uint32_t w, uint32_t h, int mode)
{
    uint32_t pitch = (w + 15) / 16 * 16, rows = (h + 31) / 32 * 32;
    uint32_t cw = (w + 1) / 2, ch = (h + 1) / 2, x, y;
    size_t ystride = pitch + 32, cstride = (mode ? cw * 2 : cw) + 16;
    uint8_t *src = malloc(mtkoss_mm21_size(pitch, rows));
    uint8_t *yp = malloc(ystride * h), *up = malloc(cstride * ch), *vp = malloc(cstride * ch);
    uint8_t *u = up, *v = vp;
    size_t step = 1;
    int bad = 0;

    for (x = 0; x < mtkoss_mm21_size(pitch, rows); x++)
        src[x] = (uint8_t)(x * 7 + x / 251);
    memset(yp, 0xee, ystride * h);
    memset(up, 0xee, cstride * ch);
    memset(vp, 0xee, cstride * ch);
    if (mode == 1) { /* NV12 */
        v = up + 1;
        step = 2;
    } else if (mode == 2) { /* NV21 */
        v = up;
        u = up + 1;
        step = 2;
    }
    if (mtkoss_mm21_to_planar(src, pitch, rows, w, h, yp, ystride, u, v, cstride, step) != 0) {
        printf("%ux%u mode %d: refused\n", w, h, mode);
        return 1;
    }
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++)
            bad += yp[y * ystride + x] != src[luma_off(pitch, x, y)];
        bad += yp[y * ystride + w] != 0xee; /* nothing written past the width */
    }
    for (y = 0; y < ch; y++)
        for (x = 0; x < cw; x++) {
            const uint8_t *c = src + (size_t)pitch * rows + chroma_off(pitch, 2 * x, y);
            bad += u[y * cstride + x * step] != c[0];
            bad += v[y * cstride + x * step] != c[1];
        }
    printf("%ux%u in %ux%u mode %d: %s\n", w, h, pitch, rows, mode, bad ? "DIFFERS" : "ok");
    free(src);
    free(yp);
    free(up);
    free(vp);
    return bad != 0;
}

int main(void)
{
    static const uint32_t sizes[][2] = {
        {16, 32}, {320, 240}, {240, 320}, {200, 120}, {176, 144}, {1920, 1080},
        {1280, 720}, {18, 2}, {33, 47}, {854, 480},
    };
    size_t i;
    int mode, bad = 0;

    for (i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++)
        for (mode = 0; mode < 3; mode++)
            bad |= one(sizes[i][0], sizes[i][1], mode);
    /* geometry the hardware cannot produce is refused */
    {
        uint8_t b[4096], d[4096];
        bad |= mtkoss_mm21_to_planar(b, 24, 32, 16, 16, d, 16, d, d, 8, 1) != -1;
        bad |= mtkoss_mm21_to_planar(b, 16, 48, 16, 16, d, 16, d, d, 8, 1) != -1;
        bad |= mtkoss_mm21_to_planar(b, 16, 32, 32, 16, d, 16, d, d, 8, 1) != -1;
    }
    printf(bad ? "detile FAILED\n" : "detile ok\n");
    return bad;
}
