// SPDX-License-Identifier: Apache-2.0
/*
 * Per-phone GPS values loaded from /vendor/etc/mtkoss/gps.conf with
 * common/config; missing keys take the platform defaults in
 * platform/mt6735-k3.18/gps_defaults.h (components/gps/CONFIG.md).
 */
#ifndef MTKOSS_GPS_CONFIG_H
#define MTKOSS_GPS_CONFIG_H

#define GPS_CONFIG_PATH_MAX 256

struct gps_config {
    char mnld_control_socket[GPS_CONFIG_PATH_MAX];
    char mnld_event_socket[GPS_CONFIG_PATH_MAX];
    char codec_socket[GPS_CONFIG_PATH_MAX];
    char location_file[GPS_CONFIG_PATH_MAX];
    char gps_conf_file[GPS_CONFIG_PATH_MAX];
    char epo_file[GPS_CONFIG_PATH_MAX];
    int inet_gid;
    int chipid_poll_count;
    int chipid_poll_interval_ms;
    int chipid_min_length;
};

extern struct gps_config g_gps_config;

void gps_config_init(void);

#endif /* MTKOSS_GPS_CONFIG_H */
