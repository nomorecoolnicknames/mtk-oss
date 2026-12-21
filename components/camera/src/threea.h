// SPDX-License-Identifier: Apache-2.0
/*
 * Simple open 3A for the camera path: gray-world auto white balance and mean-luma auto exposure
 * over the pass-1 Bayer frame, driving the sensor exposure/gain ioctls the sensor library already
 * sends (components/camera/src/sensor.c).
 *
 * Deliberately not a replacement for lib3a.so/libcam.hal3a.v3.so: those carry tuning tables
 * (in libcameracustom.so) that nobody can recompute without the part, and this component copies
 * none of them. What it does match is the *interface* the stock 3A writes through, so the ranges
 * agree (camera SPEC.md section 12):
 *
 *   - exposure: SENSOR_FEATURE_SET_ESHUTTER (3004), a u32 of exposure *lines*, clamped by the
 *     sensor driver to [7, 0xffff] (sp0a09mipi_Sensor.c:266-279); the physical maximum is the
 *     frame length of the mode (499 lines in preview), read with GET_PERIOD;
 *   - gain: SENSOR_FEATURE_SET_GAIN (3006), a u16 gain code with base 0x40 = 1x
 *     (kd_imgsensor_define.h:40), accepted in [0x40, 15*0x40] (sp0a09mipi_Sensor.c:308-340).
 *
 * White balance is *computed* here and *applied* by the caller's converter (the open HAL
 * multiplies the Bayer channels before demosaic); the stock stack applies it in the ISP, whose
 * gain registers are part of the captured register program, not of this component.
 */
#ifndef MTKOSS_CAMERA_THREEA_H
#define MTKOSS_CAMERA_THREEA_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* White-balance channel gains, multiplicative, 1.0 = unchanged. */
struct cam_3a_wb {
    float r;
    float g;
    float b;
};

/* AE state carried between frames. */
struct cam_3a_ae {
    uint32_t shutter_lines; /* current exposure in lines */
    uint32_t gain_code;     /* current sensor gain code, 0x40 = 1x */
    uint32_t frame_lines;   /* frame length of the mode, the physical exposure maximum */
    uint32_t min_shutter;    /* sensor minimum, 7 for the SP0A09 */
    uint32_t max_gain;       /* 15 * 0x40 for the SP0A09 */
};

/* Bayer colour positions, named by the first pixel of each row (the sensor reports
 * SENSOR_OUTPUT_FORMAT_RAW_R: first pixel red, kd_imgsensor_define.h:231-243, which is the RGGB
 * arrangement). */
enum cam_3a_cfa {
    CAM_3A_CFA_RGGB = 0, /* row 0: R G, row 1: G B */
    CAM_3A_CFA_GRBG,
    CAM_3A_CFA_GBRG,
    CAM_3A_CFA_BGGR,
};

/* Gray-world AWB over one Bayer frame: the mean of each colour channel is computed by CFA
 * position, and the gains that equalise the channels to the green mean are returned, clamped to
 * [0.25, 4.0]. A channel with no measurable signal keeps gain 1.0. `bayer` holds one u16 per
 * pixel (the low bits are the sample; the packing of the pass-1 DMA format is the caller's
 * business). Returns 0, or -1 on bad arguments. */
int cam_3a_awb_gray_world(const uint16_t *bayer, uint32_t width, uint32_t height,
                          uint32_t stride_pixels, enum cam_3a_cfa cfa, struct cam_3a_wb *out);

/* Initialises the AE state from the sensor's current mode: frame length via GET_PERIOD, the
 * driver's minimum shutter and gain range. Returns 0 or a negative errno / positive sensor code. */
int cam_3a_ae_init(struct cam_3a_ae *ae, int sensor_fd, unsigned int socket);

/* Mean-luma AE over one Bayer frame: the mean sample value is compared with `target` and the
 * exposure is scaled by target/mean, spent on shutter lines first (up to the frame length) and
 * then on gain (up to max_gain). The result is written to the sensor through
 * cam_sensor_set_shutter / cam_sensor_set_gain and carried in `ae`. Returns 0, or an error code.
 * A frame with no measurable signal leaves the state unchanged and returns 0. */
int cam_3a_ae_mean_luma(struct cam_3a_ae *ae, const uint16_t *bayer, uint32_t width,
                        uint32_t height, uint32_t stride_pixels, uint32_t target, int sensor_fd,
                        unsigned int socket);

#ifdef __cplusplus
}
#endif

#endif /* MTKOSS_CAMERA_THREEA_H */
