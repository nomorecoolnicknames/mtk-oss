// SPDX-License-Identifier: Apache-2.0
/*
 * Sensor control and ISP device access for the MT6735/MT6737 camera path.
 *
 * This is deliberately not a replacement for a stock library yet: it is the smallest piece that a
 * camera HAL needs before it can talk to a sensor at all, written from SPEC.md and testable without
 * a phone. See NOTES.md for what is not here.
 */
#ifndef MTKOSS_CAMERA_H_
#define MTKOSS_CAMERA_H_

#include <stdint.h>

#include <camera_isp.h>
#include <camera_sensor.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ACDK_SENSOR_EXPOSURE_WINDOW_STRUCT, 20 bytes (kd_imgsensor_define.h:602-613): the grab window and
 * the exposure the sensor should apply, in its own units. */
struct camera_sensor_window {
    uint16_t grab_start_x;
    uint16_t grab_start_y;
    uint16_t window_width;
    uint16_t window_height;
    uint16_t target_width;
    uint16_t target_height;
    uint16_t exposure_pixel;
    uint16_t current_exposure_pixel;
    uint16_t exposure_line;
    uint16_t zoom_factor;
};

/* ACDK_SENSOR_CONFIG_STRUCT, 56 bytes (kd_imgsensor_define.h:615-633). Every field stays zero in
 * the stock path for these sensors: the structure is passed because the ABI has it
 * (kd_sensorlist.c:784 zeroes the kernel's copy). */
struct camera_sensor_config {
    uint32_t mirror;            /* +0,  ACDK_SENSOR_IMAGE_MIRROR_ENUM */
    int32_t shutter_xfer;       /* +4,  capture only */
    int32_t flash_xfer;         /* +8,  flash capture only */
    uint32_t op_mode;           /* +12, ACDK_SENSOR_OPERATION_MODE_ENUM */
    uint16_t target_width;      /* +16 */
    uint16_t target_height;     /* +18 */
    uint16_t capture_shutter;   /* +20 */
    uint16_t flash_duty;        /* +22 */
    uint16_t flash_offset;      /* +24 */
    uint16_t flash_shut_factor; /* +26 */
    uint16_t flash_min_shutter; /* +28 */
    uint16_t pad;               /* +30 */
    uint32_t meta_mode;         /* +32, ACDK_CAMERA_OPERATION_MODE_ENUM */
    uint32_t default_pclk;      /* +36 */
    uint32_t pixels;            /* +40 */
    uint32_t lines;             /* +44 */
    uint32_t shutter;           /* +48 */
    uint32_t frame_lines;       /* +52 */
};

/* Opens the sensor node for a socket: /dev/kd_camera_hw for the main camera, and the second node
 * with a fallback to the first for the others. Returns a descriptor or -1. */
int cam_sensor_open_dev(unsigned int socket);

/* Selects which entries of the kernel's sensor table serve the two sockets, as
 * {socket << 16 | index} words. Call once after opening, before anything else. */
int cam_sensor_set_driver(int fd, const uint32_t drv_index[2]);

/* Finds which entry of the kernel's sensor table drives the sensor on a socket, the way the stock
 * search does: each entry in turn is given the socket, powered, and asked for its chip id. Returns 0
 * and the entry in *index, or -ENODEV when no entry answers. */
int cam_sensor_find(unsigned int socket, uint32_t *index);

/* Sets the socket bitmask that T_OPEN powers and T_CLOSE powers down. */
int cam_sensor_set_current(int fd, uint32_t socket_mask);

/* Selects the sensor clock rate (CAMERA_SENSOR_MCLK_48M or _52M) and switches it on or off. */
int cam_sensor_set_mclk(int fd, int on, uint32_t freq);

/* Powers the selected socket, waits for the module to settle, probes the chip id and writes the
 * sensor's start-up register table. Returns 0, or a positive sensor error code. */
int cam_sensor_power_on(int fd);

/* Closes the sensor and switches the rails off. */
int cam_sensor_power_off(int fd);

/* One feature request; para and para_len are the caller's buffers and stay valid across the call.
 * Non-zero return is a sensor error code (positive) or a negative errno from the ioctl itself. */
int cam_sensor_feature(int fd, unsigned int socket, unsigned int feature_id, void *para,
                       uint32_t *para_len);

/* Reads the sensor's chip id; *chip_id is CAMERA_SENSOR_ID_NONE if no sensor answered. */
int cam_sensor_check_id(int fd, unsigned int socket, uint32_t *chip_id);

/* Reads the 192-byte info and 108-byte resolution blocks of the slot selected by socket. */
int cam_sensor_get_info2(int fd, unsigned int socket, void *info2, void *resolution);

/* Reads the sensor's line and frame length in its current mode. */
int cam_sensor_get_period(int fd, unsigned int socket, uint16_t *line_length,
                          uint16_t *frame_length);

/* Reads the sensor's pixel clock in its current mode. */
int cam_sensor_get_pclk(int fd, unsigned int socket, uint32_t *pclk);

/* Loads a scenario's mode table into the sensor (preview, capture, video...). */
int cam_sensor_set_scenario(int fd, unsigned int socket, unsigned int scenario,
                            struct camera_sensor_window *window,
                            struct camera_sensor_config *config);

/* Sets the exposure time, in lines, and the analogue gain code. */
int cam_sensor_set_shutter(int fd, unsigned int socket, uint32_t shutter);
int cam_sensor_set_gain(int fd, unsigned int socket, uint32_t gain);

/* Asks the kernel how the socket is wired physically (right, left or none). */
int cam_sensor_socket_position(int fd, unsigned int socket, uint32_t *position);

/* Opens /dev/camera-isp, read-write and falling back to read-only as the stock driver layer does;
 * read-only is enough to hold a reference count. Returns a descriptor or -1. */
int cam_isp_open(void);

/* Reference counting of the ISP: CAMERA_ISP_REF_GET/INC/DEC for one of the CAMERA_ISP_REF_ID_*
 * clients. The kernel keeps the count and hands the value back in *value. */
int cam_isp_ref_cnt(int fd, int ctrl, int id, int32_t *value);

/* Records the calling process id for the driver's logs and permission checks. */
int cam_isp_set_user_pid(int fd, uint32_t pid);

/* Resets one block: CAMERA_ISP_CMD_RESET_CAM_P1 and friends. Resetting a block while another client
 * streams resets it for both; the reference count is what keeps clients apart. */
int cam_isp_reset(int fd, int unit);

/* Takes or releases the ISP wake lock. The stock userspace holds it while streaming. */
int cam_isp_wakelock(int fd, int enable);

/* Writes register pairs without the mmap'ed window, which is the path that works before any mapping
 * exists and in the replacement's own tests. */
int cam_isp_write_regs(int fd, const uint32_t *pairs, uint32_t count);

/* Reads register pairs the same way. */
int cam_isp_read_regs(int fd, uint32_t *pairs, uint32_t count);

/* Enqueues, dequeues or inspects pass-1 DMA buffers; see camera_isp_buffer_ctrl. */
int cam_isp_buffer_ctrl(int fd, struct camera_isp_buffer_ctrl *ctrl);

/* Maps one of the register windows the driver hands out; offset is a physical address from
 * camera_isp.h. Returns the mapping, or MAP_FAILED. The mapping is uncached and the kernel keeps no
 * record of it, so a client must unmap what it maps. */
void *cam_isp_map_window(int fd, uint32_t offset, uint32_t length);

/* Registers a name for the interrupt status slot of this client and stores the key the driver
 * allocated in *key. A key below 1 means the driver refused (camera_isp_D1.c:7710-7800). */
int cam_isp_register_irq_key(int fd, const char *name, int32_t *key);

/* Waits for interrupt status bits; the structure carries the type, the bit mask, the timeout in
 * milliseconds and the user slot (camera_isp_D1.c:8044, camera_isp.h holds the layout). */
int cam_isp_wait_irq(int fd, struct camera_isp_wait_irq *irq);

/* Activates or deactivates DMA ports: one byte per _isp_dma_enum_ entry, indexed by
 * CAMERA_ISP_DMA_*. A port that is not activated refuses buffers (camera_isp_D1.c:5292-5306). */
int cam_isp_dma_en(int fd, const uint8_t active[CAMERA_ISP_DMA_MAX]);

/* Closes the descriptor. */
int cam_isp_close(int fd);

#ifdef __cplusplus
}
#endif

#endif /* MTKOSS_CAMERA_H_ */
