// SPDX-License-Identifier: Apache-2.0
/* Simple open 3A: gray-world AWB and mean-luma AE over the pass-1 Bayer frame. See threea.h for
 * the contract and the camera SPEC.md section 12 for the evidence behind the ranges. */
#include "threea.h"

#include <stddef.h>

#include "sensor.h"

/* White-balance gain clamp: a channel may be boosted or cut by at most 4x. Outside this the
 * result is noise amplification, not white balance. */
#define CAM_3A_WB_MIN 0.25f
#define CAM_3A_WB_MAX 4.0f

/* The SP0A09's gain code base (kd_imgsensor_define.h:40) and range (sp0a09mipi_Sensor.c:312). */
#define CAM_3A_GAIN_BASE 0x40u
#define CAM_3A_GAIN_MAX (15u * CAM_3A_GAIN_BASE)

/* The SP0A09's minimum shutter in lines (sp0a09mipi_Sensor.c:123, :270-271). */
#define CAM_3A_MIN_SHUTTER 7u

/* The colour a CFA position carries: 0 = R, 1 = G, 2 = B, indexed [cfa][y & 1][x & 1]. */
static int cfa_color(enum cam_3a_cfa cfa, uint32_t x, uint32_t y)
{
    static const uint8_t table[4][2][2] = {
        [CAM_3A_CFA_RGGB] = { { 0, 1 }, { 1, 2 } }, /* R G / G B */
        [CAM_3A_CFA_GRBG] = { { 1, 0 }, { 2, 1 } }, /* G R / B G */
        [CAM_3A_CFA_GBRG] = { { 1, 2 }, { 0, 1 } }, /* G B / R G */
        [CAM_3A_CFA_BGGR] = { { 2, 1 }, { 1, 0 } }, /* B G / G R */
    };

    if (cfa < CAM_3A_CFA_RGGB || cfa > CAM_3A_CFA_BGGR)
        return -1;
    return table[cfa][y & 1u][x & 1u];
}

int cam_3a_awb_gray_world(const uint16_t *bayer, uint32_t width, uint32_t height,
                          uint32_t stride_pixels, enum cam_3a_cfa cfa, struct cam_3a_wb *out)
{
    uint64_t sum[3] = { 0, 0, 0 };
    uint64_t count[3] = { 0, 0, 0 };
    uint32_t x, y;
    float mean[3], ref;

    if (!bayer || !out || width == 0 || height == 0 || stride_pixels < width)
        return -1;

    for (y = 0; y < height; y++) {
        const uint16_t *row = bayer + (size_t)y * stride_pixels;

        for (x = 0; x < width; x++) {
            int c = cfa_color(cfa, x, y);

            if (c < 0)
                return -1;
            sum[c] += row[x];
            count[c]++;
        }
    }
    for (int c = 0; c < 3; c++)
        /* A channel with no samples at all (a frame too small to contain one) has no measurable
         * signal and keeps gain 1.0, like a channel whose mean is zero. */
        mean[c] = count[c] ? (float)sum[c] / (float)count[c] : 0.0f;

    /* Green is the reference: it has twice the samples of either other channel in every Bayer
     * arrangement, so it is the least noisy mean. */
    ref = mean[1];
    out->g = 1.0f;
    out->r = (mean[0] > 1.0f && ref > 1.0f) ? ref / mean[0] : 1.0f;
    out->b = (mean[2] > 1.0f && ref > 1.0f) ? ref / mean[2] : 1.0f;

    if (out->r < CAM_3A_WB_MIN) out->r = CAM_3A_WB_MIN;
    if (out->r > CAM_3A_WB_MAX) out->r = CAM_3A_WB_MAX;
    if (out->b < CAM_3A_WB_MIN) out->b = CAM_3A_WB_MIN;
    if (out->b > CAM_3A_WB_MAX) out->b = CAM_3A_WB_MAX;
    return 0;
}

int cam_3a_ae_init(struct cam_3a_ae *ae, int sensor_fd, unsigned int socket)
{
    uint16_t line_length = 0, frame_length = 0;
    int ret;

    if (!ae)
        return -1;
    ret = cam_sensor_get_period(sensor_fd, socket, &line_length, &frame_length);
    if (ret != 0)
        return ret;
    ae->frame_lines = frame_length;
    ae->min_shutter = CAM_3A_MIN_SHUTTER;
    ae->max_gain = CAM_3A_GAIN_MAX;
    ae->shutter_lines = frame_length / 2u;
    if (ae->shutter_lines < ae->min_shutter)
        ae->shutter_lines = ae->min_shutter;
    ae->gain_code = CAM_3A_GAIN_BASE;
    return 0;
}

int cam_3a_ae_mean_luma(struct cam_3a_ae *ae, const uint16_t *bayer, uint32_t width,
                        uint32_t height, uint32_t stride_pixels, uint32_t target, int sensor_fd,
                        unsigned int socket)
{
    uint64_t sum = 0, count = 0;
    uint32_t x, y, mean;
    uint64_t effective; /* desired total exposure, in lines at 1x gain */
    uint32_t shutter, gain;
    int ret;

    if (!ae || !bayer || width == 0 || height == 0 || stride_pixels < width || target == 0)
        return -1;

    for (y = 0; y < height; y++) {
        const uint16_t *row = bayer + (size_t)y * stride_pixels;

        for (x = 0; x < width; x++) {
            sum += row[x];
            count++;
        }
    }
    if (count == 0 || sum == 0)
        return 0; /* nothing measurable: leave the exposure alone */
    mean = (uint32_t)(sum / count);
    if (mean == 0)
        return 0;

    /* Proportional control on the total exposure: the scene's mean scales with the exposure, so
     * effective_{n+1} = effective_n * target / mean converges in one step on a linear sensor.
     * `effective` is the desired exposure expressed as lines at 1x gain. */
    effective = ((uint64_t)ae->shutter_lines * ae->gain_code * target) /
                ((uint64_t)mean * CAM_3A_GAIN_BASE);

    /* Spend it on the shutter at 1x gain whenever the frame length allows: analogue gain costs
     * signal-to-noise, so it is only used beyond what the shutter can carry. */
    if (effective <= ae->frame_lines) {
        shutter = (uint32_t)effective;
        gain = CAM_3A_GAIN_BASE;
    } else {
        shutter = ae->frame_lines;
        gain = (uint32_t)((effective * CAM_3A_GAIN_BASE) / shutter);
        if (gain > ae->max_gain)
            gain = ae->max_gain;
    }
    if (shutter < ae->min_shutter) {
        /* Too bright even at the minimum shutter: the gain cannot go below 1x, so the frame
         * stays over-exposed. Keep the gain at its base and the shutter at the minimum. */
        shutter = ae->min_shutter;
        gain = CAM_3A_GAIN_BASE;
    }
    if (gain < CAM_3A_GAIN_BASE)
        gain = CAM_3A_GAIN_BASE;

    ret = cam_sensor_set_shutter(sensor_fd, socket, shutter);
    if (ret != 0)
        return ret;
    ret = cam_sensor_set_gain(sensor_fd, socket, gain);
    if (ret != 0)
        return ret;

    ae->shutter_lines = shutter;
    ae->gain_code = gain;
    return 0;
}
