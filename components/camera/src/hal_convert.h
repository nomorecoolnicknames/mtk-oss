// SPDX-License-Identifier: Apache-2.0
/*
 * Raw-to-YUV conversion for the open camera HAL: one pass-1 Bayer frame (RGGB, the order the
 * sensor reports) becomes YUV 4:2:0 planes for the preview window or the JPEG encoder.
 *
 * The pipeline is deliberately simple and entirely in userspace, because the ISP's own
demosaic/format blocks are part of the captured register program, not of this component:
 *
 *   1. white balance: each sample is multiplied by its channel gain (from the open 3A);
 *   2. bilinear demosaic at the full frame resolution;
 *   3. BT.601 full-range RGB -> YUV, chroma box-averaged 2x2 to half resolution;
 *   4. bilinear scale of each plane to the requested output size.
 *
 * All arithmetic is integer fixed point so the output is deterministic. Samples are treated as
 * 10-bit (the sensor's RAW10 packing in two bytes per pixel) and scaled to 8 bit.
 */
#ifndef MTKOSS_CAMERA_CONVERT_H
#define MTKOSS_CAMERA_CONVERT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct cam_cnv_cfg {
    uint32_t src_w, src_h;     /* raw frame size, both even */
    uint32_t src_stride_px;    /* raw row stride in pixels (u16 samples per row) */
    float wb_r, wb_g, wb_b;    /* white-balance gains, 1.0 = unchanged */
    uint32_t dst_w, dst_h;     /* output size, both even */
};

/* Converts one raw frame. `y` receives dst_w x dst_h bytes at y_stride bytes per row; `u` and `v`
 * receive (dst_w/2) x (dst_h/2) samples at c_stride bytes per row, chroma_step bytes apart (1 for
 * planar YV12/I420, 2 for the interleaved NV21/NV12 chroma plane, where u and v point at the two
 * bytes of the first chroma pair). Returns 0, or -1 on bad arguments. */
int cam_cnv_rggb_to_yuv420(const uint16_t *raw, const struct cam_cnv_cfg *cfg,
                           uint8_t *y, uint32_t y_stride,
                           uint8_t *u, uint8_t *v, uint32_t c_stride, uint32_t chroma_step);

#ifdef __cplusplus
}
#endif

#endif /* MTKOSS_CAMERA_CONVERT_H */
