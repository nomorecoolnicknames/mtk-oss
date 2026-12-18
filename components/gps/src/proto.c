// SPDX-License-Identifier: Apache-2.0
#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include "gps_hal.h"
#include "gps_mnld.h"
#include "gps_nmea.h"

#define BUF_SIZE GPS_MNLD_BUFFER_SIZE
#define MNLD_MAX_MSG GPS_MNLD_MAX_MESSAGE

struct msgbuf {
    uint8_t data[BUF_SIZE];
    size_t pos;
};

static void put_raw(struct msgbuf* b, const void* p, size_t n) {
    if (b->pos + n > BUF_SIZE) n = BUF_SIZE - b->pos;
    memcpy(b->data + b->pos, p, n);
    b->pos += n;
}

static void put_int(struct msgbuf* b, uint32_t v) {
    put_raw(b, &v, 4);
}

static void put_string(struct msgbuf* b, const char* s) {
    uint32_t n;
    if (!s) s = "";
    n = (uint32_t)strlen(s) + 1;
    put_int(b, n);
    put_raw(b, s, n);
}

static void put_binary(struct msgbuf* b, const void* p, size_t n) {
    put_int(b, (uint32_t)n);
    put_raw(b, p, n);
}

static void put_struct(struct msgbuf* b, const void* p, size_t n) {
    put_raw(b, p, n);
}

int daemon_send_msg(int fd, const char* path, const void* buf, size_t len) {
    struct sockaddr_un sa;
    socklen_t alen;
    int tries = 11;
    ssize_t r;

    if (fd < 0 || !path || !buf) return -1;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    strncpy(sa.sun_path, path, sizeof(sa.sun_path) - 1);
    alen = (socklen_t)(strlen(sa.sun_path) + GPS_MNLD_SOCKADDR_EXTRA);

    for (;;) {
        r = sendto(fd, buf, len, 0, (struct sockaddr*)&sa, alen);
        if (r >= 0) return 0;
        if (errno == EINTR) continue;
        if (errno == EAGAIN && --tries > 0) {
            usleep(100000);
            continue;
        }
        return -1;
    }
}

static int send_buffered(struct msgbuf* b) {
    return daemon_send_msg(g_gps.send_fd, g_gps_config.mnld_control_socket, b->data, BUF_SIZE);
}

int daemon_send_lifecycle(uint8_t cmd) {
    return daemon_send_msg(g_gps.send_fd, g_gps_config.mnld_control_socket, &cmd, 1);
}

int proto_send_start_command(void) {
    return daemon_send_lifecycle(GPS_MNLD_CMD_START);
}

int proto_send_stop_command(void) {
    return daemon_send_lifecycle(GPS_MNLD_CMD_STOP);
}

int proto_send_restart_command(uint8_t cmd) {
    return daemon_send_lifecycle(cmd);
}

int proto_send_epo_request(void) {
    struct msgbuf b;
    memset(&b, 0, sizeof(b));
    put_int(&b, GPS_MNLD_CMD_EPO_REQUEST);
    return send_buffered(&b);
}

int proto_inject_time(GpsUtcTime time, int64_t timeReference, int uncertainty) {
    struct msgbuf b;
    uint8_t st[GPS_MNLD_INJECT_TIME_SIZE];
    int64_t t = time;
    int32_t u = (int32_t)uncertainty;

    memset(&b, 0, sizeof(b));
    memset(st, 0, sizeof(st));
    memcpy(st + 0, &t, 8);
    memcpy(st + 8, &timeReference, 8);
    memcpy(st + 16, &u, 4);
    put_int(&b, GPS_MNLD_CMD_INJECT_TIME);
    put_struct(&b, st, sizeof(st));
    return send_buffered(&b);
}

static void write_location_dat(const uint8_t st[GPS_MNLD_LOCATION_RECORD_SIZE]) {
    FILE* f = fopen(g_gps_config.location_file, "w");
    if (!f) return;
    fwrite(st, GPS_MNLD_LOCATION_RECORD_SIZE, 1, f);
    fclose(f);
}

int proto_inject_location(double lat, double lon, float accuracy) {
    struct msgbuf b;
    uint8_t st[GPS_MNLD_LOCATION_RECORD_SIZE];
    float acc = accuracy;

    memset(st, 0, sizeof(st));
    memcpy(st + 0, &lat, 8);
    memcpy(st + 8, &lon, 8);
    memcpy(st + 16, &acc, 4);
    st[28] = 0;
    st[29] = (uint8_t)(g_gps.started ? 1 : 0);
    write_location_dat(st);

    memset(&b, 0, sizeof(b));
    put_int(&b, GPS_MNLD_CMD_INJECT_LOCATION);
    put_struct(&b, st, sizeof(st));
    if (g_gps.send_fd < 0) return -1;
    send_buffered(&b);
    return 0;
}

int proto_update_location_to_mnld(double lat, double lon) {
    struct msgbuf b;
    char s[64];

    memset(&b, 0, sizeof(b));
    snprintf(s, sizeof(s), "%lf, %lf", lat, lon);
    put_int(&b, GPS_MNLD_CMD_LOCATION_UPDATE);
    put_string(&b, s);
    return send_buffered(&b);
}

int proto_agps_data_conn_open(const char* apn) {
    struct msgbuf b;
    memset(&b, 0, sizeof(b));
    put_int(&b, GPS_MNLD_CMD_AGPS_DATA_CONN_OPEN);
    put_string(&b, apn);
    send_buffered(&b);
    return 0;
}

int proto_agps_data_conn_open_with_apn_ip_type(const char* apn, int ip_type) {
    struct msgbuf b;
    memset(&b, 0, sizeof(b));
    put_int(&b, GPS_MNLD_CMD_AGPS_DATA_CONN_OPEN_WITH_APN_IP_TYPE);
    put_string(&b, apn);
    put_int(&b, (uint32_t)ip_type);
    send_buffered(&b);
    return 0;
}

void proto_agps_data_conn_closed(void) {
    struct msgbuf b;
    memset(&b, 0, sizeof(b));
    put_int(&b, GPS_MNLD_CMD_AGPS_DATA_CONN_CLOSED);
    send_buffered(&b);
}

void proto_agps_data_conn_failed(void) {
    struct msgbuf b;
    memset(&b, 0, sizeof(b));
    put_int(&b, GPS_MNLD_CMD_AGPS_DATA_CONN_FAILED);
    send_buffered(&b);
}

int proto_agps_set_server(int type, const char* hostname, int port) {
    struct msgbuf b;
    memset(&b, 0, sizeof(b));
    put_int(&b, GPS_MNLD_CMD_AGPS_SET_SERVER);
    put_int(&b, (uint32_t)type);
    put_string(&b, hostname);
    put_int(&b, (uint32_t)port);
    send_buffered(&b);
    return 0;
}

void proto_ni_respond(int notif_id, int user_response) {
    struct msgbuf b;
    memset(&b, 0, sizeof(b));
    put_int(&b, GPS_MNLD_CMD_NI_RESPOND);
    put_int(&b, (uint32_t)notif_id);
    put_int(&b, (uint32_t)user_response);
    send_buffered(&b);
}

void proto_ril_set_set_id(int type, const char* setid) {
    struct msgbuf b;
    memset(&b, 0, sizeof(b));
    put_int(&b, GPS_MNLD_CMD_AGPS_RIL_SET_SET_ID);
    put_int(&b, (uint32_t)type);
    put_string(&b, setid);
    send_buffered(&b);
}

void proto_ril_update_network_availability(int available, const char* apn) {
    struct msgbuf b;
    memset(&b, 0, sizeof(b));
    put_int(&b, GPS_MNLD_CMD_AGPS_RIL_UPDATE_NETWORK_AVAILABILITY);
    put_int(&b, (uint32_t)available);
    put_string(&b, apn ? apn : "");
    send_buffered(&b);
}

void proto_ril_ni_message(const uint8_t* msg, size_t len) {
    struct msgbuf b;
    memset(&b, 0, sizeof(b));
    put_int(&b, GPS_MNLD_CMD_AGPS_RIL_NI_MESSAGE);
    put_binary(&b, msg, len);
    send_buffered(&b);
}

int proto_install_certificates(const DerEncodedCertificate* certs, size_t length) {
    struct msgbuf b;
    memset(&b, 0, sizeof(b));
    put_int(&b, GPS_MNLD_CMD_AGPS_INSTALL_CERTIFICATES);
    put_int(&b, (uint32_t)length);
    /* Stock wire parity: the command carries `length` raw bytes from the
     * array pointer, not length * sizeof(DerEncodedCertificate) (SPEC.md
     * section 3.9). */
    put_struct(&b, certs, length);
    send_buffered(&b);
    return 0;
}

int proto_revoke_certificates(const Sha1CertificateFingerprint* fps, size_t length) {
    struct msgbuf b;
    memset(&b, 0, sizeof(b));
    put_int(&b, GPS_MNLD_CMD_AGPS_REVOKE_CERTIFICATES);
    put_int(&b, (uint32_t)length);
    put_struct(&b, fps, length);
    send_buffered(&b);
    return 0;
}

void proto_ril_set_ref_location(const AGpsRefLocation* loc, size_t sz) {
    struct msgbuf b;
    memset(&b, 0, sizeof(b));
    put_int(&b, GPS_MNLD_CMD_AGPS_RIL_SET_REF_LOCATION);
    put_struct(&b, loc, 16);
    put_int(&b, (uint32_t)sz);
    send_buffered(&b);
}

void proto_ril_update_network_state(int connected, int type, int roaming, const char* extra) {
    struct msgbuf b;

    if (g_gps.prev_conn == 0 && connected == 1 && type == 1) {
        memset(&b, 0, sizeof(b));
        put_int(&b, GPS_MNLD_CMD_WIFI_CONNECTED);
        send_buffered(&b);
    }
    memset(&b, 0, sizeof(b));
    put_int(&b, GPS_MNLD_CMD_AGPS_RIL_UPDATE_NETWORK_STATE);
    put_int(&b, (uint32_t)connected);
    put_int(&b, (uint32_t)type);
    put_int(&b, (uint32_t)roaming);
    put_string(&b, extra ? extra : "");
    send_buffered(&b);
    g_gps.prev_conn = connected;
    g_gps.prev_type = type;
}

void proto_send_measurement_init(void) {
    daemon_send_lifecycle(GPS_MNLD_CMD_MEASUREMENT_INIT);
}

void proto_send_measurement_close(void) {
    daemon_send_lifecycle(GPS_MNLD_CMD_MEASUREMENT_CLOSE);
}

void proto_send_navigation_init(void) {
    daemon_send_lifecycle(GPS_MNLD_CMD_NAVIGATION_INIT);
}

void proto_send_navigation_close(void) {
    daemon_send_lifecycle(GPS_MNLD_CMD_NAVIGATION_CLOSE);
}

/* ------------------------- mnld -> HAL messages ------------------------- */

struct reader {
    const uint8_t* p;
    size_t len;
    size_t pos;
    int err;
};

static uint32_t rd_int(struct reader* r) {
    uint32_t v;
    if (r->pos + 4 > r->len) {
        r->err = 1;
        return 0;
    }
    memcpy(&v, r->p + r->pos, 4);
    r->pos += 4;
    return v;
}

static const uint8_t* rd_raw(struct reader* r, size_t n) {
    const uint8_t* p;
    if (r->pos + n > r->len) {
        r->err = 1;
        return NULL;
    }
    p = r->p + r->pos;
    r->pos += n;
    return p;
}

/* Returns pointer into message; NUL-terminates a local copy. */
static const char* rd_string(struct reader* r, char* tmp, size_t tmpsz, uint32_t* outlen) {
    uint32_t n = rd_int(r);
    const uint8_t* p;
    if (r->err) return "";
    p = rd_raw(r, n);
    if (!p) {
        if (outlen) *outlen = 0;
        tmp[0] = 0;
        return tmp;
    }
    if (outlen) *outlen = n;
    if (n >= tmpsz) n = (uint32_t)(tmpsz - 1);
    memcpy(tmp, p, n);
    tmp[n] = 0;
    return tmp;
}

static uint8_t ni_flags_from_wire(uint32_t f) {
    switch (f) {
        case 1:
            return 1;
        case 2:
            return 3;
        case 3:
            return 3;
        case 4:
            return 4;
        default:
            return 0;
    }
}

/* FE FF + (00,c) per input byte, written as uppercase ASCII hex. */
static void ucs2_hex(const char* in, char* out, size_t outsz) {
    size_t o = 0;
    const unsigned char* p = (const unsigned char*)in;

    if (outsz < 5) return;
    memcpy(out, "FEFF", 4);
    o = 4;
    while (*p && o + 5 < outsz) {
        o += (size_t)snprintf(out + o, outsz - o, "00%02X", *p);
        p++;
    }
    out[o] = 0;
}

static void emit_status(uint32_t status) {
    GpsStatus st;
    memset(&st, 0, sizeof(st));
    st.size = 0;
    st.status = (GpsStatusValue)status;
    if (g_gps.status_cb) g_gps.status_cb(&st);
}

static void handle_ni(struct reader* r, int with_ucs2) {
    GpsNiNotification ni;
    uint32_t id, flags;
    char req[512], text[2048];
    char reqhex[1100], texthex[4200];
    uint32_t req_len = 0, text_len = 0;
    uint32_t req_enc = GPS_NI_ENCODING_HEX, text_enc = GPS_NI_ENCODING_HEX;

    id = rd_int(r);
    flags = rd_int(r);
    rd_string(r, req, sizeof(req), &req_len);
    rd_string(r, text, sizeof(text), &text_len);
    if (!with_ucs2) {
        req_enc = rd_int(r);
        text_enc = rd_int(r);
    }
    if (r->err) return;
    if (with_ucs2) {
        ucs2_hex(req, reqhex, sizeof(reqhex));
        ucs2_hex(text, texthex, sizeof(texthex));
    }
    if (!g_gps.ni_notify_cb) return;

    memset(&ni, 0, sizeof(ni));
    ni.size = GPS_NI_NOTIFICATION_SIZE;
    ni.notification_id = (int)id;
    ni.ni_type = GPS_NI_TYPE;
    ni.notify_flags = (GpsNiNotifyFlags)ni_flags_from_wire(flags);
    ni.timeout = GPS_NI_TIMEOUT;
    ni.default_response = (GpsUserResponseType)GPS_NI_DEFAULT_RESPONSE;
    if (with_ucs2) {
        strncpy(ni.requestor_id, reqhex, sizeof(ni.requestor_id) - 1);
        strncpy(ni.text, texthex, sizeof(ni.text) - 1);
        ni.requestor_id_encoding = (GpsNiEncodingType)GPS_NI_ENCODING_HEX;
        ni.text_encoding = (GpsNiEncodingType)GPS_NI_ENCODING_HEX;
    } else {
        strncpy(ni.requestor_id, req, sizeof(ni.requestor_id) - 1);
        strncpy(ni.text, text, sizeof(ni.text) - 1);
        ni.requestor_id_encoding = (GpsNiEncodingType)req_enc;
        ni.text_encoding = (GpsNiEncodingType)text_enc;
    }
    g_gps.ni_notify_cb(&ni);
}

static void handle_agps_status_short(struct reader* r, int closed) {
    AGpsStatus st;
    uint32_t ip = 0;

    if (!closed) {
        ip = rd_int(r);
        (void)rd_int(r); /* second field not used by the stock HAL */
    }
    if (r->err || !g_gps.agps_status_cb) return;
    memset(&st, 0, sizeof(st));
    st.size = closed ? 8 : 12;
    st.type = 1;
    st.status = closed ? 2 : 1;
    st.ipaddr = ip;
    g_gps.agps_status_cb(&st);
}

static void handle_agps_status_v1(struct reader* r) {
    AGpsStatus st;
    const uint8_t* sa;

    sa = rd_raw(r, GPS_MNLD_AGPS_SOCKADDR_SIZE);
    if (!sa) return;
    memset(&st, 0, sizeof(st));
    st.size = 0x8c;
    st.type = 1;
    st.status = 1;
    memcpy(&st.addr, sa, GPS_MNLD_AGPS_SOCKADDR_SIZE);
    (void)rd_int(r); /* the stock HAL reads and discards this word */
    st.ipaddr = 0;
    if (r->err || !g_gps.agps_status_cb) return;
    g_gps.agps_status_cb(&st);
}

static void handle_location(struct reader* r) {
    const uint8_t* w;
    GpsLocation loc;

    w = rd_raw(r, GPS_MNLD_LOCATION_WIRE_SIZE);
    if (!w || r->err || !g_gps.location_cb) return;
    memset(&loc, 0, sizeof(loc));
    loc.size = 56;
    loc.flags = 1;
    memcpy(&loc.latitude, w + 0, 8);
    memcpy(&loc.longitude, w + 8, 8);
    if (w[0x10]) {
        loc.flags |= 2;
        memcpy(&loc.altitude, w + 0x18, 8);
    }
    if (w[0x20]) {
        loc.flags |= 4;
        memcpy(&loc.speed, w + 0x24, 4);
    }
    if (w[0x28]) {
        loc.flags |= 8;
        memcpy(&loc.bearing, w + 0x2c, 4);
    }
    if (w[0x30]) {
        loc.flags |= 0x10;
        memcpy(&loc.accuracy, w + 0x34, 4);
    }
    if (w[0x38]) memcpy(&loc.timestamp, w + 0x40, 8);
    g_gps.location_cb(&loc);
}

static void handle_navigation(struct reader* r) {
    const uint8_t* w;
    GpsNavigationMessage m;
    uint8_t* data = NULL;
    uint32_t dl;

    w = rd_raw(r, GPS_MNLD_NAVIGATION_WIRE_SIZE);
    if (!w || r->err || !g_gps.nav_active || !g_gps.nav_cb) return;
    memset(&m, 0, sizeof(m));
    m.size = 20;
    m.prn = (int8_t)w[5];
    m.type = (GpsNavigationMessageType)w[4];
    m.status = (NavigationMessageStatus)0;
    memcpy(&m.message_id, w + 6, 2);
    memcpy(&m.submessage_id, w + 8, 2);
    memcpy(&dl, w + 0xc, 4);
    m.data_length = dl;
    if (dl) {
        data = (uint8_t*)malloc(dl);
        if (data) memcpy(data, w + 0x10, dl);
    }
    m.data = data;
    g_gps.nav_cb(&m);
    free(data);
}

static void handle_request_location(void) {
    FILE* f;
    uint8_t st[GPS_MNLD_LOCATION_RECORD_SIZE];
    struct msgbuf b;

    f = fopen(g_gps_config.location_file, "r");
    if (!f) return;
    memset(st, 0, sizeof(st));
    if (fread(st, GPS_MNLD_LOCATION_RECORD_SIZE, 1, f) == 1) {
        st[0x1d] = (uint8_t)(g_gps.started ? 1 : 0);
        memset(&b, 0, sizeof(b));
        put_int(&b, GPS_MNLD_CMD_INJECT_LOCATION);
        put_struct(&b, st, sizeof(st));
        send_buffered(&b);
    }
    fclose(f);
}

int mnld_read_message(uint8_t* buf, size_t maxlen) {
    int fd = g_gps.mnld_fd;
    ssize_t r;
    int tries;

    if (fd < 0) return -1;
    for (;;) {
        r = read(fd, buf, maxlen);
        if (r >= 0) return (int)r;
        if (errno == EINTR) continue;
        if (errno == EAGAIN) {
            for (tries = 0; tries < 11; tries++) {
                usleep(100000);
                r = read(fd, buf, maxlen);
                if (r >= 0) return (int)r;
                if (errno != EAGAIN && errno != EINTR) return -1;
            }
        }
        return -1;
    }
}

void mnld_handle_message(const uint8_t* buf, size_t len) {
    struct reader r;
    uint32_t type;

    memset(&r, 0, sizeof(r));
    r.p = buf;
    r.len = len;
    type = rd_int(&r);
    if (r.err) return;

    switch (type) {
        case GPS_MNLD_MSG_EPO_UPDATE_OK:
            if (!g_gps.epo_flag_a && !g_gps.epo_flag_b) unlink(g_gps_config.epo_file);
            break;
        case GPS_MNLD_MSG_EPO_UPDATE_FAIL:
            break;
        case GPS_MNLD_MSG_MNLD_DIED:
            emit_status(2);
            emit_status(4);
            g_gps.start_flag = 0;
            pthread_mutex_lock(&g_gps.lock);
            pthread_cond_signal(&g_gps.cond_done);
            pthread_mutex_unlock(&g_gps.lock);
            if (g_gps.release_wakelock_cb) g_gps.release_wakelock_cb();
            break;
        case GPS_MNLD_MSG_ICON: {
            uint32_t icon = rd_int(&r);
            if (r.err) break;
            if (!g_gps.started) {
                if (icon == 1) {
                    emit_status(3);
                    emit_status(1);
                } else if (icon == 0) {
                    emit_status(4);
                    emit_status(2);
                }
            }
            break;
        }
        case GPS_MNLD_MSG_REQUEST_UTC:
            if (g_gps.request_utc_time_cb) g_gps.request_utc_time_cb();
            break;
        case GPS_MNLD_MSG_REQUEST_LOCATION:
            handle_request_location();
            break;
        case GPS_MNLD_MSG_MEASUREMENT_DATA: {
            const uint8_t* p;
            if (!g_gps.measurement_active || !g_gps.measurement_cb) break;
            /* The wire format is two structs (0x1b80 + 0x44); conversion
             * to GpsData was only read in the stock HAL and is not
             * implemented (SPEC.md section 7.4). Consume the bytes so later
             * messages are not misparsed. */
            p = rd_raw(&r, GPS_MNLD_MEASUREMENT_WIRE_A_SIZE);
            if (!p) break;
            p = rd_raw(&r, GPS_MNLD_MEASUREMENT_WIRE_B_SIZE);
            (void)p;
            break;
        }
        case GPS_MNLD_MSG_NAVIGATION_MESSAGE:
            handle_navigation(&r);
            break;
        case GPS_MNLD_MSG_NI_NOTIFICATION_UCS2:
            handle_ni(&r, 1);
            break;
        case GPS_MNLD_MSG_NI_NOTIFICATION_PLAIN:
            handle_ni(&r, 0);
            break;
        case GPS_MNLD_MSG_AGPS_DATA_CONN:
            handle_agps_status_short(&r, 0);
            break;
        case GPS_MNLD_MSG_AGPS_DATA_CONN_CLOSED:
            handle_agps_status_short(&r, 1);
            break;
        case GPS_MNLD_MSG_AGPS_RIL_REQUEST_SETID: {
            uint32_t f = rd_int(&r);
            if (!r.err && g_gps.ril_setid_cb) g_gps.ril_setid_cb(f);
            break;
        }
        case GPS_MNLD_MSG_AGPS_RIL_REQUEST_REFLOC: {
            uint32_t f = rd_int(&r);
            if (!r.err && g_gps.ril_refloc_cb) g_gps.ril_refloc_cb(f);
            break;
        }
        case GPS_MNLD_MSG_LOCATION:
            handle_location(&r);
            break;
        case GPS_MNLD_MSG_AGPS_DATA_CONN_V1:
            handle_agps_status_v1(&r);
            break;
        default:
            break;
    }
}
