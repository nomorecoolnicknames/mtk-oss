// SPDX-License-Identifier: Apache-2.0
#ifndef MTKOSS_FGAUGE_KERNEL_H
#define MTKOSS_FGAUGE_KERNEL_H

/*
 * Kernel ABI for MediaTek's userspace fuel-gauge daemon on MT6735/MT6737
 * with the 3.18 kernel.  Line references are to that kernel tree:
 *   drivers/power/mediatek/battery_meter_fg_20.c
 *   drivers/misc/mediatek/include/mt-plat/battery_meter.h
 *   drivers/char/mem.c, kernel/printk/printk.c
 */

#include <stdint.h>

/*
 * NETLINK_FGD protocol number (battery_meter_fg_20.c:63).  The kernel socket
 * is created only at battery_meter_fg_20.c:4298, and
 * drivers/power/mediatek/Makefile:7-11 compiles that file only for
 * CONFIG_MTK_HAFG_20.
 */
#define FGAUGE_NETLINK_PROTOCOL 26

/* drivers/misc/mediatek/include/mt-plat/battery_meter.h:23-31. */
#define FGAUGE_NL_MSG_HDR_LEN 12
#define FGAUGE_NL_MSG_MAX_LEN 9200

struct fgauge_nl_msg_t {
    uint32_t fgd_cmd;
    uint32_t fgd_data_len;
    uint32_t fgd_ret_data_len;
    char fgd_data[FGAUGE_NL_MSG_MAX_LEN];
};

_Static_assert(sizeof(struct fgauge_nl_msg_t) == FGAUGE_NL_MSG_HDR_LEN + FGAUGE_NL_MSG_MAX_LEN,
               "fgd_nl_msg_t ABI");

/*
 * /dev/kmsg is memory char device minor 11, created 0644 by the kernel
 * (drivers/char/mem.c:826,842).  A write returns the byte count it was given
 * (kernel/printk/printk.c:659-706); the device has no ioctl or mmap.
 */
#define FGAUGE_KMSG_DEVICE "/dev/kmsg"

/*
 * Platform device and attributes of the HAFG_20 fuel-gauge driver:
 * the device name is "battery_meter" (battery_meter_fg_20.c:3423-3424,
 * :4279; battery_meter.c:4747-4750, :4772), and the two attributes are
 * created by device_create_file at battery_meter_fg_20.c:3205-3206
 * (DEVICE_ATTR at :3078, :3105).  The driver is not built without
 * CONFIG_MTK_HAFG_20.
 */
#define FGAUGE_BATTERY_METER_DIR "/sys/devices/platform/battery_meter/"
#define FGAUGE_DAEMON_LOG_LEVEL_ATTR FGAUGE_BATTERY_METER_DIR "FG_daemon_log_level"
#define FGAUGE_DAEMON_DISABLE_ATTR FGAUGE_BATTERY_METER_DIR "FG_daemon_disable"

/*
 * Platform defaults for the per-phone keys documented in
 * components/fgauge/CONFIG.md.  The kernel baseline is used unless the
 * phone's fgauge.conf overrides it.
 *
 * A phone whose kernel enables CONFIG_MTK_HAFG_20 gets the NETLINK_FGD
 * socket and the two FG_daemon_* attributes; the family default is a kernel
 * without HAFG_20 (drivers/power/mediatek/Makefile:7-11).
 */
#define FGAUGE_DEFAULT_HAS_NETLINK_FGD 0
#define FGAUGE_DEFAULT_HAS_DAEMON_ATTRS 0

/*
 * /dev/kmsg is created with mode 0644 owned by root:root
 * (drivers/char/mem.c:842), so the system-uid fuelgauged service cannot
 * write it unless the phone's init script changes its permissions.
 */
#define FGAUGE_DEFAULT_KMSG_WRITABLE 0

#endif /* MTKOSS_FGAUGE_KERNEL_H */
