// SPDX-License-Identifier: Apache-2.0
/*
 * MediaTek MT6735/MT6737 mnld socket protocol shared by the HAL and mnld,
 * 4.9 kernel line.
 *
 * This is USERSPACE ABI (GPS HAL <-> mnld daemon IPC): no kernel driver
 * implements or defines these message ids, socket paths or wire sizes on
 * either kernel line, so no kernel file:line citation exists for them.
 * Values are carried over unchanged from the 3.18 header; their origin is
 * components/gps/SPEC.md sections 3, 4, 5.1 and 5.2 (analysis of the stock
 * HAL and mnld binaries). They would be settled by re-analysis of the
 * stock mnld/HAL binaries of the target system image.
 *
 * Kernel-side endpoints that do exist on 4.9 and that mnld uses as its
 * data path: /dev/gps (drivers/misc/mediatek/connectivity/gps/gps.c:976,
 * see gps_kernel.h) and /dev/stpgps
 * (drivers/misc/mediatek/connectivity/gps/stp_chrdev_gps.c:514,
 * see connectivity_stp.h). The only mnld-related constant in the kernel
 * source is a commented-out MNL_RESTART_* enum at gps.c:184-191.
 */
#ifndef MTKOSS_GPS_MNLD_H
#define MTKOSS_GPS_MNLD_H

/* HAL -> mnld messages (SPEC.md section 5.1). Userspace ABI, unchanged
 * from 3.18; not kernel-sourced (see header block). */
#define GPS_MNLD_CMD_INIT 0x00
#define GPS_MNLD_CMD_CLEANUP 0x01
#define GPS_MNLD_CMD_STOP 0x02
#define GPS_MNLD_CMD_START 0x03
#define GPS_MNLD_CMD_RESTART_HOT 0x05
#define GPS_MNLD_CMD_RESTART_WARM 0x06
#define GPS_MNLD_CMD_RESTART_AGPS_COLD 0x07
#define GPS_MNLD_CMD_RESTART_FULL 0x08
#define GPS_MNLD_CMD_RESTART_AGPS 0x09
#define GPS_MNLD_CMD_MEASUREMENT_INIT 0x15
#define GPS_MNLD_CMD_MEASUREMENT_CLOSE 0x16
#define GPS_MNLD_CMD_NAVIGATION_INIT 0x17
#define GPS_MNLD_CMD_NAVIGATION_CLOSE 0x18
#define GPS_MNLD_CMD_EPO_REQUEST 0x34
#define GPS_MNLD_CMD_LOCATION_UPDATE 0x40
#define GPS_MNLD_CMD_INJECT_TIME 0x46
#define GPS_MNLD_CMD_INJECT_LOCATION 0x47
#define GPS_MNLD_CMD_WIFI_CONNECTED 0x4a
#define GPS_MNLD_CMD_AGPS_DATA_CONN_OPEN 0x7d
#define GPS_MNLD_CMD_AGPS_DATA_CONN_FAILED 0x7e
#define GPS_MNLD_CMD_AGPS_DATA_CONN_CLOSED 0x7f
#define GPS_MNLD_CMD_AGPS_RIL_NI_MESSAGE 0x80
#define GPS_MNLD_CMD_NI_RESPOND 0x81
#define GPS_MNLD_CMD_AGPS_RIL_SET_REF_LOCATION 0x82
#define GPS_MNLD_CMD_AGPS_RIL_SET_SET_ID 0x83
#define GPS_MNLD_CMD_AGPS_SET_SERVER 0x84
#define GPS_MNLD_CMD_AGPS_RIL_UPDATE_NETWORK_STATE 0x85
#define GPS_MNLD_CMD_AGPS_RIL_UPDATE_NETWORK_AVAILABILITY 0x86
#define GPS_MNLD_CMD_AGPS_DATA_CONN_OPEN_WITH_APN_IP_TYPE 0x87
#define GPS_MNLD_CMD_AGPS_INSTALL_CERTIFICATES 0x88
#define GPS_MNLD_CMD_AGPS_REVOKE_CERTIFICATES 0x89

/* mnld -> HAL messages (SPEC.md section 5.2). Userspace ABI, unchanged
 * from 3.18; not kernel-sourced. */
#define GPS_MNLD_MSG_EPO_UPDATE_OK 0x36
#define GPS_MNLD_MSG_EPO_UPDATE_FAIL 0x38
#define GPS_MNLD_MSG_MNLD_DIED 0x41
#define GPS_MNLD_MSG_ICON 0x42
#define GPS_MNLD_MSG_REQUEST_UTC 0x48
#define GPS_MNLD_MSG_REQUEST_LOCATION 0x49
#define GPS_MNLD_MSG_MEASUREMENT_DATA 0x76
#define GPS_MNLD_MSG_NAVIGATION_MESSAGE 0x77
#define GPS_MNLD_MSG_NI_NOTIFICATION_UCS2 0xe6
#define GPS_MNLD_MSG_AGPS_DATA_CONN 0xe7
#define GPS_MNLD_MSG_AGPS_DATA_CONN_CLOSED 0xe8
#define GPS_MNLD_MSG_AGPS_RIL_REQUEST_SETID 0xe9
#define GPS_MNLD_MSG_AGPS_RIL_REQUEST_REFLOC 0xea
#define GPS_MNLD_MSG_LOCATION 0xeb
#define GPS_MNLD_MSG_NI_NOTIFICATION_PLAIN 0xec
#define GPS_MNLD_MSG_AGPS_DATA_CONN_V1 0xed

/* Framing and payload sizes (SPEC.md sections 3 and 5). A buffered command
 * is memset to 1024 bytes and sent in full; the receive buffer is 9000.
 * Userspace ABI, unchanged from 3.18; not kernel-sourced. */
#define GPS_MNLD_BUFFER_SIZE 1024
#define GPS_MNLD_MAX_MESSAGE 9000
/* AF_UNIX filesystem sockaddr length is strlen(path) + 3 in the stock HAL
 * (SPEC.md section 4.1). Userspace ABI, unchanged from 3.18. */
#define GPS_MNLD_SOCKADDR_EXTRA 3

#define GPS_MNLD_INJECT_TIME_SIZE 24
#define GPS_MNLD_LOCATION_RECORD_SIZE 32
#define GPS_MNLD_LOCATION_WIRE_SIZE 0x48
#define GPS_MNLD_NAVIGATION_WIRE_SIZE 0x38
#define GPS_MNLD_MEASUREMENT_WIRE_A_SIZE 0x1b80
#define GPS_MNLD_MEASUREMENT_WIRE_B_SIZE 0x44
#define GPS_MNLD_AGPS_SOCKADDR_SIZE 0x80

/* mnld socket and file endpoints the stock HAL uses (SPEC.md section 4).
 * They are the platform default configuration values. Userspace ABI,
 * unchanged from 3.18; not kernel-sourced. */
#define GPS_MNLD_DEFAULT_CONTROL_SOCKET "/data/gps_mnl/hal2mnld"
#define GPS_MNLD_DEFAULT_EVENT_SOCKET "/data/gps_mnl/mnld2hal"
#define GPS_MNLD_DEFAULT_CODEC_SOCKET "/data/misc/codec_sock"
#define GPS_MNLD_DEFAULT_LOCATION_FILE "/data/misc/gps/LOCATION.DAT"
#define GPS_MNLD_DEFAULT_CONF_FILE "/data/misc/gps.conf"
#define GPS_MNLD_DEFAULT_EPO_FILE "/data/misc/gps/EPOHAL.DAT"

/* Socket ownership used by the stock HAL: AID_INET from Android's
 * android_filesystem_config.h; mode 0660 for mnld2hal, 0770 for codec_sock
 * (SPEC.md section 4.1). Userspace constant, unchanged from 3.18. */
#define GPS_MNLD_SOCKET_GID 3003

/* NI notification flag mapping and encodings (SPEC.md section 5.2).
 * Userspace ABI, unchanged from 3.18; not kernel-sourced. */
#define GPS_NI_TYPE 2
#define GPS_NI_TIMEOUT 8
#define GPS_NI_DEFAULT_RESPONSE 3
#define GPS_NI_ENCODING_HEX 3

#endif /* MTKOSS_GPS_MNLD_H */
