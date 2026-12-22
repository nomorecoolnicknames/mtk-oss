// SPDX-License-Identifier: Apache-2.0
#ifndef MTKOSS_FGAUGE_KERNEL_H
#define MTKOSS_FGAUGE_KERNEL_H

/*
 * Kernel ABI for MediaTek's userspace fuel-gauge daemon on MT6735/MT6737
 * with the 4.9 kernel.  Line references are to that kernel tree:
 *   drivers/power/supply/mediatek/battery_meter_fg_20.c
 *   drivers/misc/mediatek/include/mt-plat/battery_meter.h
 *   drivers/char/mem.c, kernel/printk/printk.c
 */

#include <stdint.h>

/*
 * NETLINK_FGD protocol number (battery_meter_fg_20.c:82).  The socket is
 * created at battery_meter_fg_20.c:5913, or at battery/mtk_battery.c:3721 for
 * the newer gauge.  drivers/power/supply/mediatek/Makefile builds the first for
 * CONFIG_MTK_GAUGE_VERSION=20 and the second for 30.  With version 10 (Meizu
 * M5c) battery_meter.c computes the charge in the kernel and there is no
 * socket.
 */
#define FGAUGE_NETLINK_PROTOCOL 26

/* drivers/misc/mediatek/include/mt-plat/battery_meter.h:36-44. */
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
 * (drivers/char/mem.c:854).  A write returns the byte count it was given, also
 * when it is dropped by the rate limit (devkmsg_write, kernel/printk/printk.c);
 * the device has no ioctl or mmap.
 */
#define FGAUGE_KMSG_DEVICE "/dev/kmsg"

/*
 * Platform device and attributes of the version 20 fuel-gauge driver: the
 * device name is "battery_meter" (battery_meter_fg_20.c:4886, :4898), the two
 * attributes are created at :4657-4658 (DEVICE_ATTR at :4491, :4518).
 */
#define FGAUGE_BATTERY_METER_DIR "/sys/devices/platform/battery_meter/"
#define FGAUGE_DAEMON_LOG_LEVEL_ATTR FGAUGE_BATTERY_METER_DIR "FG_daemon_log_level"
#define FGAUGE_DAEMON_DISABLE_ATTR FGAUGE_BATTERY_METER_DIR "FG_daemon_disable"

/*
 * Platform defaults for the per-phone keys documented in
 * components/fgauge/CONFIG.md.  The kernel baseline is used unless the
 * phone's fgauge.conf overrides it.
 *
 * A phone whose kernel has gauge version 20 gets the NETLINK_FGD socket and
 * the two FG_daemon_* attributes; the default is version 10, without them.
 */
#define FGAUGE_DEFAULT_HAS_NETLINK_FGD 0
#define FGAUGE_DEFAULT_HAS_DAEMON_ATTRS 0

/*
 * /dev/kmsg is created with mode 0644 owned by root:root
 * (drivers/char/mem.c:854), so the system-uid fuelgauged service cannot
 * write it unless the phone's init script changes its permissions.
 */
#define FGAUGE_DEFAULT_KMSG_WRITABLE 0

#endif /* MTKOSS_FGAUGE_KERNEL_H */
