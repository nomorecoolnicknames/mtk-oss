// SPDX-License-Identifier: Apache-2.0
#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <cutils/properties.h>
#include <hardware/gps.h>
#include <hardware/hardware.h>

#include "gps_framework.h"
#include "gps_hal.h"
#include "gps_kernel.h"
#include "gps_mnld.h"
#include "gps_nmea.h"
#include "gps_stock_generated.h"

struct gps_state g_gps = {
        .send_fd = -1,
        .gps_fd = -1,
        .mnld_fd = -1,
        .epfd = -1,
        .codec_fd = -1,
        .control = {-1, -1},
        .lock = PTHREAD_MUTEX_INITIALIZER,
        .cond_ready = PTHREAD_COND_INITIALIZER,
        .cond_done = PTHREAD_COND_INITIALIZER,
};

static gps_xtra_download_request xtra_download_cb;

static int make_sockaddr(struct sockaddr_un* sa, const char* path, socklen_t* alen) {
    memset(sa, 0, sizeof(*sa));
    sa->sun_family = AF_UNIX;
    strncpy(sa->sun_path, path, sizeof(sa->sun_path) - 1);
    *alen = (socklen_t)(strlen(sa->sun_path) + GPS_MNLD_SOCKADDR_EXTRA);
    return 0;
}

static int bind_udp_socket(const char* path) {
    int fd;
    struct sockaddr_un sa;
    socklen_t alen;

    fd = socket(AF_UNIX, SOCK_DGRAM, 0);
    if (fd < 0) return -1;
    make_sockaddr(&sa, path, &alen);
    unlink(path);
    if (bind(fd, (struct sockaddr*)&sa, alen) < 0) {
        close(fd);
        return -1;
    }
    chmod(path, 0660);
    chown(path, (uid_t)-1, (gid_t)g_gps_config.inet_gid);
    return fd;
}

static int epoll_register(int epfd, int fd) {
    struct epoll_event ev;
    int flags;

    if (epfd < 0 || fd < 0) return -1;
    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) flags = 0;
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    memset(&ev, 0, sizeof(ev));
    ev.events = EPOLLIN;
    ev.data.fd = fd;
    for (;;) {
        if (epoll_ctl(epfd, EPOLL_CTL_ADD, fd, &ev) == 0) return 0;
        if (errno == EINTR) continue;
        return -1;
    }
}

static void* gps_state_thread(void* arg) {
    (void)arg;

    g_gps.mnld_fd = bind_udp_socket(g_gps_config.mnld_event_socket);

    {
        int fd = socket(AF_UNIX, SOCK_STREAM, 0);
        if (fd >= 0) {
            struct sockaddr_un sa;
            socklen_t alen;
            make_sockaddr(&sa, g_gps_config.codec_socket, &alen);
            unlink(g_gps_config.codec_socket);
            if (bind(fd, (struct sockaddr*)&sa, alen) < 0) {
                close(fd);
                fd = -1;
            } else {
                listen(fd, 5);
                chmod(g_gps_config.codec_socket, 0770);
                chown(g_gps_config.codec_socket, (uid_t)-1, (gid_t)g_gps_config.inet_gid);
            }
        }
        g_gps.codec_fd = fd;
    }

    if (g_gps.mnld_fd >= 0) epoll_register(g_gps.epfd, g_gps.mnld_fd);
    if (g_gps.codec_fd >= 0) epoll_register(g_gps.epfd, g_gps.codec_fd);
    if (g_gps.control[1] >= 0) epoll_register(g_gps.epfd, g_gps.control[1]);
    if (g_gps.gps_fd >= 0) epoll_register(g_gps.epfd, g_gps.gps_fd);

    pthread_mutex_lock(&g_gps.lock);
    g_gps.thread_ready = 1;
    pthread_cond_signal(&g_gps.cond_ready);
    pthread_mutex_unlock(&g_gps.lock);

    for (;;) {
        struct epoll_event events[3];
        int n, j;

        n = epoll_wait(g_gps.epfd, events, 3, -1);
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        for (j = 0; j < n; j++) {
            int fd = events[j].data.fd;
            uint32_t ev = events[j].events;

            if (ev & (EPOLLERR | EPOLLHUP)) continue;
            if (fd == g_gps.control[1]) {
                uint8_t cmd = 0;
                ssize_t r;
                do {
                    r = read(fd, &cmd, 1);
                } while (r < 0 && errno == EINTR);
                if (r != 1) continue;
                if (cmd == 0) goto thread_exit;
                if (cmd == 1) {
                    if (!g_gps.started) {
                        g_gps.started = 1;
                        g_gps.nmea.sv_count = 0;
                        memset(g_gps.nmea.sv_used, 0, sizeof(g_gps.nmea.sv_used));
                    }
                } else if (cmd == 2) {
                    if (g_gps.started) g_gps.started = 0;
                } else if (cmd == 3) {
                    /* Control command 3 only clears an internal parser flag
                     * in the stock HAL; the start flag is cleared by 0x41
                     * (SPEC.md section 4.3). */
                } else if (cmd == 4) {
                    if (xtra_download_cb) xtra_download_cb();
                }
            } else if (fd == g_gps.gps_fd) {
                uint8_t buf[GPS_HAL_NMEA_READ_SIZE];
                ssize_t r;
                do {
                    r = read(fd, buf, sizeof(buf));
                } while (r < 0 && errno == EINTR);
                if (r > 0) nmea_process_chunk(&g_gps.nmea, buf, (size_t)r);
            } else if (fd == g_gps.mnld_fd) {
                uint8_t buf[GPS_MNLD_MAX_MESSAGE];
                int r = mnld_read_message(buf, sizeof(buf));
                if (r > 0) mnld_handle_message(buf, (size_t)r);
            } else if (fd == g_gps.codec_fd) {
                int cfd = accept(fd, NULL, NULL);
                if (cfd >= 0) {
                    uint32_t cmd = 0;
                    ssize_t r;
                    do {
                        r = read(cfd, &cmd, 4);
                    } while (r < 0 && errno == EINTR);
                    if (r == 4 && cmd == 1) {
                        uint8_t buf[0x800];
                        memset(buf, 0, sizeof(buf));
                        (void)send(cfd, buf, sizeof(buf), 0);
                    } else if (r == 4 && cmd == 2) {
                        const char* ack = "cmd2_ack";
                        GpsLocation loc;
                        (void)send(cfd, ack, 10, 0);
                        memset(&loc, 0, sizeof(loc));
                        r = recv(cfd, &loc, sizeof(loc), 0);
                        if (r >= 0 && g_gps.location_cb) g_gps.location_cb(&loc);
                    }
                    close(cfd);
                }
            }
        }
    }

thread_exit:
    if (g_gps.mnld_fd >= 0) {
        close(g_gps.mnld_fd);
        g_gps.mnld_fd = -1;
    }
    if (g_gps.codec_fd >= 0) {
        close(g_gps.codec_fd);
        g_gps.codec_fd = -1;
    }
    pthread_mutex_lock(&g_gps.lock);
    g_gps.thread_done = 1;
    pthread_cond_signal(&g_gps.cond_done);
    pthread_mutex_unlock(&g_gps.lock);
    return NULL;
}

static int callback_size_valid(size_t sz) {
    return sz == GPS_CALLBACKS_SIZE_LEGACY || sz == GPS_CALLBACKS_SIZE_MTK_GNSS ||
           sz == GPS_CALLBACKS_SIZE_ANDROID_11;
}

static int init_callbacks(GpsCallbacks* cb) {
    size_t sz = cb->size;
    const uint32_t* w = (const uint32_t*)cb;

    if (!callback_size_valid(sz)) return -1;
    g_gps.cb_size = sz;
    g_gps.location_cb = cb->location_cb;
    g_gps.status_cb = cb->status_cb;
    g_gps.sv_status_cb = cb->sv_status_cb;
    g_gps.nmea_cb = cb->nmea_cb;
    g_gps.set_capabilities_cb = cb->set_capabilities_cb;
    g_gps.acquire_wakelock_cb = cb->acquire_wakelock_cb;
    g_gps.release_wakelock_cb = cb->release_wakelock_cb;
    g_gps.create_thread_cb = cb->create_thread_cb;
    g_gps.request_utc_time_cb = cb->request_utc_time_cb;
    g_gps.gnss_sv_status_cb = NULL;
    g_gps.modern_sv = 0;
    if (sz == GPS_CALLBACKS_SIZE_ANDROID_11) {
        /* Android 11 GpsCallbacks: slot 10 is set_system_info_cb, slot 11 is
         * gnss_sv_status_cb (SPEC.md section 2.3). */
        g_gps.gnss_sv_status_cb = cb->gnss_sv_status_cb;
        g_gps.modern_sv = 1;
    } else if (sz == GPS_CALLBACKS_SIZE_MTK_GNSS) {
        /* The stock 44-byte layout puts gnss_sv_status_cb in slot 10
         * (offset 0x28), where Android 11 has set_system_info_cb. */
        g_gps.gnss_sv_status_cb = (gnss_sv_status_callback)(uintptr_t)w[10];
        g_gps.modern_sv = 1;
    }
    return 0;
}

static int read_gps_conf_mode(void) {
    FILE* f = fopen(g_gps_config.gps_conf_file, "r");
    char line[256];
    int mode = 0;

    if (!f) return 0;
    while (fgets(line, sizeof(line), f)) {
        char* p = strchr(line, '=');
        char* key;
        char* end;
        if (!p) continue;
        *p++ = 0;
        key = line;
        while (*key == ' ' || *key == '\t') key++;
        end = key + strlen(key);
        while (end > key && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r')) *--end = 0;
        if (!strcmp(key, GPS_CONF_GNSS_MODE_KEY)) {
            mode = atoi(p);
            break;
        }
    }
    fclose(f);
    return mode;
}

static int gps_init(GpsCallbacks* callbacks) {
    int i;
    int ready = 0;

    gps_config_init();
    if (!callbacks) return -1;
    if (!callback_size_valid(callbacks->size)) return -1;

    if (g_gps.initialized) {
        if (g_gps.start_flag) {
            /* Already initialised and started (SPEC.md section 3.1). */
            return 0;
        }
        daemon_send_lifecycle(GPS_MNLD_CMD_INIT);
        return 0;
    }

    if (init_callbacks(callbacks) != 0) return -1;

    nmea_state_init(&g_gps.nmea);
    g_gps.initialized = 0;
    g_gps.started = 0;
    g_gps.start_flag = 0;
    g_gps.prev_conn = 0;
    g_gps.prev_type = 0;
    g_gps.thread_ready = 0;
    g_gps.thread_done = 0;

    g_gps.gps_fd = open(GPS_DEVICE_NODE, O_RDONLY);
    if (g_gps.gps_fd < 0) return -1;
    g_gps.epfd = epoll_create(2);
    if (g_gps.epfd < 0) {
        close(g_gps.gps_fd);
        g_gps.gps_fd = -1;
        return -1;
    }

    daemon_send_lifecycle(GPS_MNLD_CMD_INIT);

    if (socketpair(AF_UNIX, SOCK_STREAM, 0, g_gps.control) < 0) {
        close(g_gps.gps_fd);
        close(g_gps.epfd);
        g_gps.gps_fd = -1;
        g_gps.epfd = -1;
        return -1;
    }

    if (g_gps.create_thread_cb) {
        g_gps.thread = g_gps.create_thread_cb("GPS NATIVE THREAD",
                                              (void (*)(void*))gps_state_thread, NULL);
        g_gps.thread_valid = 1;
    } else {
        if (pthread_create(&g_gps.thread, NULL, gps_state_thread, NULL) == 0)
            g_gps.thread_valid = 1;
    }
    if (!g_gps.thread_valid) return -1;

    pthread_mutex_lock(&g_gps.lock);
    while (!g_gps.thread_ready) pthread_cond_wait(&g_gps.cond_ready, &g_gps.lock);
    ready = 1;
    pthread_mutex_unlock(&g_gps.lock);
    (void)ready;

    usleep(1000);
    g_gps.initialized = 1;

    if (g_gps.set_capabilities_cb) g_gps.set_capabilities_cb(1);

    /* Probe the combo-chip property with the stock retry loop and compare
     * against the chip-id table extracted from the stock HAL (SPEC.md
     * section 3.1). */
    g_gps.chip_known = 0;
    for (i = 0; i < g_gps_config.chipid_poll_count; i++) {
        char val[PROP_VALUE_MAX];
        int len = property_get(GPS_PROP_CHIPID, val, "");
        if (len > g_gps_config.chipid_min_length) {
            size_t k;
            for (k = 0; k < GPS_STOCK_CHIPID_COUNT; k++) {
                if (!strcmp(val, gps_stock_chipid_table[k])) {
                    g_gps.chip_known = 1;
                    break;
                }
            }
            break;
        }
        if (g_gps_config.chipid_poll_interval_ms > 0)
            usleep((useconds_t)g_gps_config.chipid_poll_interval_ms * 1000);
    }

    if (!g_gps.chip_known) {
        g_gps.gnss_mode = read_gps_conf_mode();
        /* GNSS mode is stored but never sent to mnld (SPEC.md section 4.4). */
    }
    return 0;
}

static int gps_start(void) {
    GpsStatus st;

    if (!g_gps.initialized) return -1;
    while (g_gps.start_flag == 1) usleep(100000);
    if (proto_send_start_command() != 0) return -1;
    {
        uint8_t one = 1;
        ssize_t r;
        do {
            r = write(g_gps.control[0], &one, 1);
        } while (r < 0 && errno == EINTR);
    }
    memset(&st, 0, sizeof(st));
    st.size = 0;
    st.status = GPS_STATUS_ENGINE_ON;
    if (g_gps.status_cb) g_gps.status_cb(&st);
    st.status = GPS_STATUS_SESSION_BEGIN;
    if (g_gps.status_cb) g_gps.status_cb(&st);
    if (g_gps.acquire_wakelock_cb) g_gps.acquire_wakelock_cb();
    g_gps.start_flag = 1;
    return 0;
}

static int gps_stop(void) {
    if (!g_gps.initialized) return -1;
    while (g_gps.start_flag == 0) usleep(100000);
    if (proto_send_stop_command() != 0) return -1;
    {
        uint8_t two = 2;
        ssize_t r;
        do {
            r = write(g_gps.control[0], &two, 1);
        } while (r < 0 && errno == EINTR);
    }
    return 0;
}

static void gps_cleanup(void) {
    uint8_t zero = 0;

    if (!g_gps.initialized) return;
    daemon_send_lifecycle(GPS_MNLD_CMD_CLEANUP);
    usleep(100000);
    {
        ssize_t r;
        do {
            r = write(g_gps.control[0], &zero, 1);
        } while (r < 0 && errno == EINTR);
    }
    if (g_gps.thread_valid) {
        pthread_join(g_gps.thread, NULL);
        g_gps.thread_valid = 0;
    }
    if (g_gps.control[0] >= 0) close(g_gps.control[0]);
    if (g_gps.control[1] >= 0) close(g_gps.control[1]);
    g_gps.control[0] = g_gps.control[1] = -1;
    if (g_gps.gps_fd >= 0) close(g_gps.gps_fd);
    g_gps.gps_fd = -1;
    if (g_gps.epfd >= 0) close(g_gps.epfd);
    g_gps.epfd = -1;
    g_gps.initialized = 0;
    g_gps.start_flag = 0;
    g_gps.started = 0;
}

static int gps_inject_time(GpsUtcTime time, int64_t timeReference, int uncertainty) {
    proto_inject_time(time, timeReference, uncertainty);
    return 0;
}

static int gps_inject_location(double latitude, double longitude, float accuracy) {
    return proto_inject_location(latitude, longitude, accuracy);
}

static void gps_delete_aiding_data(GpsAidingData flags) {
    uint8_t ctl = 3;
    ssize_t r;
    uint8_t cmd = 0;

    do {
        r = write(g_gps.control[0], &ctl, 1);
    } while (r < 0 && errno == EINTR);

    if (flags == 0x400)
        cmd = GPS_MNLD_CMD_RESTART_HOT;
    else if (flags == 0x1)
        cmd = GPS_MNLD_CMD_RESTART_WARM;
    else if (flags == 0x7d)
        cmd = GPS_MNLD_CMD_RESTART_AGPS_COLD;
    else if (flags == 0xffff)
        cmd = GPS_MNLD_CMD_RESTART_FULL;
    else if (flags == 0x3f)
        cmd = GPS_MNLD_CMD_RESTART_AGPS;
    else
        return;
    proto_send_restart_command(cmd);
}

static int gps_set_position_mode(GpsPositionMode mode, GpsPositionRecurrence recurrence,
                                 uint32_t min_interval, uint32_t preferred_accuracy,
                                 uint32_t preferred_time) {
    (void)mode;
    (void)recurrence;
    (void)preferred_accuracy;
    (void)preferred_time;
    (void)min_interval;
    return 0;
}

static const void* agps_get_extension(const char* name);
static const void* gps_get_extension(const char* name);

static const void* gps_get_extension(const char* name) {
    if (!name) return NULL;
    if (!strcmp(name, "gps-xtra")) return agps_get_extension("gps-xtra");
    if (!strncmp(name, "agps", strlen(name))) return agps_get_extension("agps");
    if (!strncmp(name, "gps-ni", strlen(name))) return agps_get_extension("gps-ni");
    if (!strncmp(name, "agps_ril", strlen(name))) return agps_get_extension("agps_ril");
    if (!strncmp(name, "supl-certificate", strlen(name)))
        return agps_get_extension("supl-certificate");
    if (!strncmp(name, "gps_measurement", strlen(name)))
        return agps_get_extension("gps_measurement");
    if (!strncmp(name, "gps_navigation_message", strlen(name)))
        return agps_get_extension("gps_navigation_message");
    return NULL;
}

/* --------------------------- AGPS interfaces --------------------------- */

static void agps_init(AGpsCallbacks* callbacks) {
    if (!callbacks) return;
    g_gps.agps_status_cb = callbacks->status_cb;
}

static int agps_data_conn_open(const char* apn) {
    return proto_agps_data_conn_open(apn);
}

static int agps_data_conn_closed(void) {
    proto_agps_data_conn_closed();
    return 0;
}

static int agps_data_conn_failed(void) {
    proto_agps_data_conn_failed();
    return 0;
}

static int agps_set_server(AGpsType type, const char* hostname, int port) {
    return proto_agps_set_server((int)type, hostname, port);
}

static int agps_data_conn_open_with_apn_ip_type(const char* apn, ApnIpType apnIpType) {
    return proto_agps_data_conn_open_with_apn_ip_type(apn, (int)apnIpType);
}

static void agps_ril_init(AGpsRilCallbacks* callbacks) {
    if (!callbacks) return;
    g_gps.ril_setid_cb = callbacks->request_setid;
    g_gps.ril_refloc_cb = callbacks->request_refloc;
}

static void agps_ril_set_ref_location(const AGpsRefLocation* loc, size_t sz) {
    proto_ril_set_ref_location(loc, sz);
}

static void agps_ril_set_set_id(AGpsSetIDType type, const char* setid) {
    proto_ril_set_set_id((int)type, setid);
}

static void agps_ril_ni_message(uint8_t* msg, size_t len) {
    proto_ril_ni_message(msg, len);
}

static void agps_ril_update_network_state(int connected, int type, int roaming,
                                          const char* extra_info) {
    proto_ril_update_network_state(connected, type, roaming, extra_info);
}

static void agps_ril_update_network_availability(int available, const char* apn) {
    proto_ril_update_network_availability(available, apn);
}

static void gps_ni_init(GpsNiCallbacks* callbacks) {
    if (!callbacks) return;
    g_gps.ni_notify_cb = callbacks->notify_cb;
}

static void gps_ni_respond(int notif_id, GpsUserResponseType user_response) {
    proto_ni_respond(notif_id, (int)user_response);
}

static int agps_install_certificates(const DerEncodedCertificate* certificates, size_t length) {
    return proto_install_certificates(certificates, length);
}

static int agps_revoke_certificates(const Sha1CertificateFingerprint* fingerprints, size_t length) {
    return proto_revoke_certificates(fingerprints, length);
}

/* ---------------------- measurement / navigation ----------------------- */

static int measurement_init(GpsMeasurementCallbacks* callbacks) {
    if (!callbacks) return -1;
    g_gps.measurement_cb = callbacks->measurement_callback;
    g_gps.measurement_active = 1;
    proto_send_measurement_init();
    return 0;
}

static void measurement_close(void) {
    proto_send_measurement_close();
    g_gps.measurement_active = 0;
    g_gps.measurement_cb = NULL;
}

static int navigation_init(GpsNavigationMessageCallbacks* callbacks) {
    if (!callbacks) return -1;
    g_gps.nav_cb = callbacks->navigation_message_callback;
    g_gps.nav_active = 1;
    proto_send_navigation_init();
    return 0;
}

static void navigation_close(void) {
    proto_send_navigation_close();
    g_gps.nav_active = 0;
    g_gps.nav_cb = NULL;
}

/* --------------------------------- xtra -------------------------------- */

static int xtra_init(GpsXtraCallbacks* callbacks) {
    if (!callbacks) return -1;
    xtra_download_cb = callbacks->download_request_cb;
    (void)callbacks->create_thread_cb;
    return 0;
}

static int xtra_inject_xtra_data(char* data, int length) {
    (void)data;
    (void)length;
    return 0;
}

/* --------------------------- interface tables -------------------------- */

static const GpsInterface gps_interface = {
        .size = sizeof(GpsInterface),
        .init = gps_init,
        .start = gps_start,
        .stop = gps_stop,
        .cleanup = gps_cleanup,
        .inject_time = gps_inject_time,
        .inject_location = gps_inject_location,
        .delete_aiding_data = gps_delete_aiding_data,
        .set_position_mode = gps_set_position_mode,
        .get_extension = gps_get_extension,
};

static const AGpsInterface agps_interface = {
        .size = sizeof(AGpsInterface),
        .init = agps_init,
        .data_conn_open = agps_data_conn_open,
        .data_conn_closed = agps_data_conn_closed,
        .data_conn_failed = agps_data_conn_failed,
        .set_server = agps_set_server,
        .data_conn_open_with_apn_ip_type = agps_data_conn_open_with_apn_ip_type,
};

static const AGpsRilInterface agps_ril_interface = {
        .size = sizeof(AGpsRilInterface),
        .init = agps_ril_init,
        .set_ref_location = agps_ril_set_ref_location,
        .set_set_id = agps_ril_set_set_id,
        .ni_message = agps_ril_ni_message,
        .update_network_state = agps_ril_update_network_state,
        .update_network_availability = agps_ril_update_network_availability,
};

static const GpsNiInterface gps_ni_interface = {
        .size = sizeof(GpsNiInterface),
        .init = gps_ni_init,
        .respond = gps_ni_respond,
};

static const SuplCertificateInterface supl_certificate_interface = {
        .size = sizeof(SuplCertificateInterface),
        .install_certificates = agps_install_certificates,
        .revoke_certificates = agps_revoke_certificates,
};

static const GpsMeasurementInterface gps_measurement_interface = {
        .size = sizeof(GpsMeasurementInterface),
        .init = measurement_init,
        .close = measurement_close,
};

static const GpsNavigationMessageInterface gps_navigation_message_interface = {
        .size = sizeof(GpsNavigationMessageInterface),
        .init = navigation_init,
        .close = navigation_close,
};

static const GpsXtraInterface gps_xtra_interface = {
        .size = sizeof(GpsXtraInterface),
        .init = xtra_init,
        .inject_xtra_data = xtra_inject_xtra_data,
};

static const void* agps_get_extension(const char* name) {
    if (!strcmp(name, "gps-xtra")) return &gps_xtra_interface;
    if (!strcmp(name, "agps")) return &agps_interface;
    if (!strcmp(name, "gps-ni")) return &gps_ni_interface;
    if (!strcmp(name, "agps_ril")) return &agps_ril_interface;
    if (!strcmp(name, "supl-certificate")) return &supl_certificate_interface;
    if (!strcmp(name, "gps_measurement")) return &gps_measurement_interface;
    if (!strcmp(name, "gps_navigation_message")) return &gps_navigation_message_interface;
    return NULL;
}

static const GpsInterface* get_gps_interface(struct gps_device_t* dev) {
    (void)dev;
    gps_config_init();
    g_gps.send_fd = socket(AF_UNIX, SOCK_DGRAM, 0);
    return &gps_interface;
}

static int gps_open(const struct hw_module_t* module, const char* id, struct hw_device_t** device) {
    struct gps_device_t* dev;
    (void)id;

    dev = (struct gps_device_t*)calloc(1, sizeof(*dev));
    if (!dev) return 0;
    dev->common.tag = HARDWARE_DEVICE_TAG;
    dev->common.version = 0;
    dev->common.module = (struct hw_module_t*)module;
    dev->get_gps_interface = get_gps_interface;
    *device = &dev->common;
    return 0;
}

static struct hw_module_methods_t gps_module_methods = {
        .open = gps_open,
};

struct hw_module_t HMI = {
        .tag = HARDWARE_MODULE_TAG,
        .module_api_version = 1,
        .hal_api_version = 0,
        .id = "gps",
        .name = "Hardware GPS Module",
        .author = "The MTK GPS Source Project",
        .methods = &gps_module_methods,
};
