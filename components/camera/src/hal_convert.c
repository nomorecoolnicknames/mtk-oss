// SPDX-License-Identifier: Apache-2.0
/* Raw RGGB to YUV 4:2:0 conversion for the open camera HAL. See hal_convert.h for the pipeline. */
#include "hal_convert.h"

#include <stdlib.h>
#include <string.h>

/* 10-bit sample ceiling: the sensor's RAW10 data sits in the low bits of each u16. */
#define CNV_SAMPLE_MAX 1023

/* White-balance gains in 8.8 fixed point. */
#define CNV_GAIN_ONE 256

static uint16_t clamp_sample(int v)
{
    if (v < 0)
        return 0;
    if (v > CNV_SAMPLE_MAX)
        return CNV_SAMPLE_MAX;
    return (uint16_t)v;
}

/* Applies the white-balance gains and returns the gained frame; the caller frees it. */
static uint16_t *gain_frame(const uint16_t *raw, const struct cam_cnv_cfg *cfg)
{
    uint32_t n = cfg->src_stride_px * cfg->src_h;
    uint16_t *out = malloc(n * sizeof(uint16_t));
    int gr = (int)(cfg->wb_r * CNV_GAIN_ONE + 0.5f);
    int gg = (int)(cfg->wb_g * CNV_GAIN_ONE + 0.5f);
    int gb = (int)(cfg->wb_b * CNV_GAIN_ONE + 0.5f);

    if (!out)
        return NULL;
    for (uint32_t y = 0; y < cfg->src_h; y++) {
        const uint16_t *row = raw + (size_t)y * cfg->src_stride_px;
        uint16_t *orow = out + (size_t)y * cfg->src_stride_px;

        for (uint32_t x = 0; x < cfg->src_w; x++) {
            /* RGGB: row 0 is R G, row 1 is G B. */
            int c = ((y & 1u) == 0) ? ((x & 1u) == 0 ? 0 : 1) : ((x & 1u) == 0 ? 1 : 2);
            int g = c == 0 ? gr : c == 1 ? gg : gb;

            orow[x] = clamp_sample((row[x] * g + CNV_GAIN_ONE / 2) / CNV_GAIN_ONE);
        }
    }
    return out;
}

/* Sample at (x, y) with the coordinates clamped to the frame: the demosaic window at the borders
 * reuses the edge pixel instead of wrapping or reading out of bounds. */
static uint16_t at(const uint16_t *f, const struct cam_cnv_cfg *cfg, int x, int y)
{
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= (int)cfg->src_w) x = (int)cfg->src_w - 1;
    if (y >= (int)cfg->src_h) y = (int)cfg->src_h - 1;
    return f[(size_t)y * cfg->src_stride_px + (uint32_t)x];
}

/* Bilinear demosaic of one pixel into 8-bit R, G, B. */
static void demosaic(const uint16_t *f, const struct cam_cnv_cfg *cfg, uint32_t x, uint32_t y,
                     int *r8, int *g8, int *b8)
{
    int r, g, b;

    if ((y & 1u) == 0 && (x & 1u) == 0) {
        /* R position: G from the four orthogonal neighbours, B from the four diagonals. */
        r = at(f, cfg, (int)x, (int)y);
        g = (at(f, cfg, (int)x - 1, (int)y) + at(f, cfg, (int)x + 1, (int)y) +
             at(f, cfg, (int)x, (int)y - 1) + at(f, cfg, (int)x, (int)y + 1) + 2) / 4;
        b = (at(f, cfg, (int)x - 1, (int)y - 1) + at(f, cfg, (int)x + 1, (int)y - 1) +
             at(f, cfg, (int)x - 1, (int)y + 1) + at(f, cfg, (int)x + 1, (int)y + 1) + 2) / 4;
    } else if ((y & 1u) == 1 && (x & 1u) == 1) {
        /* B position: G from the orthogonal neighbours, R from the diagonals. */
        b = at(f, cfg, (int)x, (int)y);
        g = (at(f, cfg, (int)x - 1, (int)y) + at(f, cfg, (int)x + 1, (int)y) +
             at(f, cfg, (int)x, (int)y - 1) + at(f, cfg, (int)x, (int)y + 1) + 2) / 4;
        r = (at(f, cfg, (int)x - 1, (int)y - 1) + at(f, cfg, (int)x + 1, (int)y - 1) +
             at(f, cfg, (int)x - 1, (int)y + 1) + at(f, cfg, (int)x + 1, (int)y + 1) + 2) / 4;
    } else if ((y & 1u) == 0) {
        /* G on the R row: R left and right, B above and below. */
        g = at(f, cfg, (int)x, (int)y);
        r = (at(f, cfg, (int)x - 1, (int)y) + at(f, cfg, (int)x + 1, (int)y) + 1) / 2;
        b = (at(f, cfg, (int)x, (int)y - 1) + at(f, cfg, (int)x, (int)y + 1) + 1) / 2;
    } else {
        /* G on the B row: B left and right, R above and below. */
        g = at(f, cfg, (int)x, (int)y);
        b = (at(f, cfg, (int)x - 1, (int)y) + at(f, cfg, (int)x + 1, (int)y) + 1) / 2;
        r = (at(f, cfg, (int)x, (int)y - 1) + at(f, cfg, (int)x, (int)y + 1) + 1) / 2;
    }
    *r8 = r >> 2; /* 10-bit to 8-bit */
    *g8 = g >> 2;
    *b8 = b >> 2;
}

/* BT.601 full-range RGB to YUV, the JFIF convention the JPEG encoder expects. */
static void rgb_to_yuv(int r, int g, int b, int *y, int *u, int *v)
{
    *y = (77 * r + 150 * g + 29 * b) >> 8;
    *u = ((-43 * r - 85 * g + 128 * b) >> 8) + 128;
    *v = ((128 * r - 107 * g - 21 * b) >> 8) + 128;
    if (*y < 0) *y = 0; else if (*y > 255) *y = 255;
    if (*u < 0) *u = 0; else if (*u > 255) *u = 255;
    if (*v < 0) *v = 0; else if (*v > 255) *v = 255;
}

/* Bilinear scale of one 8-bit plane, 16.16 fixed point, coordinates clamped to the source
 * rectangle. Identical sizes take the row-copy path so a full-size still does not pay for the
 * interpolation. */
static void scale_plane(const uint8_t *src, uint32_t sw, uint32_t sh, uint32_t sstride,
                        uint8_t *dst, uint32_t dw, uint32_t dh, uint32_t dstride,
                        uint32_t dst_step)
{
    if (sw == dw && sh == dh) {
        if (dst_step == 1) {
            for (uint32_t y = 0; y < dh; y++)
                memcpy(dst + (size_t)y * dstride, src + (size_t)y * sstride, dw);
        } else {
            /* Interleaved destination (NV21/NV12 chroma): copy pixel by pixel, a row memcpy
             * would read past the source row and write the samples contiguously. */
            for (uint32_t y = 0; y < dh; y++)
                for (uint32_t x = 0; x < dw; x++)
                    dst[(size_t)y * dstride + (size_t)x * dst_step] =
                        src[(size_t)y * sstride + x];
        }
        return;
    }
    for (uint32_t dy = 0; dy < dh; dy++) {
        /* Source coordinate of the destination pixel centre, 16.16, clamped to the frame. */
        int64_t fy = ((int64_t)(2 * dy + 1) * sh << 15) / dh - (1 << 15);
        int y0, y1;
        uint32_t wy;

        if (fy < 0)
            fy = 0;
        if (fy > ((int64_t)sh - 1) << 16)
            fy = ((int64_t)sh - 1) << 16;
        y0 = (int)(fy >> 16);
        wy = (uint32_t)(fy >> 8) & 0xff;
        y1 = y0 + 1 < (int)sh ? y0 + 1 : (int)sh - 1;
        for (uint32_t dx = 0; dx < dw; dx++) {
            int64_t fx = ((int64_t)(2 * dx + 1) * sw << 15) / dw - (1 << 15);
            int x0, x1;
            uint32_t wx;
            int v00, v01, v10, v11, top, bot, val;

            if (fx < 0)
                fx = 0;
            if (fx > ((int64_t)sw - 1) << 16)
                fx = ((int64_t)sw - 1) << 16;
            x0 = (int)(fx >> 16);
            wx = (uint32_t)(fx >> 8) & 0xff;
            x1 = x0 + 1 < (int)sw ? x0 + 1 : (int)sw - 1;
            v00 = src[(size_t)y0 * sstride + (uint32_t)x0];
            v01 = src[(size_t)y0 * sstride + (uint32_t)x1];
            v10 = src[(size_t)y1 * sstride + (uint32_t)x0];
            v11 = src[(size_t)y1 * sstride + (uint32_t)x1];
            top = (v00 * (256 - (int)wx) + v01 * (int)wx + 128) >> 8;
            bot = (v10 * (256 - (int)wx) + v11 * (int)wx + 128) >> 8;
            val = (top * (256 - (int)wy) + bot * (int)wy + 128) >> 8;
            dst[(size_t)dy * dstride + (size_t)dx * dst_step] = (uint8_t)val;
        }
    }
}

int cam_cnv_rggb_to_yuv420(const uint16_t *raw, const struct cam_cnv_cfg *cfg,
                           uint8_t *y, uint32_t y_stride,
                           uint8_t *u, uint8_t *v, uint32_t c_stride, uint32_t chroma_step)
{
    uint16_t *gained;
    uint8_t *fy, *fu, *fv;   /* full-resolution planes */
    uint8_t *cu, *cv;        /* half-resolution chroma */
    uint32_t w, h, cw, ch;
    int ret = -1;

    if (!raw || !cfg || !y || !u || !v || chroma_step == 0)
        return -1;
    w = cfg->src_w;
    h = cfg->src_h;
    if (w == 0 || h == 0 || (w & 1u) || (h & 1u) || cfg->src_stride_px < w ||
        cfg->dst_w == 0 || cfg->dst_h == 0 || (cfg->dst_w & 1u) || (cfg->dst_h & 1u) ||
        y_stride < cfg->dst_w || c_stride < (cfg->dst_w / 2) * chroma_step)
        return -1;
    cw = w / 2;
    ch = h / 2;

    gained = gain_frame(raw, cfg);
    fy = malloc((size_t)w * h);
    fu = malloc((size_t)w * h);
    fv = malloc((size_t)w * h);
    cu = malloc((size_t)cw * ch);
    cv = malloc((size_t)cw * ch);
    if (!gained || !fy || !fu || !fv || !cu || !cv)
        goto out;

    /* Full-resolution luma and chroma. */
    for (uint32_t py = 0; py < h; py++) {
        for (uint32_t px = 0; px < w; px++) {
            int r, g, b, yy, uu, vv;

            demosaic(gained, cfg, px, py, &r, &g, &b);
            rgb_to_yuv(r, g, b, &yy, &uu, &vv);
            fy[(size_t)py * w + px] = (uint8_t)yy;
            fu[(size_t)py * w + px] = (uint8_t)uu;
            fv[(size_t)py * w + px] = (uint8_t)vv;
        }
    }
    /* Chroma to half resolution: 2x2 box average. */
    for (uint32_t py = 0; py < ch; py++) {
        for (uint32_t px = 0; px < cw; px++) {
            uint32_t o = (size_t)(2 * py) * w + 2 * px;

            cu[(size_t)py * cw + px] = (uint8_t)((fu[o] + fu[o + 1] + fu[o + w] + fu[o + w + 1] + 2) / 4);
            cv[(size_t)py * cw + px] = (uint8_t)((fv[o] + fv[o + 1] + fv[o + w] + fv[o + w + 1] + 2) / 4);
        }
    }

    /* Scale each plane to the output size. */
    scale_plane(fy, w, h, w, y, cfg->dst_w, cfg->dst_h, y_stride, 1);
    scale_plane(cu, cw, ch, cw, u, cfg->dst_w / 2, cfg->dst_h / 2, c_stride, chroma_step);
    scale_plane(cv, cw, ch, cw, v, cfg->dst_w / 2, cfg->dst_h / 2, c_stride, chroma_step);
    ret = 0;

out:
    free(gained);
    free(fy);
    free(fu);
    free(fv);
    free(cu);
    free(cv);
    return ret;
}
