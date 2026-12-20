/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The decoder's picture layout and its conversion to planar YUV 4:2:0.
 *
 * The hardware writes MediaTek's block format, V4L2_PIX_FMT_MM21 ("MT21" in
 * MediaTek's 3.18 kernels, include/uapi/linux/videodev2.h): luma in 16x32 tiles of
 * 512 bytes, then chroma in 16x16 tiles of 256 bytes holding interleaved CbCr
 * (Cb first, as NV12), both tile rows left to right, top to bottom
 * (Documentation/userspace-api/media/v4l/pixfmt-yuv-planar.rst, "Tiled NV12"
 * and the MM21 note).  The pitch is the coded width (a multiple of 16), the
 * luma plane has align32(coded height) rows and chroma starts right after it,
 * which is where the driver points MC 0x224 and 0x228 (SPEC.md 8.4).
 */
#ifndef MTKOSS_DETILE_H
#define MTKOSS_DETILE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Bytes of one MM21 picture: luma pitch*rows plus half that for chroma. */
size_t mtkoss_mm21_size(uint32_t pitch, uint32_t rows);

/*
 * Copies the top-left width x height pixels of an MM21 picture (pitch bytes
 * wide, `rows` luma rows: a multiple of 16 and of 32) into three planes.  `u`
 * and `v` are the Cb and Cr planes with `uv_step` bytes between neighbouring
 * samples: 1 for planar layouts (YV12, I420), 2 for semi-planar ones (NV12 with
 * v = u + 1, NV21 with u = v + 1).  Returns 0, or -1 if the geometry is bad.
 */
int mtkoss_mm21_to_planar(const uint8_t *src, uint32_t pitch, uint32_t rows, uint32_t width,
                          uint32_t height, uint8_t *y, size_t y_stride, uint8_t *u, uint8_t *v,
                          size_t uv_stride, size_t uv_step);

#ifdef __cplusplus
}
#endif

#endif /* MTKOSS_DETILE_H */
