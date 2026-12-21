// SPDX-License-Identifier: Apache-2.0
/*
 * Image sensor control over the kernel's imgsensor driver. See SPEC.md §3 and
 * platform/mt6735-k3.18/camera_sensor.h for the ABI, and the kernel's
 * drivers/misc/mediatek/imgsensor/src/mt6735/kd_sensorlist.c for the other end.
 *
 * The driver never talks to the sensor on its own: every call here is a request the kernel executes
 * while holding its own mutex, so the order is the whole story.
 */
#define _GNU_SOURCE
#include "sensor.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

int cam_sensor_open_dev(unsigned int socket)
{
    const char *path = (socket == CAMERA_SENSOR_SOCKET_SUB) ? CAMERA_SENSOR_NODE_SUB2
                                                         : CAMERA_SENSOR_NODE_MAIN;
    /* The second node exists only if the board's device tree declares the second camera i2c client
     * (kd_sensorlist.c:3073, :3268); falling back to the first is what the stock HAL does, because
     * both nodes share one driver. */
    int fd = open(path, O_RDWR | O_CLOEXEC);
    if (fd < 0 && socket != CAMERA_SENSOR_SOCKET_MAIN)
        fd = open(CAMERA_SENSOR_NODE_MAIN, O_RDWR | O_CLOEXEC);
    return fd;
}

int cam_sensor_set_driver(int fd, const uint32_t drv_index[2])
{
    struct camera_sensor_driver_index arg;

    memset(&arg, 0, sizeof(arg));
    arg.drv_index[0] = drv_index[0];
    arg.drv_index[1] = drv_index[1];
    return ioctl(fd, CAMERA_SENSOR_IOCTL_SET_DRIVER, &arg);
}

int cam_sensor_set_current(int fd, uint32_t socket_mask)
{
    /* A bitmask: 1 main, 2 sub, 4 main_2 (kd_sensorlist.c:719, 1142-1146). It gates both the power
     * on in T_OPEN and the power off in T_CLOSE, so it must be set before either. */
    return ioctl(fd, CAMERA_SENSOR_IOCTL_SET_CURRENT, &socket_mask);
}

int cam_sensor_set_mclk(int fd, int on, uint32_t freq)
{
    struct camera_sensor_mclk arg;

    memset(&arg, 0, sizeof(arg));
    arg.on = on ? 1 : 0;
    arg.freq = freq;
    /* Only the sensor clock rate is selected here; the driver switches the MCLK gate itself while
     * powering the module (kdSetSensorMclk, kd_sensorlist.c:2187-2208 and ISP_MCLK1_EN in
     * camera_hw/kd_camera_hw.c:317). */
    return ioctl(fd, CAMERA_SENSOR_IOCTL_SET_MCLK, &arg);
}

int cam_sensor_power_on(int fd)
{
    return ioctl(fd, CAMERA_SENSOR_IOCTL_OPEN, 0);
}

int cam_sensor_power_off(int fd)
{
    return ioctl(fd, CAMERA_SENSOR_IOCTL_CLOSE, 0);
}

int cam_sensor_feature(int fd, unsigned int socket, unsigned int feature_id, void *para,
                       uint32_t *para_len)
{
    struct camera_sensor_feature arg;

    memset(&arg, 0, sizeof(arg));
    arg.invoke_camera = socket;
    arg.feature_id = feature_id;
    arg.para = (uint32_t)(uintptr_t)para;
    arg.para_len = (uint32_t)(uintptr_t)para_len;
    /* The kernel copies the length back even for features that return nothing
     * (kd_sensorlist.c:2093), so para_len must always point at writable memory. A positive return
     * value is a sensor error code, not a byte count (kd_sensorlist.c:2097). */
    return ioctl(fd, CAMERA_SENSOR_IOCTL_FEATURE, &arg);
}

int cam_sensor_check_id(int fd, unsigned int socket, uint32_t *chip_id)
{
    uint32_t len = sizeof(*chip_id);
    int ret;

    *chip_id = CAMERA_SENSOR_ID_NONE;
    ret = cam_sensor_feature(fd, socket, CAMERA_SENSOR_FEATURE_CHECK_SENSOR_ID, chip_id, &len);
    if (ret != 0)
        return ret;
    if (len != sizeof(*chip_id))
        return -EIO;
    return 0;
}

int cam_sensor_get_info2(int fd, unsigned int socket, void *info2, void *resolution)
{
    struct camera_sensor_getinfo2 arg;

    memset(&arg, 0, sizeof(arg));
    arg.sensor_dev = socket;
    arg.info = (uint32_t)(uintptr_t)info2;
    arg.resolution = (uint32_t)(uintptr_t)resolution;
    /* info2 is 192 bytes, resolution 108 (kd_imgsensor_define.h:418-512, :292-347). The driver
     * reports the slot selected by sensor_dev, not the sensor's identity (kd_sensorlist.c:1604). */
    return ioctl(fd, CAMERA_SENSOR_IOCTL_GETINFO2, &arg);
}

int cam_sensor_get_period(int fd, unsigned int socket, uint16_t *line_length,
                          uint16_t *frame_length)
{
    uint32_t param = 0;
    uint32_t len = sizeof(param);

    if (cam_sensor_feature(fd, socket, CAMERA_SENSOR_FEATURE_GET_PERIOD, &param, &len) != 0)
        return -1;
    *line_length = (uint16_t)(param & 0xFFFF);
    *frame_length = (uint16_t)(param >> 16);
    return 0;
}

int cam_sensor_get_pclk(int fd, unsigned int socket, uint32_t *pclk)
{
    uint32_t len = sizeof(*pclk);

    *pclk = 0;
    return cam_sensor_feature(fd, socket, CAMERA_SENSOR_FEATURE_GET_PIXEL_CLOCK, pclk, &len);
}

int cam_sensor_set_scenario(int fd, unsigned int socket, unsigned int scenario,
                            struct camera_sensor_window *window,
                            struct camera_sensor_config *config)
{
    struct camera_sensor_control arg;

    memset(&arg, 0, sizeof(arg));
    arg.invoke_camera = socket;
    arg.scenario_id = scenario;
    arg.image_window = (uint32_t)(uintptr_t)window;
    arg.sensor_config = (uint32_t)(uintptr_t)config;
    /* This is where the sensor's own mode table is loaded (control() in the sensor driver); the two
     * structures are 20 and 56 bytes and are copied in and back out (kd_sensorlist.c:1754-1802). */
    return ioctl(fd, CAMERA_SENSOR_IOCTL_CONTROL, &arg);
}

int cam_sensor_set_shutter(int fd, unsigned int socket, uint32_t shutter)
{
    uint32_t len = sizeof(shutter);

    return cam_sensor_feature(fd, socket, CAMERA_SENSOR_FEATURE_SET_ESHUTTER, &shutter, &len);
}

int cam_sensor_set_gain(int fd, unsigned int socket, uint32_t gain)
{
    uint32_t len = sizeof(gain);

    return cam_sensor_feature(fd, socket, CAMERA_SENSOR_FEATURE_SET_GAIN, &gain, &len);
}

int cam_sensor_socket_position(int fd, unsigned int socket, uint32_t *position)
{
    uint32_t arg = socket;

    /* In: socket. Out: the wiring position, or NONE when the kernel has none for this socket
     * (kd_sensorlist.c:1150-1169). */
    if (ioctl(fd, CAMERA_SENSOR_IOCTL_SOCKET_POS, &arg) != 0)
        return -1;
    *position = arg;
    return 0;
}

int cam_sensor_find(unsigned int socket, uint32_t *index)
{
    int fd = cam_sensor_open_dev(socket);
    int found = -ENODEV;

    if (fd < 0)
        return -errno;
    for (uint32_t i = 0; i < CAMERA_SENSOR_MAX_DRIVERS && found != 0; i++) {
        uint32_t drv[2] = { (socket << 16) | i, CAMERA_SENSOR_SOCKET_NONE };
        uint32_t chip = CAMERA_SENSOR_ID_NONE;

        /* The table ends at the first entry without an init function: kdSetDriver answers -EIO
         * (kd_sensorlist.c kdSetDriver). */
        if (cam_sensor_set_driver(fd, drv) != 0)
            break;
        if (cam_sensor_set_current(fd, socket) != 0 ||
            cam_sensor_set_mclk(fd, 1, CAMERA_SENSOR_MCLK_48M) != 0)
            break;
        /* A driver whose sensor is not mounted fails its open or answers 0xFFFFFFFF (or 0 when it
         * does not implement the feature) to CHECK_SENSOR_ID (kd_sensorlist.c:1393-1400). Power
         * goes off either way before the next entry. */
        if (cam_sensor_power_on(fd) == 0 && cam_sensor_check_id(fd, socket, &chip) == 0 &&
            chip != CAMERA_SENSOR_ID_NONE && chip != 0) {
            *index = i;
            found = 0;
        }
        cam_sensor_power_off(fd);
    }
    close(fd);
    return found;
}
