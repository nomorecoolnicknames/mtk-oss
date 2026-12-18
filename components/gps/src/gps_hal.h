// SPDX-License-Identifier: Apache-2.0
/*
 * GPS HAL for MediaTek MT6735/MT6737 boards (legacy gps.h interface over the
 * closed mnld daemon). The HAL is a proxy: it forwards framework calls to
 * mnld, receives mnld messages and parses the NMEA stream from /dev/gps.
 * SPEC.md has the contract and the evidence for each value.
 */
#ifndef MTKOSS_GPS_HAL_H
#define MTKOSS_GPS_HAL_H

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#include <hardware/gps.h>

#include "gps_config.h"

struct nmea_sv {
    int prn;
    float snr;
    float elevation;
    float azimuth;
};

struct nmea_state {
    char line[128];
    int line_len;
    int line_overflow;
    int end_tag;

    /* date used to build UTC from time-only sentences */
    int have_date;
    int year, mon, day;
    int64_t timestamp_ms;

    /* fix state */
    uint16_t flags;
    int fix_mode;
    double latitude, longitude, altitude;
    float speed, bearing, accuracy;

    /* satellites */
    struct nmea_sv sv[GNSS_MAX_SVS];
    int sv_count;
    int sv_msg_index;
    int sv_msg_total;
    int sv_expected;
    unsigned char sv_used[257];
};

struct gps_state {
    /* framework callbacks (normalised) */
    size_t cb_size;
    int modern_sv; /* 44 or 48 byte GpsCallbacks: use gnss_sv_status_cb */
    gps_location_callback location_cb;
    gps_status_callback status_cb;
    gps_sv_status_callback sv_status_cb;
    gps_nmea_callback nmea_cb;
    gps_set_capabilities set_capabilities_cb;
    gps_acquire_wakelock acquire_wakelock_cb;
    gps_release_wakelock release_wakelock_cb;
    gps_create_thread create_thread_cb;
    gps_request_utc_time request_utc_time_cb;
    gnss_sv_status_callback gnss_sv_status_cb;

    /* extension callbacks */
    agps_status_callback agps_status_cb;
    gps_ni_notify_callback ni_notify_cb;
    agps_ril_request_set_id ril_setid_cb;
    agps_ril_request_ref_loc ril_refloc_cb;
    gps_measurement_callback measurement_cb;
    int measurement_active;
    gps_navigation_message_callback nav_cb;
    int nav_active;

    /* lifecycle */
    int initialized;
    int send_fd;
    int gps_fd;
    int mnld_fd;
    int control[2];
    int epfd;
    int codec_fd;
    int started;
    int start_flag;
    int gnss_mode;
    int chip_known;
    int prev_conn;
    int prev_type;
    int epo_flag_a;
    int epo_flag_b;
    int epo_retry;

    pthread_t thread;
    int thread_valid;
    pthread_mutex_t lock;
    pthread_cond_t cond_ready;
    pthread_cond_t cond_done;
    int thread_ready;
    int thread_done;

    struct nmea_state nmea;
};

extern struct gps_state g_gps;

/* proto.c */
int daemon_send_msg(int fd, const char* path, const void* buf, size_t len);
int daemon_send_lifecycle(uint8_t cmd);
int proto_send_start_command(void);
int proto_send_stop_command(void);
int proto_send_restart_command(uint8_t cmd);
int proto_send_epo_request(void);
int proto_inject_time(GpsUtcTime time, int64_t timeReference, int uncertainty);
int proto_inject_location(double lat, double lon, float accuracy);
int proto_update_location_to_mnld(double lat, double lon);

int proto_agps_data_conn_open(const char* apn);
int proto_agps_data_conn_open_with_apn_ip_type(const char* apn, int ip_type);
void proto_agps_data_conn_closed(void);
void proto_agps_data_conn_failed(void);
int proto_agps_set_server(int type, const char* hostname, int port);
void proto_ni_respond(int notif_id, int user_response);
void proto_ril_set_set_id(int type, const char* setid);
void proto_ril_update_network_availability(int available, const char* apn);
void proto_ril_ni_message(const uint8_t* msg, size_t len);
int proto_install_certificates(const DerEncodedCertificate* certs, size_t length);
int proto_revoke_certificates(const Sha1CertificateFingerprint* fps, size_t length);
void proto_ril_set_ref_location(const AGpsRefLocation* loc, size_t sz);
void proto_ril_update_network_state(int connected, int type, int roaming, const char* extra);
void proto_send_measurement_init(void);
void proto_send_measurement_close(void);
void proto_send_navigation_init(void);
void proto_send_navigation_close(void);

int mnld_read_message(uint8_t* buf, size_t maxlen);
void mnld_handle_message(const uint8_t* buf, size_t len);

/* nmea.c */
void nmea_state_init(struct nmea_state* st);
void nmea_process_chunk(struct nmea_state* st, const uint8_t* data, size_t len);

#endif /* MTKOSS_GPS_HAL_H */
