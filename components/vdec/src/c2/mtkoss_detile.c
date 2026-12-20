// SPDX-License-Identifier: Apache-2.0
/*
 * MM21 to planar YUV 4:2:0 (mtkoss_detile.h).
 *
 * The loops walk the destination row by row so the writes are sequential, which
 * matters for write-combined gralloc memory; the reads for one row touch one
 * 16-byte piece of every tile in the row, and the next three rows hit the same
 * cache lines, so the source side stays in L1 on a Cortex-A53.
 */
#include "mtkoss_detile.h"

#include <string.h>

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#define MTKOSS_HAVE_NEON 1
#endif

#define LUMA_TILE_W 16
#define LUMA_TILE_H 32
#define CHROMA_TILE_H 16

size_t mtkoss_mm21_size(uint32_t pitch, uint32_t rows)
{
    return (size_t)pitch * rows * 3 / 2;
}

/* Eight CbCr pairs into eight Cb and eight Cr samples. */
static inline void split8(const uint8_t *s, uint8_t *u, uint8_t *v)
{
#ifdef MTKOSS_HAVE_NEON
    uint8x8x2_t p = vld2_u8(s);
    vst1_u8(u, p.val[0]);
    vst1_u8(v, p.val[1]);
#else
    int i;
    for (i = 0; i < 8; i++) {
        u[i] = s[2 * i];
        v[i] = s[2 * i + 1];
    }
#endif
}

static void chroma_row(const uint8_t *srow, uint32_t pairs, uint8_t *u, uint8_t *v,
                       size_t step)
{
    uint32_t full = pairs / 8, rest = pairs % 8, t, i;
    const uint8_t *s;

    if (step == 1) {
        for (t = 0; t < full; t++)
            split8(srow + (size_t)t * 256, u + t * 8, v + t * 8);
        s = srow + (size_t)full * 256;
        for (i = 0; i < rest; i++) {
            u[full * 8 + i] = s[2 * i];
            v[full * 8 + i] = s[2 * i + 1];
        }
    } else if (step == 2 && v == u + 1) {
        /* NV12: the hardware's own interleaving. */
        for (t = 0; t < full; t++)
            memcpy(u + (size_t)t * 16, srow + (size_t)t * 256, 16);
        memcpy(u + (size_t)full * 16, srow + (size_t)full * 256, rest * 2);
    } else {
        for (i = 0; i < pairs; i++) {
            s = srow + (size_t)(i / 8) * 256 + (i % 8) * 2;
            u[i * step] = s[0];
            v[i * step] = s[1];
        }
    }
}

int mtkoss_mm21_to_planar(const uint8_t *src, uint32_t pitch, uint32_t rows, uint32_t width,
                          uint32_t height, uint8_t *y, size_t y_stride, uint8_t *u, uint8_t *v,
                          size_t uv_stride, size_t uv_step)
{
    const uint8_t *chroma = src + (size_t)pitch * rows;
    size_t luma_tile_row = (size_t)pitch * LUMA_TILE_H;
    size_t chroma_tile_row = (size_t)pitch * CHROMA_TILE_H;
    uint32_t full = width / LUMA_TILE_W, rest = width % LUMA_TILE_W;
    uint32_t pairs = (width + 1) / 2, crows = (height + 1) / 2;
    uint32_t r, t;

    if (!src || !y || !u || !v || !width || !height || pitch % LUMA_TILE_W ||
        rows % LUMA_TILE_H || width > pitch || height > rows || (uv_step != 1 && uv_step != 2))
        return -1;

    for (r = 0; r < height; r++) {
        const uint8_t *srow = src + (r / LUMA_TILE_H) * luma_tile_row +
                              (size_t)(r % LUMA_TILE_H) * LUMA_TILE_W;
        uint8_t *d = y + (size_t)r * y_stride;
        for (t = 0; t < full; t++)
            memcpy(d + (size_t)t * LUMA_TILE_W, srow + (size_t)t * 512, LUMA_TILE_W);
        if (rest)
            memcpy(d + (size_t)full * LUMA_TILE_W, srow + (size_t)full * 512, rest);
    }
    for (r = 0; r < crows; r++) {
        const uint8_t *srow = chroma + (r / CHROMA_TILE_H) * chroma_tile_row +
                              (size_t)(r % CHROMA_TILE_H) * 16;
        chroma_row(srow, pairs, u + (size_t)r * uv_stride, v + (size_t)r * uv_stride, uv_step);
    }
    return 0;
}
