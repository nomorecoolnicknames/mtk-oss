// SPDX-License-Identifier: Apache-2.0
/* STP character devices, 4.9 kernel.
 * Kernel: drivers/misc/mediatek/connectivity/common/conn_soc/linux/pub/
 * (stp_chrdev_bt.c, wmt_chrdev_wifi.c) and
 * drivers/misc/mediatek/connectivity/gps/stp_chrdev_gps.c.
 */
#pragma once

/* stp_chrdev_bt.c:482 (class_create "stpbt"), :485 (device_create "stpbt").
 * 3.18 cited stp_chrdev_bt.c:471. */
#define CONNECTIVITY_STP_BT_DEV "/dev/stpbt"

/* wmt_chrdev_wifi.c:599 (class_create "wmtWifi"), :602 (device_create
 * "wmtWifi"). 3.18 cited wmt_chrdev_wifi.c:596. */
#define CONNECTIVITY_STP_WIFI_DEV "/dev/wmtWifi"

/* CFG_file_lid.h: AP_CFG_RDEB_FILE_BT_ADDR_LID, the NVRAM logical file id
 * of the ap_nvram_btradio_struct Bluetooth address record (SPEC.md section
 * 20). Userspace NVRAM header constant: CFG_file_lid.h is not part of the
 * kernel tree on either line, so there is no kernel file:line citation;
 * the value is carried over from the 3.18 header and would be settled by
 * the CFG_file_lid.h shipped with the stock firmware build. */
#define CONNECTIVITY_BT_ADDR_LID 1

/* stp_chrdev_bt.c:49 (COMBO_IOCTL_FW_ASSERT, handled at :361-371 via
 * mtk_wcn_wmt_assert(WMTDRV_TYPE_BT, arg)). The ioctl commands on
 * /dev/stpbt are raw small integers, not _IOW/_IOR-encoded. */
#define COMBO_IOCTL_FW_ASSERT 2

/* Additional /dev/stpbt commands present in the 4.9 driver but not listed
 * in the 3.18 header: stp_chrdev_bt.c:50-52, handled at :373-378
 * (IC versions returned as the ioctl return value) and :352-360
 * (COMBO_IOC_BT_HWVER copies the WMTHWVER enum to userspace). */
#define COMBO_IOCTL_BT_IC_HW_VER 3
#define COMBO_IOCTL_BT_IC_FW_VER 4
#define COMBO_IOC_BT_HWVER 5

/* Additional /dev/stpgps commands present in the 4.9 driver but not listed
 * in the 3.18 header: stp_chrdev_gps.c:46-51, dispatched in
 * GPS_unlocked_ioctl() at stp_chrdev_gps.c:255-342 (raw commands 0 and 1
 * return -EINVAL at :265-279; COMBO_IOC_D1_EFUSE_GET only reads the efuse
 * under CONFIG_ARCH_MT6735/CONFIG_MACH_MT6735 and logs "not supported"
 * otherwise, :321-333). */
#define COMBO_IOC_GPS_HWVER 6
#define COMBO_IOC_GPS_IC_HW_VERSION 7
#define COMBO_IOC_GPS_IC_FW_VERSION 8
#define COMBO_IOC_D1_EFUSE_GET 9
#define COMBO_IOC_RTC_FLAG 10
#define COMBO_IOC_CO_CLOCK_FLAG 11

/* stp_chrdev_gps.c:511 (class_create "stpgps"), :514 (device_create
 * "stpgps"). 3.18 cited gps/stp_chrdev_gps.c:514; same file, same line. */
#define CONNECTIVITY_STP_GPS_DEV "/dev/stpgps"
