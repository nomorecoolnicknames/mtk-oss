// SPDX-License-Identifier: Apache-2.0
/*
 * Kernel ABI of the MediaTek MT6735/MT6737 GPS NMEA loopback driver on the
 * 4.9 kernel. Line references are to
 * drivers/misc/mediatek/connectivity/gps/gps.c (built under CONFIG_MTK_GPS,
 * drivers/misc/mediatek/connectivity/gps/Makefile) and
 * drivers/misc/mediatek/connectivity/gps/stp_chrdev_gps.c (CONFIG_MTK_COMBO_GPS).
 */
#ifndef MTKOSS_GPS_KERNEL_H
#define MTKOSS_GPS_KERNEL_H

/* Character-device and class names (gps.c:976 device_create "gps",
 * gps.c:971 class_create "gpsdrv"). The char device is registered as
 * /dev/gps under class gpsdrv; devtmpfs creates the node from the
 * device_create name. Identical to 3.18 (3.18 cited gps.c:971,976). */
#define GPS_DEVICE_NODE "/dev/gps"
#define GPS_KERNEL_DEVICE_NAME "gps"
#define GPS_KERNEL_CLASS_NAME "gpsdrv"

/* Platform driver name and OF compatible, added relative to the 3.18
 * header: gps.c:57 (GPS_DEVNAME "mt3326-gps"), gps.c:1114 (platform
 * driver .name = GPS_DEVNAME), gps.c:1100-1102 (apgps_of_ids with
 * .compatible = "mediatek,mt3326-gps"). */
#define GPS_KERNEL_PLATFORM_NAME "mt3326-gps"
#define GPS_KERNEL_OF_COMPATIBLE "mediatek,mt3326-gps"

/* Sysfs class path and attributes created on the device
 * (gps.c:704-710 DEVICE_ATTR(pwrctl/suspend/status/state/pwrsave/rdelay),
 * rdelay only under GPS_CONFIGURABLE_RESET_DELAY defined at gps.c:52;
 * created with device_create_file at gps.c:734; class/device at
 * gps.c:971/976). The HAL does not read or write them; they belong to mnld
 * and the chip stream. Identical to 3.18. */
#define GPS_SYSFS_DIR "/sys/class/gpsdrv/gps"
#define GPS_SYSFS_ATTR_PWRCTL "pwrctl"
#define GPS_SYSFS_ATTR_SUSPEND "suspend"
#define GPS_SYSFS_ATTR_STATUS "status"
#define GPS_SYSFS_ATTR_STATE "state"
#define GPS_SYSFS_ATTR_PWRSAVE "pwrsave"
#define GPS_SYSFS_ATTR_RDELAY "rdelay"

/* Shared data buffer of the single gps_data object (gps.c:111-117:
 * struct gps_data { int dat_len; int dat_pos; char dat_buf[4096]; ... };
 * the static instance gps_private at gps.c:171). Identical to 3.18. */
#define GPS_KERNEL_BUFFER_SIZE 4096

/* open() shares one buffer across all opens (gps.c:777-781); read() drains
 * it and returns -EAGAIN when empty with O_NONBLOCK (gps.c:815-818), otherwise
 * sleeps on read_wait (gps.c:820); write() copies at most 4096 bytes
 * (gps.c:870) but sets dat_len to the full count (gps.c:875); poll() is
 * readable and writable while dat_len != 0 and always writable otherwise
 * (gps.c:898-901); ioctl() always returns -ENOIOCTLCMD (gps.c:760-764).
 * Identical behaviour to 3.18. */

/* Attributes are created with mode S_IWUSR | S_IWGRP | S_IRUGO
 * (gps.c:704-710). The /dev/gps node permissions are set by userspace
 * ueventd rules, which are not part of the kernel tree. */

/* The second GPS kernel interface, /dev/stpgps (stp_chrdev_gps.c:511
 * class_create "stpgps", :514 device_create "stpgps", driver name
 * "mtk_stp_GPS_chrdev" at :35, major 191 at :36), is the STP-based GPS
 * char device; its ioctl commands are listed in connectivity_stp.h.
 * Built under CONFIG_MTK_COMBO_GPS (gps/Makefile). */

#endif /* MTKOSS_GPS_KERNEL_H */
