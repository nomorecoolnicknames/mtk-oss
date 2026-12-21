// SPDX-License-Identifier: Apache-2.0
/*
 * MediaTek framework property names and file keys the GPS HAL reads,
 * 4.9 kernel line.
 *
 * Userspace ABI (stock GPS HAL / mnld behaviour,
 * components/gps/SPEC.md sections 3.1, 4.2 and 5.4): Android properties
 * and /data configuration keys are not read by any kernel driver on
 * either kernel line, so no kernel file:line citation exists. Values are
 * carried over unchanged from the 3.18 header; they would be settled by
 * re-analysis of the stock HAL/mnld binaries of the target system image.
 */
#ifndef MTKOSS_GPS_FRAMEWORK_H
#define MTKOSS_GPS_FRAMEWORK_H

/* Combo-chip property polled during init; compared with the known-chip
 * table extracted from the stock HAL (SPEC.md section 3.1). On the 4.9
 * line the value written by the connectivity loader originates from
 * COMBO_IOCTL_GET_SOC_CHIP_ID, which returns 0x0335 on this platform
 * (drivers/misc/mediatek/connectivity/common/conn_soc/mt6735/include/
 * mtk_wcn_consys_hw.h:45-46; see connectivity_detect.h). */
#define GPS_PROP_CHIPID "persist.mtk.wcn.combo.chipid"

/* mnld property whose byte 6 enables forwarding NMEA fixes as message 0x40;
 * the stock HAL treats any value where byte-'0' != 0 as enabled, including
 * a short value whose byte is NUL (SPEC.md section 5.4). Userspace ABI,
 * unchanged from 3.18. */
#define GPS_PROP_MNL "persist.radio.mnl.prop"
#define GPS_PROP_MNL_FORWARD_INDEX 6

/* Debug logging property read by mnld, not by the HAL (SPEC.md section
 * 4.2). Userspace ABI, unchanged from 3.18. */
#define GPS_PROP_DEBUG_LOG "debug.gpsdbglog.enable"

/* Key in /data/misc/gps.conf that selects GNSS mode (SPEC.md section
 * 4.2). Userspace ABI, unchanged from 3.18. */
#define GPS_CONF_GNSS_MODE_KEY "GNSS_MODE"

#endif /* MTKOSS_GPS_FRAMEWORK_H */
