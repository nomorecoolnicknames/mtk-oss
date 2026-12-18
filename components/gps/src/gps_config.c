// SPDX-License-Identifier: Apache-2.0

#include "gps_config.h"

#include <stdio.h>

#include "gps_defaults.h"
#include "mtkoss_config.h"

struct gps_config g_gps_config;

static void copy_path(char* dst, const char* value) {
    snprintf(dst, GPS_CONFIG_PATH_MAX, "%s", value ? value : "");
}

void gps_config_init(void) {
    static int loaded;
    struct mtkoss_config* cfg;

    if (loaded) return;
    loaded = 1;

    cfg = mtkoss_config_load("gps");
    copy_path(g_gps_config.mnld_control_socket,
              mtkoss_config_str(cfg, "mnld_control_socket", GPS_DEFAULT_MNLD_CONTROL_SOCKET));
    copy_path(g_gps_config.mnld_event_socket,
              mtkoss_config_str(cfg, "mnld_event_socket", GPS_DEFAULT_MNLD_EVENT_SOCKET));
    copy_path(g_gps_config.codec_socket,
              mtkoss_config_str(cfg, "codec_socket", GPS_DEFAULT_CODEC_SOCKET));
    copy_path(g_gps_config.location_file,
              mtkoss_config_str(cfg, "location_file", GPS_DEFAULT_LOCATION_FILE));
    copy_path(g_gps_config.gps_conf_file,
              mtkoss_config_str(cfg, "gps_conf_file", GPS_DEFAULT_CONF_FILE));
    copy_path(g_gps_config.epo_file, mtkoss_config_str(cfg, "epo_file", GPS_DEFAULT_EPO_FILE));
    g_gps_config.inet_gid = (int)mtkoss_config_int(cfg, "inet_gid", GPS_DEFAULT_INET_GID);
    g_gps_config.chipid_poll_count =
            (int)mtkoss_config_int(cfg, "chipid_poll_count", GPS_DEFAULT_CHIPID_POLL_COUNT);
    g_gps_config.chipid_poll_interval_ms = (int)mtkoss_config_int(
            cfg, "chipid_poll_interval_ms", GPS_DEFAULT_CHIPID_POLL_INTERVAL_MS);
    g_gps_config.chipid_min_length =
            (int)mtkoss_config_int(cfg, "chipid_min_length", GPS_DEFAULT_CHIPID_MIN_LENGTH);
    mtkoss_config_free(cfg);
}
