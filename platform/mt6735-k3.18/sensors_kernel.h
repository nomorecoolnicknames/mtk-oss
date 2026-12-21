// SPDX-License-Identifier: Apache-2.0
#ifndef MTK_SENSORS_KERNEL_H
#define MTK_SENSORS_KERNEL_H

/*
 * Kernel ABI for the MediaTek MT6735/MT6737 accelerometer and legacy sensor
 * stack on the 3.18 kernel. Line references are to that kernel tree:
 *   drivers/misc/mediatek/accelerometer/{accel.c,inc/accel.h}
 *   drivers/misc/mediatek/accelerometer/mir3da/mir3da_cust.c
 *   drivers/misc/mediatek/hwmon/{hwmsen/hwmsen_dev.c,include/hwmsensor.h,
 *       include/hwmsen_dev.h}
 *   drivers/char/misc.c, drivers/input/{evdev.c,input.c}
 */

#include <stdint.h>

/*
 * Accelerometer "sensor standard" interface: misc device m_acc_misc
 * (drivers/misc/mediatek/accelerometer/accel.c:550-552,
 * drivers/misc/mediatek/hwmon/include/hwmsensor.h:130) with its attribute
 * group created under /sys/class/misc (accel.c:595-610,656-658;
 * drivers/char/misc.c:208-209).
 */
#define SENSORS_MISC_DIR "/sys/class/misc/m_acc_misc"
#define SENSORS_MISC_DEV "/dev/m_acc_misc"

#define SENSORS_ENABLENODATA_ATTR "/sys/class/misc/m_acc_misc/accenablenodata" /* accel.c:595 */
#define SENSORS_ACTIVE_ATTR "/sys/class/misc/m_acc_misc/accactive"             /* accel.c:596 */
#define SENSORS_DELAY_ATTR "/sys/class/misc/m_acc_misc/accdelay"               /* accel.c:597 */
#define SENSORS_BATCH_ATTR "/sys/class/misc/m_acc_misc/accbatch"               /* accel.c:598 */
#define SENSORS_FLUSH_ATTR "/sys/class/misc/m_acc_misc/accflush"               /* accel.c:599 */
#define SENSORS_DEVNUM_ATTR "/sys/class/misc/m_acc_misc/accdevnum"             /* accel.c:600 */

/* accactive prints acc_data.vender_div (drivers/misc/mediatek/accelerometer/
 * accel.c:337-346); mir3da registers 1000
 * (drivers/misc/mediatek/accelerometer/mir3da/mir3da_cust.c:1602). accdelay's
 * show handler returns 0 bytes (accel.c:382-388). accdevnum prints the input
 * device number (accel.c:390-402). acc_store_active reads "1" or "0" with
 * strncmp (accel.c:320-327). */
#define SENSORS_ACC_DIVISOR 1000
#define SENSORS_ACC_STATUS_MEDIUM 2 /* mir3da_cust.c:1435, hwmsen_dev.h:25 */

/*
 * Device API version the reference stock module of this kernel line declares
 * in its sensors_poll_device_1 (common.version, device offset 0x04). Read
 * from the stock blob, not from the kernel: the CT07 Marshmallow blob
 * declares SENSORS_DEVICE_API_VERSION_1_0 = 0x01000001 (components/sensors/
 * SPEC.md §3). A phone whose stock module declares another version overrides
 * this with the device_api_version key in sensors.conf (CONFIG.md).
 */
#define SENSORS_DEVICE_API_VERSION_DEFAULT 0x01000001

/*
 * Default input-device numbers for the common MT6735 probe order. The evdev
 * node number is the input minor assigned when the driver registers its input
 * device (drivers/input/evdev.c:1188); the sensor drivers expose it in
 * accdevnum (accel.c:390-402) and hwmsensordevnum (hwmsen_dev.c:987). A board
 * whose probe order differs overrides these in sensors.conf (CONFIG.md).
 */
#define SENSORS_DEFAULT_ACCEL_EVENT_NUM 2
#define SENSORS_DEFAULT_HWMSEN_DEVNUM 3
#define SENSORS_DEFAULT_HWMSEN_EVENT_NUM 3

/*
 * Accelerometer input device: drivers/misc/mediatek/accelerometer/accel.c:
 * 560-592 registers it; acc_data_report emits ABS_X/Y/Z, ABS_WHEEL (status),
 * REL_X (ready), REL_HWHEEL/REL_DIAL (timestamp 64-bit halves) and SYN_REPORT
 * (accel.c:666-680; drivers/misc/mediatek/accelerometer/inc/accel.h:40-46).
 * The input core names evdev nodes event<N> (drivers/input/evdev.c:1188).
 */
#define SENSORS_INPUT_EVENT_DIR "/dev/input"
#define SENSORS_INPUT_EVENT_PATH_FMT "/dev/input/event%d"

/* 32-bit ARM input_event layout: include/uapi/linux/input.h:24-29. */
#define SENSORS_INPUT_EVENT_SIZE 16
struct sensors_input_event {
    int32_t tv_sec;
    int32_t tv_usec;
    uint16_t type;
    uint16_t code;
    int32_t value;
};

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(struct sensors_input_event) == SENSORS_INPUT_EVENT_SIZE, "input_event ABI");
#endif

/* Event types: include/uapi/linux/input.h:182-185. */
#define SENSORS_EV_SYN 0x00
#define SENSORS_EV_REL 0x02
#define SENSORS_EV_ABS 0x03

/* Axes used by accel.h:40-46; codes from include/uapi/linux/input.h:805,811,
 * 812,822,823,824,830. */
#define SENSORS_REL_X 0x00
#define SENSORS_REL_HWHEEL 0x06
#define SENSORS_REL_DIAL 0x07
#define SENSORS_ABS_X 0x00
#define SENSORS_ABS_Y 0x01
#define SENSORS_ABS_Z 0x02
#define SENSORS_ABS_WHEEL 0x08

/*
 * Legacy hwmsen interface, built when CONFIG_MTK_SENSOR_SUPPORT=y: misc device
 * hwmsensor (drivers/misc/mediatek/hwmon/hwmsen/hwmsen_dev.c:1293-1296;
 * drivers/misc/mediatek/hwmon/include/hwmsensor.h:124-125) and its attributes
 * (hwmsen_dev.c:982-987,1303). The accelerometer HAL probes it before using
 * the interface above.
 */
#define SENSORS_HWMSEN_DEV "/dev/hwmsensor"
#define SENSORS_HWMSEN_MISC_DIR "/sys/class/misc/hwmsensor"
#define SENSORS_HWMSEN_HWMDEV_ATTR "/sys/class/misc/hwmsensor/hwmdev" /* hwmsen_dev.c:982 */
#define SENSORS_HWMSEN_ACTIVE_ATTR "/sys/class/misc/hwmsensor/active" /* hwmsen_dev.c:983 */
#define SENSORS_HWMSEN_DELAY_ATTR "/sys/class/misc/hwmsensor/delay"   /* hwmsen_dev.c:984 */
#define SENSORS_HWMSEN_WAKE_ATTR "/sys/class/misc/hwmsensor/wake"     /* hwmsen_dev.c:985 */
#define SENSORS_HWMSEN_TRACE_ATTR "/sys/class/misc/hwmsensor/trace"   /* hwmsen_dev.c:986 */
#define SENSORS_HWMSEN_DEVNUM_ATTR \
    "/sys/class/misc/hwmsensor/hwmsensordevnum" /* hwmsen_dev.c:987 */

/* hwmsen input device events: hwmsensor.h:233-234, hwmsen_dev.c:413-414. */
#define SENSORS_HWMSEN_EVENT_SENSOR 0x01
#define SENSORS_HWMSEN_EVENT_SENSOR_EXT 0x02

#endif /* MTK_SENSORS_KERNEL_H */
