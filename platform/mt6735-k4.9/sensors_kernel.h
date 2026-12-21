// SPDX-License-Identifier: Apache-2.0
#ifndef MTK_SENSORS_KERNEL_H
#define MTK_SENSORS_KERNEL_H

/*
 * Kernel ABI for the MediaTek MT6735/MT6737 accelerometer and legacy sensor
 * stack on the 4.9 kernel. Line references are to that kernel tree:
 *   drivers/misc/mediatek/accelerometer/{accel.c,accel_factory.c,inc/accel.h}
 *   drivers/misc/mediatek/accelerometer/mc3410-new/mc3410.c
 *   drivers/misc/mediatek/hwmon/{hwmsen/hwmsen_dev.c,include/hwmsensor.h,
 *       include/hwmsen_dev.h}
 *   drivers/input/{evdev.c,input-compat.h}
 *   include/uapi/linux/{input.h,input-event-codes.h}
 *
 * Build config (arch/arm64/configs/m5c_defconfig): CONFIG_MTK_SENSOR_SUPPORT=y
 * (:1393) with CONFIG_MTK_SENSORS_1_0 not set (:1394) selects the legacy
 * hwmsen stack (drivers/misc/mediatek/hwmon/Makefile:1-2), and
 * CONFIG_MTK_MC3410_NEW=y (:1450) makes mc3410-new the only accelerometer
 * chip driver (drivers/misc/mediatek/accelerometer/Makefile:7-10). The 3.18
 * mir3da driver has no equivalent in this tree.
 */

#include <stdint.h>

/*
 * Accelerometer "sensor standard" interface: misc device m_acc_misc
 * (name from drivers/misc/mediatek/hwmon/include/hwmsensor.h:130, registered
 * in acc_misc_init at drivers/misc/mediatek/accelerometer/accel.c:545-553)
 * with its attribute group created under the misc device's kobject, i.e.
 * /sys/class/misc/m_acc_misc (accel.c:656, inside acc_register_control_path
 * at accel.c:632-658; misc class created at drivers/char/misc.c:284).
 */
#define SENSORS_MISC_DIR "/sys/class/misc/m_acc_misc"
#define SENSORS_MISC_DEV "/dev/m_acc_misc"

#define SENSORS_ENABLENODATA_ATTR "/sys/class/misc/m_acc_misc/accenablenodata" /* accel.c:595 */
#define SENSORS_ACTIVE_ATTR "/sys/class/misc/m_acc_misc/accactive"             /* accel.c:596 */
#define SENSORS_DELAY_ATTR "/sys/class/misc/m_acc_misc/accdelay"               /* accel.c:597 */
#define SENSORS_BATCH_ATTR "/sys/class/misc/m_acc_misc/accbatch"               /* accel.c:598 */
#define SENSORS_FLUSH_ATTR "/sys/class/misc/m_acc_misc/accflush"               /* accel.c:599 */
#define SENSORS_DEVNUM_ATTR "/sys/class/misc/m_acc_misc/accdevnum"             /* accel.c:600 */

/* accactive prints acc_data.vender_div (accel.c:337-345); the mc3410-new
 * chip driver registers vender_div = 1000
 * (drivers/misc/mediatek/accelerometer/mc3410-new/mc3410.c:3565; 3.18 cited
 * mir3da_cust.c:1602, a driver that does not exist on k4.9). accdelay's show
 * handler returns 0 bytes (accel.c:382-388). accdevnum prints the input
 * device number (accel.c:390-402). acc_store_active reads "1" or "0" with
 * strncmp (accel.c:307-332, strncmp at :320,:324). */
#define SENSORS_ACC_DIVISOR 1000
#define SENSORS_ACC_STATUS_MEDIUM 2 /* drivers/misc/mediatek/hwmon/include/hwmsen_dev.h:25
                                      * (SENSOR_STATUS_ACCURACY_MEDIUM; status enum at :23-26) */

/*
 * Device API version the reference stock module of this kernel line declares
 * in its sensors_poll_device_1 (common.version, device offset 0x04). Read
 * from the stock blob, not from the kernel: the Meizu M5c Nougat blob
 * declares SENSORS_DEVICE_API_VERSION_1_3 = 0x01030001 (components/sensors/
 * SPEC.md §3) so that the sensors@1.0 service wrapper accepts it
 * (hardware/interfaces/sensors/1.0/default/Sensors.cpp:98). A phone whose
 * stock module declares another version overrides this with the
 * device_api_version key in sensors.conf (CONFIG.md).
 */
#define SENSORS_DEVICE_API_VERSION_DEFAULT 0x01030001

/*
 * Default input-device numbers for the common probe order. These are NOT
 * fixed by the kernel source: evdev minors are assigned dynamically when each
 * driver calls input_register_device (accel.c:585 for m_acc_input,
 * hwmsen_dev.c:1299 for hwmdata) and the input core names the evdev node
 * event<N> (drivers/input/evdev.c:1401). A board whose probe order differs
 * overrides these in sensors.conf (CONFIG.md); read the real number from
 * accdevnum (accel.c:390-402) or hwmsensordevnum (hwmsen_dev.c:985-992).
 */
#define SENSORS_DEFAULT_ACCEL_EVENT_NUM 2
#define SENSORS_DEFAULT_HWMSEN_DEVNUM 3
#define SENSORS_DEFAULT_HWMSEN_EVENT_NUM 3

/*
 * Accelerometer input device "m_acc_input" (name from hwmsensor.h:129):
 * acc_input_init registers it (accel.c:560-592, capabilities at :571-577);
 * acc_data_report emits ABS_X/Y/Z, ABS_WHEEL (status), REL_X (update),
 * REL_HWHEEL/REL_DIAL (timestamp 64-bit halves) and SYN_REPORT
 * (accel.c:666-681, reports at :673-680; event-code macros in
 * drivers/misc/mediatek/accelerometer/inc/accel.h:47-53). accel.h:54 also
 * defines EVENT_TYPE_ACCEL_DIV = ABS_GAS (0x09), new versus 3.18, but
 * acc_data_report never emits it. The input core names evdev nodes event<N>
 * (drivers/input/evdev.c:1401).
 */
#define SENSORS_INPUT_EVENT_DIR "/dev/input"
#define SENSORS_INPUT_EVENT_PATH_FMT "/dev/input/event%d"

/*
 * input_event layout. The kernel is aarch64 (CONFIG_ARM64=y,
 * arch/arm64/configs/m5c_defconfig:5) with CONFIG_COMPAT=y (:513), so two
 * layouts exist:
 *  - native 64-bit: struct input_event with a 64-bit struct timeval,
 *    24 bytes total (include/uapi/linux/input.h:25-29);
 *  - 32-bit compat: struct input_event_compat with 32-bit time fields,
 *    16 bytes total (drivers/input/input-compat.h:20-25), which is what
 *    evdev hands to 32-bit processes (input_event_size() at
 *    drivers/input/input-compat.h:56-59).
 * SENSORS_INPUT_EVENT_SIZE and struct sensors_input_event describe the
 * 16-byte compat layout, unchanged from 3.18 where the whole kernel was
 * 32-bit; a 64-bit consumer must use the 24-byte native layout instead.
 */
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

/* Event types: include/uapi/linux/input-event-codes.h:37,39,40 (in 4.9 these
 * moved out of input.h, which only includes input-event-codes.h at
 * include/uapi/linux/input.h:19; 3.18 cited input.h:182-185). */
#define SENSORS_EV_SYN 0x00
#define SENSORS_EV_REL 0x02
#define SENSORS_EV_ABS 0x03

/* Axes used by accel.h:47-53; codes from include/uapi/linux/
 * input-event-codes.h:696,702,703,713,714,715,721 (3.18 cited input.h). */
#define SENSORS_REL_X 0x00
#define SENSORS_REL_HWHEEL 0x06
#define SENSORS_REL_DIAL 0x07
#define SENSORS_ABS_X 0x00
#define SENSORS_ABS_Y 0x01
#define SENSORS_ABS_Z 0x02
#define SENSORS_ABS_WHEEL 0x08

/*
 * Legacy hwmsen interface, built when CONFIG_MTK_SENSOR_SUPPORT=y
 * (drivers/misc/mediatek/hwmon/Makefile:1-2): misc device hwmsensor (name
 * from drivers/misc/mediatek/hwmon/include/hwmsensor.h:124-125, registered
 * at drivers/misc/mediatek/hwmon/hwmsen/hwmsen_dev.c:1307-1309) and its
 * attributes (hwmsen_dev.c:995-1000). The accelerometer HAL probes it before
 * using the interface above.
 */
#define SENSORS_HWMSEN_DEV "/dev/hwmsensor"
#define SENSORS_HWMSEN_MISC_DIR "/sys/class/misc/hwmsensor"
#define SENSORS_HWMSEN_HWMDEV_ATTR "/sys/class/misc/hwmsensor/hwmdev" /* hwmsen_dev.c:995 */
#define SENSORS_HWMSEN_ACTIVE_ATTR "/sys/class/misc/hwmsensor/active" /* hwmsen_dev.c:996 */
#define SENSORS_HWMSEN_DELAY_ATTR "/sys/class/misc/hwmsensor/delay"   /* hwmsen_dev.c:997 */
#define SENSORS_HWMSEN_WAKE_ATTR "/sys/class/misc/hwmsensor/wake"     /* hwmsen_dev.c:998 */
#define SENSORS_HWMSEN_TRACE_ATTR "/sys/class/misc/hwmsensor/trace"   /* hwmsen_dev.c:999 */
#define SENSORS_HWMSEN_DEVNUM_ATTR \
    "/sys/class/misc/hwmsensor/hwmsensordevnum" /* hwmsen_dev.c:1000 */

/* hwmsen input device events: hwmsensor.h:233-234, reported as REL events on
 * the "hwmdata" input device (hwmsen_dev.c:426-427, capabilities at
 * :1296-1297). */
#define SENSORS_HWMSEN_EVENT_SENSOR 0x01
#define SENSORS_HWMSEN_EVENT_SENSOR_EXT 0x02

#endif /* MTK_SENSORS_KERNEL_H */
