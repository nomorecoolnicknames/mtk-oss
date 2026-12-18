// SPDX-License-Identifier: Apache-2.0
/*
 * Kernel ABI of the MediaTek MT6735/MT6737 GPS NMEA loopback driver on the
 * 3.18 kernel. Line references are to
 * drivers/misc/mediatek/connectivity/gps/gps.c.
 */
#ifndef MTKOSS_GPS_KERNEL_H
#define MTKOSS_GPS_KERNEL_H

/* Platform device and character-device names (gps.c:57, gps.c:971,976).
 * The char device is registered as /dev/gps under class gpsdrv. */
#define GPS_DEVICE_NODE "/dev/gps"
#define GPS_KERNEL_DEVICE_NAME "gps"
#define GPS_KERNEL_CLASS_NAME "gpsdrv"

/* Sysfs class path and attributes created on the device (gps.c:704-710,
 * gps.c:971-976). The HAL does not read or write them; they belong to mnld
 * and the chip stream. */
#define GPS_SYSFS_DIR "/sys/class/gpsdrv/gps"
#define GPS_SYSFS_ATTR_PWRCTL "pwrctl"
#define GPS_SYSFS_ATTR_SUSPEND "suspend"
#define GPS_SYSFS_ATTR_STATUS "status"
#define GPS_SYSFS_ATTR_STATE "state"
#define GPS_SYSFS_ATTR_PWRSAVE "pwrsave"
#define GPS_SYSFS_ATTR_RDELAY "rdelay"

/* Shared data buffer of the single gps_data object (gps.c:111-115). */
#define GPS_KERNEL_BUFFER_SIZE 4096

/* open() shares one buffer across all opens (gps.c:777-782); read() drains
 * it and returns -EAGAIN when empty with O_NONBLOCK (gps.c:815-840); write()
 * replaces the buffer and sets dat_len to count (gps.c:870-877); poll() is
 * readable only while dat_len != 0 (gps.c:896-901); ioctl() always returns
 * -ENOIOCTLCMD (gps.c:760-764). */

/* Attributes are created with mode S_IWUSR | S_IWGRP | S_IRUGO
 * (gps.c:704-710); /dev/gps is 0660 gps:system in ueventd.mt6735.rc:31. */

#endif /* MTKOSS_GPS_KERNEL_H */
