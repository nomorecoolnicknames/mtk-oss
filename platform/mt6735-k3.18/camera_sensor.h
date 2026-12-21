// SPDX-License-Identifier: Apache-2.0
/*
 * Image sensor control ABI of the MT6735/MT6737 family on the MediaTek 3.18 kernel, for a 32-bit
 * userspace on an arm64 kernel (CONFIG_COMPAT=y). Every value cites the kernel source line it
 * comes from; the kernel tree is drivers/misc/mediatek/imgsensor.
 *
 * The driver is a kernel-side I2C proxy: userspace does not talk to the sensor itself, it asks this
 * driver to power the module, probe the chip id, load a mode and set exposure/gain.
 */
#ifndef MTKOSS_CAMERA_SENSOR_H
#define MTKOSS_CAMERA_SENSOR_H

#include <stdint.h>

/* Character devices, one per camera socket group. CAMERA_HW_DRVNAME1/2 at
 * imgsensor/src/mt6735/kd_sensorlist.c:79-80; created by device_create at :3049 (class "sensordrv",
 * :3043) and :3248 (class "sensordrv2", :3242). Both share g_stCAMERA_HW_fops (:2986) and
 * g_stCAMERA_HW_fops0 (:3179), and therefore the same ioctl handlers and the same sensor state. */
#define CAMERA_SENSOR_NODE_MAIN "/dev/kd_camera_hw"
#define CAMERA_SENSOR_NODE_SUB2 "/dev/kd_camera_hw_bus2"

/* Major is allocated dynamically (alloc_chrdev_region, kd_sensorlist.c:3005 and :3201); the
 * MKDEV(250,0) initialiser at :187 is overwritten before the node is created. */
#define CAMERA_SENSOR_MAGIC 'i' /* kd_imgsensor.h:16 */

/*
 * Ioctl numbers as a 32-bit caller computes them: (dir << 30) | (size << 16) | ('i' << 8) | nr.
 * The size field is sizeof() of the argument structure *in the 32-bit process*, which is what the
 * compat layer compares and copies (kd_sensorlist.c:2633-2790).
 */
#define CAMERA_SENSOR_IOCTL_OPEN 0x00006900u      /* _IO('i',0),  KDIMGSENSORIOC_T_OPEN */
#define CAMERA_SENSOR_IOCTL_GETINFO 0xc0186905u   /* _IOWR('i',5),  24-byte struct */
#define CAMERA_SENSOR_IOCTL_GETRESOLUTION2 0xc008690au /* _IOWR('i',10), 8-byte struct */
#define CAMERA_SENSOR_IOCTL_FEATURE 0xc010690fu  /* _IOWR('i',15), 16-byte struct */
#define CAMERA_SENSOR_IOCTL_CONTROL 0xc0106914u  /* _IOWR('i',20), 16-byte struct */
#define CAMERA_SENSOR_IOCTL_CLOSE 0x00006919u     /* _IO('i',25), KDIMGSENSORIOC_T_CLOSE */
#define CAMERA_SENSOR_IOCTL_CHECK_ALIVE 0x0000691eu /* _IO('i',30) */
#define CAMERA_SENSOR_IOCTL_SET_DRIVER 0xc0086923u /* _IOWR('i',35), 8-byte struct */
#define CAMERA_SENSOR_IOCTL_SOCKET_POS 0xc0046928u /* _IOWR('i',40), u32 */
#define CAMERA_SENSOR_IOCTL_SET_I2CBUS 0xc004692du /* _IOWR('i',45), u32 */
#define CAMERA_SENSOR_IOCTL_RELEASE_I2C 0x00006932u /* _IO('i',50) */
#define CAMERA_SENSOR_IOCTL_SHUTTER_DONE 0xc0046937u /* _IOWR('i',55), u32 */
#define CAMERA_SENSOR_IOCTL_SET_MCLK 0xc008693cu /* _IOWR('i',60), 8-byte struct */
#define CAMERA_SENSOR_IOCTL_GETINFO2 0xc00c6941u /* _IOWR('i',65), 12-byte struct */
#define CAMERA_SENSOR_IOCTL_SET_CURRENT 0xc0046946u /* _IOWR('i',70), u32 */
#define CAMERA_SENSOR_IOCTL_SET_GPIO 0xc010694bu /* _IOWR('i',75), 16-byte struct */

/* _IOWR('i',10,ACDK_SENSOR_RESOLUTION_INFO_STRUCT) = 0xc06c690a is defined in the header
 * (kd_imgsensor.h:57) but has no case in either ioctl switch (kd_sensorlist.c:2841-2902 and
 * :2749-2752), so a caller gets ENOTTY. Use GETRESOLUTION2. */

/* Argument structures, ARM32 layout. enum is 4 bytes (AAPCS, no -fshort-enums). */

/* ACDK_SENSOR_FEATURECONTROL_STRUCT, 16 bytes (kd_imgsensor_define.h:789-794). pFeatureParaLen is
 * in/out: in is the buffer size, out the length the driver used. */
struct camera_sensor_feature {
    uint32_t invoke_camera; /* CAMERA_DUAL_CAMERA_SENSOR_ENUM */
    uint32_t feature_id;    /* ACDK_SENSOR_FEATURE_ENUM */
    uint32_t para;          /* MUINT8*: user buffer */
    uint32_t para_len;      /* MUINT32*: user u32, in/out */
};

/* ACDK_SENSOR_CONTROL_STRUCT, 16 bytes (kd_imgsensor_define.h:796-801). */
struct camera_sensor_control {
    uint32_t invoke_camera;
    uint32_t scenario_id; /* MSDK_SCENARIO_ID_ENUM */
    uint32_t image_window; /* ACDK_SENSOR_EXPOSURE_WINDOW_STRUCT*, 20 bytes */
    uint32_t sensor_config; /* ACDK_SENSOR_CONFIG_STRUCT*, 56 bytes */
};

/* SENSOR_DRIVER_INDEX_STRUCT, 8 bytes (kd_imgsensor_define.h:1057-1059). Each word encodes one
 * socket and one entry of the kernel's sensor table: socket in bits 31:16, index in bits 15:0
 * (kd_sensorlist.c:1086-1088, masks at kd_imgsensor_define.h:961-963). Socket NONE (0) leaves the
 * driver slot empty. */
struct camera_sensor_driver_index {
    uint32_t drv_index[2];
};

/* IMAGESENSOR_GETINFO_STRUCT, 12 bytes (kd_imgsensor_define.h:783-787). SensorId is an input: it
 * selects which of the two kernel driver slots answers, DUAL_CAMERA_MAIN_SENSOR (1) for slot 0 and
 * anything else for slot 1 (kd_sensorlist.c:1604-1608). */
struct camera_sensor_getinfo2 {
    uint32_t sensor_dev;    /* in: 1 = main slot, other = second slot */
    uint32_t info;          /* out: ACDK_SENSOR_INFO2_STRUCT*, 192 bytes */
    uint32_t resolution;    /* out: ACDK_SENSOR_RESOLUTION_INFO_STRUCT*, 108 bytes */
};

/* ACDK_SENSOR_MCLK_STRUCT, 8 bytes (kd_imgsensor_define.h:640-643). */
struct camera_sensor_mclk {
    uint8_t on;      /* +0, 1 = on, 0 = off */
    uint8_t pad[3];
    uint32_t freq;   /* +4, CAMERA_SENSOR_MCLK_48M (1) or CAMERA_SENSOR_MCLK_52M (2) */
};
#define CAMERA_SENSOR_MCLK_48M 1u /* ACKD_SENSOR_MCLK_ENUM, kd_imgsensor_define.h:635-638 */
#define CAMERA_SENSOR_MCLK_52M 2u

/* Socket selectors (CAMERA_DUAL_CAMERA_SENSOR_ENUM, kd_camera_feature.h:26-35). The same numbers
 * are the bit values SET_CURRENT_SENSOR expects: bit 0 main, bit 1 sub, bit 2 main_2
 * (kd_sensorlist.c:719). */
#define CAMERA_SENSOR_SOCKET_NONE 0u
#define CAMERA_SENSOR_SOCKET_MAIN 1u
#define CAMERA_SENSOR_SOCKET_SUB 2u
#define CAMERA_SENSOR_SOCKET_MAIN2 4u

/* Scenario ids (MSDK_SCENARIO_ID_ENUM, kd_imgsensor_define.h:60-77). */
#define CAMERA_SENSOR_SCENARIO_PREVIEW 0u
#define CAMERA_SENSOR_SCENARIO_CAPTURE 1u
#define CAMERA_SENSOR_SCENARIO_VIDEO 2u
#define CAMERA_SENSOR_SCENARIO_HIGH_SPEED 3u
#define CAMERA_SENSOR_SCENARIO_SLIM_VIDEO 9u

/* The feature ids a preview path uses (ACDK_SENSOR_FEATURE_ENUM, kd_imgsensor_define.h:100-195;
 * base SENSOR_FEATURE_START = 3000). */
#define CAMERA_SENSOR_FEATURE_GET_PERIOD 3002u       /* out: u16 line_length, u16 frame_length */
#define CAMERA_SENSOR_FEATURE_GET_PIXEL_CLOCK 3003u  /* out: u32 pclk */
#define CAMERA_SENSOR_FEATURE_SET_ESHUTTER 3004u     /* in: u32, low 16 bits used */
#define CAMERA_SENSOR_FEATURE_SET_GAIN 3006u         /* in: u32, low 16 bits used */
#define CAMERA_SENSOR_FEATURE_CHECK_SENSOR_ID 3040u  /* out: u32 chip id, 0xffffffff if absent */
#define CAMERA_SENSOR_FEATURE_SET_TEST_PATTERN 3042u /* in: u32 boolean */
#define CAMERA_SENSOR_FEATURE_GET_CROP_INFO 3080u    /* in/out: {u32 scenario, u32 ptr}, 32 bytes */

/* Return values. Role: ioctl() returns these *positive* codes for sensor failures, not -1
 * (kd_sensorlist.c:2097 returns the driver's code), and -1/errno for its own errors. */
#define CAMERA_SENSOR_OK 0u
#define CAMERA_SENSOR_ERR_INVALID_SCENARIO 4u /* kd_imgsensor_errcode.h */
#define CAMERA_SENSOR_ERR_INVALID_PARA 7u
#define CAMERA_SENSOR_ERR_POWER_ON 15u
#define CAMERA_SENSOR_ERR_CONNECT 16u
#define CAMERA_SENSOR_ERR_NOT_IMPLEMENTED 17u
#define CAMERA_SENSOR_ID_NONE 0xffffffffu
/* Entries in the kernel's sensor table (MAX_NUM_OF_SUPPORT_SENSOR, kd_imgsensor_define.h:91). */
#define CAMERA_SENSOR_MAX_DRIVERS 16u

/* Socket position answers for IOCTL_SOCKET_POS (IMGSENSOR_SOCKET_POS_ENUM,
 * kd_imgsensor_define.h:1065-1068; mapping at kd_sensorlist.c:1150-1169). */
#define CAMERA_SENSOR_POS_NONE 0xffffffffu
#define CAMERA_SENSOR_POS_RIGHT 1u
#define CAMERA_SENSOR_POS_LEFT 2u

#endif /* MTKOSS_CAMERA_SENSOR_H */
