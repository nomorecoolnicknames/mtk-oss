// SPDX-License-Identifier: Apache-2.0
/*
 * Driver for the replacement: runs one named scenario against the library and prints what came
 * back. The emulated kernel writes its own trace to stderr, so a run produces two comparable
 * streams.
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "sensor.h"

static const char *g_scenario;

/* Prints one result line. The positive sensor codes are spelled out because they are easy to
 * mistake for success. */
static void report(const char *what, int ret)
{
    printf("%s ret=%d", what, ret);
    if (ret < 0)
        printf(" errno=%s", strerror(errno));
    else if (ret > 0)
        printf(" sensor_err=%d", ret);
    printf("\n");
}

static int open_probe(void)
{
    int fd = cam_sensor_open_dev(CAMERA_SENSOR_SOCKET_MAIN);
    uint32_t drv[2] = { (CAMERA_SENSOR_SOCKET_MAIN << 16) | EMU_MAIN_INDEX,
                        (CAMERA_SENSOR_SOCKET_SUB << 16) | EMU_SUB_INDEX };
    uint32_t chip = 0;
    uint32_t pos = 0;
    int ret;

    report("open", fd < 0 ? -1 : 0);
    if (fd < 0)
        return 1;
    ret = cam_sensor_set_driver(fd, drv);
    report("set_driver", ret);
    ret = cam_sensor_set_current(fd, CAMERA_SENSOR_SOCKET_MAIN);
    report("set_current", ret);
    ret = cam_sensor_set_mclk(fd, 1, CAMERA_SENSOR_MCLK_48M);
    report("set_mclk", ret);
    ret = cam_sensor_power_on(fd);
    report("power_on", ret);
    ret = cam_sensor_check_id(fd, CAMERA_SENSOR_SOCKET_MAIN, &chip);
    report("check_id", ret);
    printf("chip_id=0x%04x expected=0x%04x\n", chip, (unsigned)EMU_MAIN_ID);
    ret = cam_sensor_socket_position(fd, CAMERA_SENSOR_SOCKET_MAIN, &pos);
    report("socket_position", ret);
    printf("position=0x%x\n", pos);
    ret = cam_sensor_power_off(fd);
    report("power_off", ret);
    printf("close ret=%d\n", close(fd));
    return 0;
}

static int mode(void)
{
    int fd = cam_sensor_open_dev(CAMERA_SENSOR_SOCKET_MAIN);
    uint32_t drv[2] = { (CAMERA_SENSOR_SOCKET_MAIN << 16) | EMU_MAIN_INDEX, 0 };
    uint8_t info[192];
    uint8_t resolution[108];
    struct camera_sensor_window window;
    struct camera_sensor_config config;
    uint16_t line = 0, frame = 0;
    uint32_t pclk = 0;
    uint32_t chip = 0;

    if (fd < 0)
        return 1;
    report("set_driver", cam_sensor_set_driver(fd, drv));
    report("set_current", cam_sensor_set_current(fd, CAMERA_SENSOR_SOCKET_MAIN));
    report("power_on", cam_sensor_power_on(fd));
    report("check_id", cam_sensor_check_id(fd, CAMERA_SENSOR_SOCKET_MAIN, &chip));
    printf("chip_id=0x%04x\n", chip);

    memset(info, 0, sizeof(info));
    memset(resolution, 0, sizeof(resolution));
    report("get_info2", cam_sensor_get_info2(fd, CAMERA_SENSOR_SOCKET_MAIN, info, resolution));
    printf("resolution=%ux%u full=%ux%u\n", *(uint16_t *)(resolution + 0),
           *(uint16_t *)(resolution + 2), *(uint16_t *)(resolution + 4),
           *(uint16_t *)(resolution + 6));

    memset(&window, 0, sizeof(window));
    memset(&config, 0, sizeof(config));
    window.target_width = (uint16_t)EMU_SENSOR_WIDTH;
    window.target_height = (uint16_t)EMU_SENSOR_HEIGHT;
    report("set_scenario_preview",
           cam_sensor_set_scenario(fd, CAMERA_SENSOR_SOCKET_MAIN, CAMERA_SENSOR_SCENARIO_PREVIEW,
                                   &window, &config));
    report("set_scenario_bad",
           cam_sensor_set_scenario(fd, CAMERA_SENSOR_SOCKET_MAIN, 15, &window, &config));

    /* The period and pixel clock are what a frame-rate calculation needs; both are answered from
     * the sensor's current mode table. */
    report("get_period", cam_sensor_get_period(fd, CAMERA_SENSOR_SOCKET_MAIN, &line, &frame));
    printf("period line=%u frame=%u\n", line, frame);
    report("get_pclk", cam_sensor_get_pclk(fd, CAMERA_SENSOR_SOCKET_MAIN, &pclk));
    printf("pclk=%u\n", pclk);

    report("set_shutter", cam_sensor_set_shutter(fd, CAMERA_SENSOR_SOCKET_MAIN, 499));
    report("set_gain", cam_sensor_set_gain(fd, CAMERA_SENSOR_SOCKET_MAIN, 0x40));
    report("power_off", cam_sensor_power_off(fd));
    printf("close ret=%d\n", close(fd));
    return 0;
}

static int errors(void)
{
    int fd;
    uint32_t drv[2] = { (CAMERA_SENSOR_SOCKET_MAIN << 16) | 9u, 0 };
    uint32_t chip = 0;
    uint32_t len = 0;
    struct camera_sensor_window window;
    struct camera_sensor_config config;

    fd = cam_sensor_open_dev(CAMERA_SENSOR_SOCKET_MAIN);
    if (fd < 0) {
        report("open", -1);
        return 0;
    }
    /* Index 9 is past the end of the kernel's two-entry table: EIO (kd_sensorlist.c:1117-1127). */
    report("set_driver_bad_index", cam_sensor_set_driver(fd, drv));

    /* No socket selected: T_OPEN succeeds without powering anything, and the id probe then finds
     * nothing (kd_sensorlist.c:719). */
    report("set_current_zero", cam_sensor_set_current(fd, 0));
    report("power_on_unselected", cam_sensor_power_on(fd));
    report("check_id_unselected", cam_sensor_check_id(fd, CAMERA_SENSOR_SOCKET_MAIN, &chip));
    printf("chip_id=0x%08x\n", chip);

    drv[0] = (CAMERA_SENSOR_SOCKET_MAIN << 16) | EMU_MAIN_INDEX;
    report("set_driver", cam_sensor_set_driver(fd, drv));
    report("set_current", cam_sensor_set_current(fd, CAMERA_SENSOR_SOCKET_MAIN));
    report("power_on", cam_sensor_power_on(fd));

    /* A feature the sensor driver does not implement answers with its own code, not -1. */
    chip = 0;
    len = sizeof(chip);
    report("feature_unknown", cam_sensor_feature(fd, CAMERA_SENSOR_SOCKET_MAIN, 3091, &chip, &len));
    printf("feature_len=%u\n", len);

    /* GETRESOLUTION (the 108-byte struct command) exists in the header but not in the ioctl switch,
     * so the kernel answers ENOTTY and never reaches the driver. */
    errno = 0;
    report("ioctl_getresolution_legacy",
           (int)ioctl(fd, 0xc06c690au, &window) == -1 ? -1 : 0);

    /* A NULL window pointer is EFAULT in the control path (kd_sensorlist.c:1768-1771). */
    report("set_scenario_null",
           cam_sensor_set_scenario(fd, CAMERA_SENSOR_SOCKET_MAIN, CAMERA_SENSOR_SCENARIO_PREVIEW,
                                   NULL, &config));

    /* A command the driver does not know is EPERM (kd_sensorlist.c:2901). */
    errno = 0;
    report("ioctl_unknown", (int)ioctl(fd, 0xc00469ffu, &window) == -1 ? -1 : 0);
    report("power_off", cam_sensor_power_off(fd));
    printf("close ret=%d\n", close(fd));
    return 0;
}

static int isp(void)
{
    int fd = cam_isp_open();
    int32_t value = -1;
    uint32_t pairs[4] = { 0x00000010, 0x00000020, 0x00000030, 0x00000040 };
    struct camera_isp_buffer_ctrl bc;
    struct camera_isp_rt_buf_info buf;
    struct camera_isp_deque_buf deque;
    uint8_t dma_active[CAMERA_ISP_DMA_MAX];

    report("isp_open", fd < 0 ? -1 : 0);
    if (fd < 0)
        return 1;
    report("isp_ref_inc", cam_isp_ref_cnt(fd, CAMERA_ISP_REF_INC, CAMERA_ISP_REF_ID_IMEM, &value));
    printf("ref=%d\n", value);
    report("isp_ref_get", cam_isp_ref_cnt(fd, CAMERA_ISP_REF_GET, CAMERA_ISP_REF_ID_IMEM, &value));
    printf("ref=%d\n", value);
    report("isp_ref_bad_id", cam_isp_ref_cnt(fd, CAMERA_ISP_REF_GET, 9, &value));
    report("isp_ref_dec", cam_isp_ref_cnt(fd, CAMERA_ISP_REF_DEC, CAMERA_ISP_REF_ID_IMEM, &value));
    printf("ref=%d\n", value);
    report("isp_set_user_pid", cam_isp_set_user_pid(fd, 1234));
    report("isp_wakelock_on", cam_isp_wakelock(fd, 1));
    report("isp_wakelock_off", cam_isp_wakelock(fd, 0));
    report("isp_reset_p1", cam_isp_reset(fd, CAMERA_ISP_CMD_RESET_CAM_P1));
    report("isp_reset_bad", cam_isp_reset(fd, 9));
    report("isp_write_regs", cam_isp_write_regs(fd, pairs, 2));
    report("isp_write_regs_zero", cam_isp_write_regs(fd, pairs, 0));
    report("isp_read_regs", cam_isp_read_regs(fd, pairs, 2));

    memset(&buf, 0, sizeof(buf));
    memset(&bc, 0, sizeof(bc));
    memset(dma_active, 0, sizeof(dma_active));
    dma_active[CAMERA_ISP_DMA_IMGO] = 1;
    buf.mem_id = 7;
    buf.size = 640 * 480;
    buf.base_vaddr = 0x40000000u;
    buf.base_paddr = 0x10000000u;
    buf.image.w = 640;
    buf.image.h = 480;
    bc.ctrl = CAMERA_ISP_BUF_ENQUE;
    bc.buf_id = CAMERA_ISP_DMA_IMGO;
    bc.data = (uint32_t)(uintptr_t)&buf;
    /* A buffer for a port that was never activated is refused: that is the rule an unactivated
     * port follows (camera_isp_D1.c:5292-5306). */
    report("isp_buf_enque_inactive", cam_isp_buffer_ctrl(fd, &bc));
    report("isp_dma_en", cam_isp_dma_en(fd, dma_active));
    report("isp_buf_enque", cam_isp_buffer_ctrl(fd, &bc));
    bc.ctrl = CAMERA_ISP_BUF_DEQUE;
    memset(&deque, 0, sizeof(deque));
    bc.extend = (uint32_t)(uintptr_t)&deque; /* the dequeue answer lands here, not in data */
    report("isp_buf_deque", cam_isp_buffer_ctrl(fd, &bc));
    bc.ctrl = 9;
    report("isp_buf_bad_ctrl", cam_isp_buffer_ctrl(fd, &bc));
    report("isp_buf_null", cam_isp_buffer_ctrl(fd, NULL));
    report("isp_close", cam_isp_close(fd));
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s <scenario>\n", argv[0]);
        return 2;
    }
    g_scenario = argv[1];
    if (strcmp(g_scenario, "probe") == 0)
        return open_probe();
    if (strcmp(g_scenario, "mode") == 0)
        return mode();
    if (strcmp(g_scenario, "errors") == 0)
        return errors();
    if (strcmp(g_scenario, "isp") == 0)
        return isp();
    fprintf(stderr, "unknown scenario %s\n", g_scenario);
    return 2;
}
