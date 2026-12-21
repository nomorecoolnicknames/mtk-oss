// SPDX-License-Identifier: Apache-2.0
/*
 * Platform defaults for the run-time GPS configuration on MT6735/MT6737,
 * 4.9 kernel line.
 * The component reads per-phone overrides from /vendor/etc/mtkoss/gps.conf
 * with common/config; see components/gps/CONFIG.md.
 *
 * The values below derive from gps_mnld.h (userspace HAL <-> mnld ABI,
 * components/gps/SPEC.md sections 3.1, 4 and 4.1) and are not kernel-sourced
 * on either kernel line; they are carried over unchanged from the 3.18
 * header. They would be settled by re-analysis of the stock HAL/mnld
 * binaries of the target system image.
 */
#ifndef MTKOSS_GPS_DEFAULTS_H
#define MTKOSS_GPS_DEFAULTS_H

#include "gps_mnld.h"

/* Endpoint and file paths (SPEC.md section 4). Userspace ABI, unchanged
 * from 3.18. */
#define GPS_DEFAULT_MNLD_CONTROL_SOCKET GPS_MNLD_DEFAULT_CONTROL_SOCKET
#define GPS_DEFAULT_MNLD_EVENT_SOCKET GPS_MNLD_DEFAULT_EVENT_SOCKET
#define GPS_DEFAULT_CODEC_SOCKET GPS_MNLD_DEFAULT_CODEC_SOCKET
#define GPS_DEFAULT_LOCATION_FILE GPS_MNLD_DEFAULT_LOCATION_FILE
#define GPS_DEFAULT_CONF_FILE GPS_MNLD_DEFAULT_CONF_FILE
#define GPS_DEFAULT_EPO_FILE GPS_MNLD_DEFAULT_EPO_FILE

/* Socket ownership group AID_INET (SPEC.md section 4.1). Userspace
 * constant, unchanged from 3.18. */
#define GPS_DEFAULT_INET_GID GPS_MNLD_SOCKET_GID

/* Chip-id property poll during init: up to 21 tries, 200 ms apart, until the
 * returned length is greater than 5 (SPEC.md section 3.1). Userspace HAL
 * behaviour, unchanged from 3.18. Note the polled property value itself
 * comes from the kernel: COMBO_IOCTL_GET_SOC_CHIP_ID returns 0x0335 on
 * this 4.9 platform (see connectivity_detect.h). */
#define GPS_DEFAULT_CHIPID_POLL_COUNT 21
#define GPS_DEFAULT_CHIPID_POLL_INTERVAL_MS 200
#define GPS_DEFAULT_CHIPID_MIN_LENGTH 5

#endif /* MTKOSS_GPS_DEFAULTS_H */
