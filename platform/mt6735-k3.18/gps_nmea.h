// SPDX-License-Identifier: Apache-2.0
/*
 * NMEA parser constants shared by every MT6735/MT6737 GPS HAL.
 * The quirks are specified in components/gps/SPEC.md section 5.4.
 */
#ifndef MTKOSS_GPS_NMEA_H
#define MTKOSS_GPS_NMEA_H

/* Read size and parser limits of the stock HAL. */
#define GPS_HAL_NMEA_READ_SIZE 0x800
#define GPS_NMEA_LINE_MAX 128
#define GPS_NMEA_MAX_FIELDS 24

/* RMC speed is converted from knots by dividing by this double; the stock
 * HAL literal at 0x8cf6 gives 22.4 kn -> 11.53 m/s (SPEC.md section 5.4). */
#define GPS_NMEA_SPEED_DIVISOR 1.942795467

/* The stock legacy GpsSvStatus/GnssSvStatus header had 256 entries; the
 * Android 11 callback still receives size = 8 + 256 * 24 = 0x1808
 * (SPEC.md section 2.3 and section 5.4). Entry stride is the A11 24 bytes. */
#define GPS_FRAMEWORK_GNSS_SV_STATUS_SIZE 0x1808

/* GpsCallbacks sizes accepted by the HAL: 40 (legacy), 44 (stock MTK GNSS
 * layout) and 48 (Android 11) (SPEC.md section 2.3). */
#define GPS_CALLBACKS_SIZE_LEGACY 40
#define GPS_CALLBACKS_SIZE_MTK_GNSS 44
#define GPS_CALLBACKS_SIZE_ANDROID_11 48

/* Satellite numbering rules of the GSA/GSV parser (SPEC.md section 5.4). */
#define GPS_NMEA_QZSS_MIN 193
#define GPS_NMEA_QZSS_MAX 197
#define GPS_NMEA_GLONASS_MIN 65
#define GPS_NMEA_GLONASS_MAX 96
#define GPS_NMEA_BD_OFFSET 200
#define GPS_NMEA_BD_MIN 201
#define GPS_NMEA_BD_MAX 232
#define GPS_NMEA_MAX_PRN 0xe8
#define GPS_NMEA_MAX_SV_BITS 257

/* GpsStatus.size and GpsSvStatus.size are left 0; GpsLocation.size is 0 on
 * the NMEA path and 56 on the 0xeb path; GpsNiNotification.size is 0x1120
 * (SPEC.md section 5.4). */
#define GPS_NI_NOTIFICATION_SIZE 0x1120

#endif /* MTKOSS_GPS_NMEA_H */
