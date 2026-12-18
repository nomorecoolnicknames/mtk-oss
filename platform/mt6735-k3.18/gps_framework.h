// SPDX-License-Identifier: Apache-2.0
/*
 * MediaTek framework property names and file keys the GPS HAL reads.
 * Evidence is in components/gps/SPEC.md sections 3.1, 4.2 and 5.4.
 */
#ifndef MTKOSS_GPS_FRAMEWORK_H
#define MTKOSS_GPS_FRAMEWORK_H

/* Combo-chip property polled during init; compared with the known-chip
 * table extracted from the stock HAL (SPEC.md section 3.1). */
#define GPS_PROP_CHIPID "persist.mtk.wcn.combo.chipid"

/* mnld property whose byte 6 enables forwarding NMEA fixes as message 0x40;
 * the stock HAL treats any value where byte-'0' != 0 as enabled, including
 * a short value whose byte is NUL (SPEC.md section 5.4). */
#define GPS_PROP_MNL "persist.radio.mnl.prop"
#define GPS_PROP_MNL_FORWARD_INDEX 6

/* Debug logging property read by mnld, not by the HAL (SPEC.md section 4.2). */
#define GPS_PROP_DEBUG_LOG "debug.gpsdbglog.enable"

/* Key in /data/misc/gps.conf that selects GNSS mode (SPEC.md section 4.2). */
#define GPS_CONF_GNSS_MODE_KEY "GNSS_MODE"

#endif /* MTKOSS_GPS_FRAMEWORK_H */
