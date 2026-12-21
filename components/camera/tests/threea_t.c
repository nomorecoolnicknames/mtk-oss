// SPDX-License-Identifier: Apache-2.0
/*
 * Driver for the open 3A: runs one named scenario and prints what came back, so tests/run.sh can
 * compare the output with the expected values and check the emulated kernel's trace for the
 * sensor writes.
 *
 * Scenarios:
 *   awb  - gray-world AWB on synthetic Bayer frames, no sensor needed;
 *   ae   - mean-luma AE against the emulated sensor node: the frame means are synthetic, the
 *          shutter/gain writes go through cam_sensor_set_shutter/cam_sensor_set_gain and appear
 *          in the emulated kernel's trace as feature 3004/3006 calls with their values.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "sensor.h"
#include "threea.h"

#define W 16
#define H 16

/* The colour each CFA position carries, written out from the arrangement names in threea.h
 * (RGGB = row 0 "R G", row 1 "G B", and so on): 0 = R, 1 = G, 2 = B, indexed [cfa][y & 1][x & 1]. */
static const uint8_t cfa_table[4][2][2] = {
    { { 0, 1 }, { 1, 2 } }, /* RGGB */
    { { 1, 0 }, { 2, 1 } }, /* GRBG */
    { { 1, 2 }, { 0, 1 } }, /* GBRG */
    { { 2, 1 }, { 1, 0 } }, /* BGGR */
};

/* Fills a frame so that every pixel of one colour channel carries the same value; the channel
 * means are therefore exactly r, g and b under the given CFA. */
static void make_frame(uint16_t *buf, enum cam_3a_cfa cfa, uint32_t r, uint32_t g, uint32_t b)
{
    uint32_t x, y;

    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++) {
            int c = cfa_table[cfa][y & 1u][x & 1u];

            buf[(size_t)y * W + x] = (uint16_t)(c == 0 ? r : c == 1 ? g : b);
        }
}

static void print_wb(const char *name, int ret, const struct cam_3a_wb *wb)
{
    printf("%s ret=%d r=%.4f g=%.4f b=%.4f\n", name, ret, wb->r, wb->g, wb->b);
}

static int scenario_awb(void)
{
    uint16_t buf[W * H];
    struct cam_3a_wb wb;
    int ret;

    /* Neutral: every channel at the same level, so nothing changes. */
    make_frame(buf, CAM_3A_CFA_RGGB, 300, 300, 300);
    ret = cam_3a_awb_gray_world(buf, W, H, W, CAM_3A_CFA_RGGB, &wb);
    print_wb("neutral", ret, &wb);

    /* Warm scene: red twice the green, blue half of it. */
    make_frame(buf, CAM_3A_CFA_RGGB, 600, 300, 150);
    ret = cam_3a_awb_gray_world(buf, W, H, W, CAM_3A_CFA_RGGB, &wb);
    print_wb("warm", ret, &wb);

    /* Extreme imbalance: red a hundred times the green; the gain must clamp at 0.25. */
    make_frame(buf, CAM_3A_CFA_RGGB, 30000, 300, 300);
    ret = cam_3a_awb_gray_world(buf, W, H, W, CAM_3A_CFA_RGGB, &wb);
    print_wb("clamp", ret, &wb);

    /* The same channel means under each CFA arrangement must give the same gains: which colour a
     * position carries is the arrangement's business, not the algorithm's. */
    for (int cfa = CAM_3A_CFA_RGGB; cfa <= CAM_3A_CFA_BGGR; cfa++) {
        char name[8];

        make_frame(buf, (enum cam_3a_cfa)cfa, 600, 300, 150);
        ret = cam_3a_awb_gray_world(buf, W, H, W, (enum cam_3a_cfa)cfa, &wb);
        snprintf(name, sizeof(name), "cfa%d", cfa);
        print_wb(name, ret, &wb);
    }

    /* Bad arguments. */
    ret = cam_3a_awb_gray_world(NULL, W, H, W, CAM_3A_CFA_RGGB, &wb);
    printf("null ret=%d\n", ret);
    return 0;
}

static int sensor_up(int *fd_out)
{
    int fd = cam_sensor_open_dev(CAMERA_SENSOR_SOCKET_MAIN);
    uint32_t drv[2] = { (CAMERA_SENSOR_SOCKET_MAIN << 16) | EMU_MAIN_INDEX, 0 };
    uint32_t chip = 0;

    if (fd < 0)
        return -1;
    if (cam_sensor_set_driver(fd, drv) != 0 ||
        cam_sensor_set_current(fd, CAMERA_SENSOR_SOCKET_MAIN) != 0 ||
        cam_sensor_set_mclk(fd, 1, CAMERA_SENSOR_MCLK_48M) != 0 ||
        cam_sensor_power_on(fd) != 0 ||
        cam_sensor_check_id(fd, CAMERA_SENSOR_SOCKET_MAIN, &chip) != 0) {
        close(fd);
        return -1;
    }
    printf("sensor up chip=0x%04x\n", chip);
    *fd_out = fd;
    return 0;
}

/* One AE case from a fresh state, so the cases do not depend on each other's outcome. */
static void ae_case(struct cam_3a_ae *ae, const char *name, uint32_t value, uint32_t target,
                    int fd)
{
    uint16_t buf[W * H];
    int ret;

    ret = cam_3a_ae_init(ae, fd, CAMERA_SENSOR_SOCKET_MAIN);
    if (ret != 0) {
        printf("%s init ret=%d\n", name, ret);
        return;
    }
    make_frame(buf, CAM_3A_CFA_RGGB, value, value, value);
    ret = cam_3a_ae_mean_luma(ae, buf, W, H, W, target, fd, CAMERA_SENSOR_SOCKET_MAIN);
    printf("%s ret=%d shutter=%u gain=0x%x\n", name, ret, ae->shutter_lines, ae->gain_code);
}

static int scenario_ae(void)
{
    struct cam_3a_ae ae;
    int fd = -1;
    int ret;

    if (sensor_up(&fd) != 0) {
        printf("ae: sensor bring-up failed\n");
        return 1;
    }
    ret = cam_3a_ae_init(&ae, fd, CAMERA_SENSOR_SOCKET_MAIN);
    printf("init ret=%d frame=%u min_shutter=%u max_gain=%u shutter=%u gain=0x%x\n", ret,
           ae.frame_lines, ae.min_shutter, ae.max_gain, ae.shutter_lines, ae.gain_code);
    if (ret != 0)
        return 1;

    /* Target 512 on a fresh state (shutter 249, gain 1x) for every case:
     *   dark    mean 100   - exposure grows past the frame length, gain takes the rest
     *   bright  mean 1000  - exposure shrinks, the shutter alone carries it
     *   verdark mean 4     - shutter saturates at the frame length, gain clamps at 15x
     *   over    mean 60000 - even the minimum shutter over-exposes; the state stays in range
     *   black   mean 0     - nothing measurable, the state must not move */
    ae_case(&ae, "dark", 100, 512, fd);
    ae_case(&ae, "bright", 1000, 512, fd);
    ae_case(&ae, "verdark", 4, 512, fd);
    ae_case(&ae, "over", 60000, 512, fd);
    ae_case(&ae, "black", 0, 512, fd);

    cam_sensor_power_off(fd);
    close(fd);
    return 0;
}

int main(int argc, char **argv)
{
    setbuf(stdout, NULL);
    if (argc != 2) {
        printf("usage: threea_t <awb|ae>\n");
        return 2;
    }
    if (strcmp(argv[1], "awb") == 0)
        return scenario_awb();
    if (strcmp(argv[1], "ae") == 0)
        return scenario_ae();
    printf("unknown scenario %s\n", argv[1]);
    return 2;
}
