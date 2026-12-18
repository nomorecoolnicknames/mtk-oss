// SPDX-License-Identifier: Apache-2.0
/* STP character devices.  Kernel: drivers/misc/mediatek/connectivity/common/conn_soc/linux/pub/ */
#pragma once

/* stp_chrdev_bt.c:471 (device_create "stpbt") */
#define CONNECTIVITY_STP_BT_DEV "/dev/stpbt"

/* wmt_chrdev_wifi.c:596 (device_create "wmtWifi") */
#define CONNECTIVITY_STP_WIFI_DEV "/dev/wmtWifi"

/* CFG_file_lid.h: AP_CFG_RDEB_FILE_BT_ADDR_LID, the NVRAM logical file id
 * of the ap_nvram_btradio_struct Bluetooth address record (SPEC.md section
 * 20). */
#define CONNECTIVITY_BT_ADDR_LID 1

/* stp_chrdev_bt.c:49 (COMBO_IOCTL_FW_ASSERT, used by mtk_set_fw_assert) */
#define COMBO_IOCTL_FW_ASSERT 2

/* gps/stp_chrdev_gps.c:514 (device_create "stpgps") */
#define CONNECTIVITY_STP_GPS_DEV "/dev/stpgps"
