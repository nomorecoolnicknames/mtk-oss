// SPDX-License-Identifier: Apache-2.0
#define _GNU_SOURCE
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <hardware/gps.h>
#include <hardware/hardware.h>

static int mnl_fd = -1;
static char g_root[256];

static void root_path(char* out, size_t outsz, const char* name) {
    snprintf(out, outsz, "%s/%s", g_root, name);
}

static void put32(unsigned char* b, size_t* p, uint32_t v) {
    memcpy(b + *p, &v, 4);
    *p += 4;
}

static void putstr(unsigned char* b, size_t* p, const char* s) {
    uint32_t l = (uint32_t)strlen(s) + 1;
    put32(b, p, l);
    memcpy(b + *p, s, l);
    *p += l;
}

static void mkmsg(unsigned char* b, size_t len, size_t* out, uint32_t cmd) {
    memset(b, 0, len);
    size_t p = 0;
    put32(b, &p, cmd);
    *out = p;
}

static void loc_cb(GpsLocation* l) {
    printf("CB location size=%zu flags=%u lat=%.6f lon=%.6f alt=%.2f spd=%.2f brg=%.2f acc=%.2f "
           "ts=%lld\n",
           l->size, l->flags, l->latitude, l->longitude, l->altitude, l->speed, l->bearing,
           l->accuracy, (long long)l->timestamp);
}

static void st_cb(GpsStatus* s) {
    printf("CB status size=%zu status=%u\n", s->size, s->status);
}

static void sv_cb(GpsSvStatus* s) {
    printf("CB sv size=%zu num=%d eph=%08x alm=%08x used=%08x", s->size, s->num_svs,
           s->ephemeris_mask, s->almanac_mask, s->used_in_fix_mask);
    for (int i = 0; i < s->num_svs; i++)
        printf(" [%d:%.1f,%.1f,%.1f]", s->sv_list[i].prn, s->sv_list[i].snr,
               s->sv_list[i].elevation, s->sv_list[i].azimuth);
    printf("\n");
}

static void gnss_sv_cb(GnssSvStatus* s) {
    printf("CB gnss_sv size=%zu num=%d", s->size, s->num_svs);
    for (int i = 0; i < s->num_svs; i++) {
        GnssSvInfo* x = &s->gnss_sv_list[i];
        printf(" [id=%d,c=%u,snr=%.1f,el=%.1f,az=%.1f,fl=%u]", x->svid, (unsigned)x->constellation,
               x->c_n0_dbhz, x->elevation, x->azimuth, (unsigned)x->flags);
    }
    printf("\n");
}

static void nmea_cb(GpsUtcTime t, const char* n, int l) {
    printf("CB nmea ts=%lld len=%d [%.*s]\n", (long long)t, l, l, n);
}

static void cap_cb(uint32_t c) {
    printf("CB capabilities %u\n", c);
}

static void acq_cb(void) {
    printf("CB acquire wl\n");
}

static void rel_cb(void) {
    printf("CB release wl\n");
}

typedef void (*start_fn)(void*);

static pthread_t create_thread_cb(const char* name, start_fn start, void* arg) {
    printf("CB create_thread name=%s\n", name);
    pthread_t t;
    pthread_create(&t, NULL, (void* (*)(void*))start, arg);
    return t;
}

static void utc_cb(void) {
    printf("CB request utc\n");
}

static void ni_cb(GpsNiNotification* n) {
    printf("CB ni size=%zu id=%d type=%u flags=%u timeout=%d def=%d reqenc=%d txtenc=%d "
           "req=[%.*s] text=[%.*s]\n",
           n->size, n->notification_id, n->ni_type, n->notify_flags, n->timeout,
           n->default_response, n->requestor_id_encoding, n->text_encoding, 64, n->requestor_id, 64,
           n->text);
}

static void agps_cb(AGpsStatus* s) {
    unsigned char* p = (unsigned char*)s;
    size_t l = s->size;
    if (l > 20) l = 20;
    if (l > sizeof(*s)) l = sizeof(*s);
    printf("CB agps size=%zu raw:", s->size);
    for (size_t i = 0; i < l; i++) printf(" %02x", p[i]);
    printf("\n");
}

static void setid_cb(uint32_t f) {
    printf("CB setid flags=0x%x\n", f);
}

static void refloc_cb(uint32_t f) {
    printf("CB refloc flags=0x%x\n", f);
}

static void meas_cb(GpsData* d) {
    printf("CB meas size=%zu count=%zu\n", d->size, d->measurement_count);
}

static void nav_cb(GpsNavigationMessage* m) {
    printf("CB nav size=%zu prn=%d type=%u status=%u msgid=%d sub=%d len=%zu data:", m->size,
           m->prn, m->type, m->status, m->message_id, m->submessage_id, m->data_length);
    if (m->data)
        for (size_t i = 0; i < m->data_length && i < 40; i++) printf(" %02x", m->data[i]);
    printf("\n");
}

static int mk_mnld(void) {
    struct sockaddr_un u;
    char path[512];

    mnl_fd = socket(AF_UNIX, SOCK_DGRAM, 0);
    memset(&u, 0, sizeof(u));
    u.sun_family = AF_UNIX;
    root_path(path, sizeof(path), "hal2mnld");
    strncpy(u.sun_path, path, sizeof(u.sun_path) - 1);
    unlink(u.sun_path);
    if (bind(mnl_fd, (struct sockaddr*)&u, sizeof(sa_family_t) + strlen(u.sun_path) + 1))
        perror("bind hal2mnld");
    return mnl_fd;
}

static void drain_pkt(const char* tag, const unsigned char* b, size_t n) {
    int loc = strstr(tag, "inject_loc") != NULL || (n == 1024 && b[0] == 0x47);
    printf("SEND %s len=%zu:", tag, n);
    size_t lim = n < 40 ? n : 40;
    for (size_t i = 0; i < lim; i++) {
        if (loc && ((i >= 24 && i < 32) || i >= 34))
            printf(" xx");
        else
            printf(" %02x", b[i]);
    }
    if (n > lim) printf(" ...");
    printf("\n");
}

static void drain(const char* tag) {
    unsigned char b[16384];
    struct sockaddr_un u;
    usleep(30000);
    for (int i = 0; i < 20; i++) {
        socklen_t l = sizeof(u);
        ssize_t n = recvfrom(mnl_fd, b, sizeof(b), MSG_DONTWAIT, (struct sockaddr*)&u, &l);
        if (n < 0) break;
        drain_pkt(tag, b, (size_t)n);
    }
}

static void send_hal(const void* data, size_t n) {
    int s = socket(AF_UNIX, SOCK_DGRAM, 0);
    struct sockaddr_un u;
    char path[512];
    memset(&u, 0, sizeof(u));
    u.sun_family = AF_UNIX;
    root_path(path, sizeof(path), "mnld2hal");
    strncpy(u.sun_path, path, sizeof(u.sun_path) - 1);
    ssize_t z = sendto(s, data, n, 0, (struct sockaddr*)&u,
                       sizeof(sa_family_t) + strlen(u.sun_path) + 1);
    if (z < 0) printf("SEND_HAL_FAIL len=%zu\n", n);
    close(s);
    usleep(60000);
}

static void dump_location_dat(const char* tag) {
    unsigned char b[32];
    char path[512];
    root_path(path, sizeof(path), "LOCATION.DAT");
    FILE* f = fopen(path, "rb");
    if (!f) {
        printf("FILE %s absent\n", tag);
        return;
    }
    size_t n = fread(b, 1, 32, f);
    fclose(f);
    printf("FILE %s len=%zu:", tag, n);
    for (size_t i = 0; i < n; i++) {
        if ((i >= 20 && i < 28) || i >= 30)
            printf(" xx");
        else
            printf(" %02x", b[i]);
    }
    printf("\n");
}

static const char* nmea_fixture =
        "$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*47\n"
        "$GPGSA,A,3,04,05,,09,12,,,24,,,,,2.5,1.3,2.1*39\n"
        "$GPGSV,2,1,08,01,40,083,42,02,17,308,40,03,07,344,38,04,47,120,44*73\n"
        "$GPGSV,2,2,08,05,10,023,35,09,25,140,37,12,33,200,41,24,20,060,36*7A\n"
        "$GPRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,230326,003.1,W*6A\n";

static const char* nmea_fixture_all =
        "$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*47\n"
        "$GPGSA,A,3,01,02,03,04,05,06,07,08,09,10,11,12,2.5,1.3,2.1*00\n"
        "$GPGSV,1,1,04,01,40,083,42,02,17,308,40,03,07,344,38,04,47,120,44*00\n"
        "$GPRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,230326,003.1,W*00\n";

int main(int argc, char** argv) {
    const char* env_root;
    const char* mode = argc > 1 ? argv[1] : "full";
    const char* path = argc > 2 ? argv[2] : NULL;
    if (!path) {
        printf("usage: gpsdiff <mode> <hal.so>\n");
        return 2;
    }
    setvbuf(stdout, NULL, _IONBF, 0);
    env_root = getenv("GPSDIFF_ROOT");
    if (!env_root || !*env_root) env_root = "/tmp/mtkoss-gps";
    snprintf(g_root, sizeof(g_root), "%s", env_root);
    mk_mnld();

    void* h = dlopen(path, RTLD_NOW);
    if (!h) {
        printf("dlopen failed: %s\n", dlerror());
        return 1;
    }
    struct hw_module_t* m = (struct hw_module_t*)dlsym(h, "HMI");
    struct gps_device_t* gd = NULL;
    if (!m || m->methods->open(m, "gps", (struct hw_device_t**)&gd)) {
        printf("open failed\n");
        return 1;
    }
    const GpsInterface* gi = gd->get_gps_interface(gd);
    int (*gw)(const char*, size_t) =
            (int (*)(const char*, size_t))dlsym(RTLD_DEFAULT, "sim_gps_write");

    int cbsz = 40;
    if (!strcmp(mode, "nmea44")) cbsz = 44;
    if (!strcmp(mode, "cb48")) cbsz = 48;

    GpsCallbacks cb;
    memset(&cb, 0, sizeof(cb));
    cb.size = (size_t)cbsz;
    cb.location_cb = loc_cb;
    cb.status_cb = st_cb;
    cb.sv_status_cb = sv_cb;
    cb.nmea_cb = nmea_cb;
    cb.set_capabilities_cb = cap_cb;
    cb.acquire_wakelock_cb = acq_cb;
    cb.release_wakelock_cb = rel_cb;
    cb.create_thread_cb = create_thread_cb;
    cb.request_utc_time_cb = utc_cb;
    if (cbsz == 44) {
        ((void**)&cb)[10] = (void*)gnss_sv_cb;
    } else if (cbsz == 48) {
        cb.gnss_sv_status_cb = gnss_sv_cb;
    }

    int r = gi->init(&cb);
    printf("init=%d\n", r);
    drain("init");

    if (!strcmp(mode, "cb48")) {
        if (r == 0) {
            if (gw) gw(nmea_fixture, strlen(nmea_fixture));
            usleep(200000);
        }
        printf("END\n");
        _exit(0);
    }
    if (!strcmp(mode, "nmea40") || !strcmp(mode, "nmea44") || !strcmp(mode, "nmea_all")) {
        const char* fx = !strcmp(mode, "nmea_all") ? nmea_fixture_all : nmea_fixture;
        if (gw) gw(fx, strlen(fx));
        usleep(200000);
        drain("nmea");
        printf("END\n");
        _exit(0);
    }

    if (gw) gw(nmea_fixture, strlen(nmea_fixture));
    usleep(200000);
    drain("nmea");

    printf("start=%d\n", gi->start());
    drain("start");
    usleep(100000);

    printf("posmode=%d\n", gi->set_position_mode(GPS_POSITION_MODE_MS_BASED,
                                                 GPS_POSITION_RECURRENCE_PERIODIC, 250, 50, 1000));
    drain("posmode");
    printf("inject_time=%d\n", gi->inject_time(1234567890123LL, 1234567890456LL, 77));
    drain("inject_time");
    printf("inject_loc=%d\n", gi->inject_location(48.1173, 11.516667, 12.5f));
    drain("inject_loc");
    dump_location_dat("inject_loc");

    int flags[] = {0x400, 0x1, 0x7d, 0xffff, 0x3f, 0};
    for (int i = 0; flags[i]; i++) {
        printf("delete=0x%x\n", flags[i]);
        gi->delete_aiding_data((GpsAidingData)flags[i]);
        drain("delete");
    }

    const char* names[] = {"gps-xtra",
                           "agps",
                           "gps-ni",
                           "agps_ril",
                           "supl-certificate",
                           "gps_measurement",
                           "gps_navigation_message",
                           "gps-debug",
                           "bogus",
                           NULL};
    for (int i = 0; names[i]; i++) {
        const void* p = gi->get_extension(names[i]);
        printf("EXT %s = %d\n", names[i], p != NULL);
    }

    const AGpsInterface* ai = gi->get_extension("agps");
    if (ai) {
        AGpsCallbacks ac = {agps_cb, create_thread_cb};
        ai->init(&ac);
        printf("agps_open=%d\n", ai->data_conn_open("internet"));
        drain("agps_open");
        printf("agps_open_apn=%d\n", ai->data_conn_open_with_apn_ip_type("internet", 1));
        drain("agps_open2");
        printf("agps_closed=%d\n", ai->data_conn_closed());
        drain("agps_closed");
        printf("agps_failed=%d\n", ai->data_conn_failed());
        drain("agps_failed");
        printf("agps_server=%d\n", ai->set_server(AGPS_TYPE_SUPL, "supl.google.com", 7275));
        drain("agps_server");
    }
    const AGpsRilInterface* ri = gi->get_extension("agps_ril");
    if (ri) {
        AGpsRilCallbacks rc = {setid_cb, refloc_cb, create_thread_cb};
        ri->init(&rc);
        AGpsRefLocation rl;
        memset(&rl, 0, sizeof(rl));
        rl.type = AGPS_REF_LOCATION_TYPE_GSM_CELLID;
        rl.u.cellID.mcc = 460;
        rl.u.cellID.mnc = 1;
        rl.u.cellID.lac = 123;
        rl.u.cellID.cid = 4567;
        ri->set_ref_location(&rl, sizeof(rl));
        drain("ril_refloc");
        ri->set_set_id(AGPS_SETID_TYPE_IMSI, "460010123456789");
        drain("ril_setid");
        uint8_t msg[] = {1, 2, 3, 4, 5};
        ri->ni_message(msg, sizeof(msg));
        drain("ril_ni");
        ri->update_network_state(1, 1, 0, "wifi");
        drain("ril_netstate");
        ri->update_network_state(0, 0, 0, NULL);
        drain("ril_netstate0");
        ri->update_network_availability(1, "internet");
        drain("ril_avail");
        ri->update_network_availability(0, NULL);
        drain("ril_avail0");
    }
    const GpsNiInterface* ni = gi->get_extension("gps-ni");
    if (ni) {
        GpsNiCallbacks nc = {ni_cb, create_thread_cb};
        ni->init(&nc);
        ni->respond(42, GPS_NI_RESPONSE_ACCEPT);
        drain("ni_resp");
    }
    const SuplCertificateInterface* si = gi->get_extension("supl-certificate");
    if (si) {
        unsigned char cert[9] = {0, 1, 2, 3, 4, 5, 6, 7, 8};
        DerEncodedCertificate dc;
        dc.length = sizeof(cert);
        dc.data = cert;
        printf("cert_install=%d\n", si->install_certificates(&dc, 1));
        drain("cert_install");
        Sha1CertificateFingerprint fp;
        memset(&fp, 0xaa, sizeof(fp));
        printf("cert_revoke=%d\n", si->revoke_certificates(&fp, 1));
        drain("cert_revoke");
    }
    const GpsMeasurementInterface* mi = gi->get_extension("gps_measurement");
    if (mi) {
        GpsMeasurementCallbacks mc;
        memset(&mc, 0, sizeof(mc));
        mc.size = sizeof(mc);
        mc.measurement_callback = meas_cb;
        printf("meas_init=%d\n", mi->init(&mc));
        drain("meas_init");
        mi->close();
        drain("meas_close");
    }
    const GpsNavigationMessageInterface* nvi = gi->get_extension("gps_navigation_message");
    if (nvi) {
        GpsNavigationMessageCallbacks nc;
        memset(&nc, 0, sizeof(nc));
        nc.size = sizeof(nc);
        nc.navigation_message_callback = nav_cb;
        printf("nav_init=%d\n", nvi->init(&nc));
        drain("nav_init");
    }
    const GpsXtraInterface* xi = gi->get_extension("gps-xtra");
    if (xi) {
        GpsXtraCallbacks xc;
        memset(&xc, 0, sizeof(xc));
        printf("xtra_init=%d\n", xi->init(&xc));
        drain("xtra_init");
        char d[4] = {1, 2, 3, 4};
        printf("xtra_inject=%d\n", xi->inject_xtra_data(d, 4));
        drain("xtra_inject");
    }

    unsigned char b[9000];
    size_t p;
    mkmsg(b, 1024, &p, 0xe7);
    put32(b, &p, 0x01020304);
    put32(b, &p, 0x0a0b0c0d);
    send_hal(b, 1024);
    mkmsg(b, 1024, &p, 0xe8);
    send_hal(b, 1024);
    mkmsg(b, 1024, &p, 0xed);
    {
        unsigned char sa[128];
        memset(sa, 0, sizeof(sa));
        sa[0] = 2;
        sa[1] = 0;
        sa[2] = 0x12;
        sa[3] = 0x34;
        memcpy(b + p, sa, 128);
        p += 128;
        put32(b, &p, 0x55667788);
    }
    send_hal(b, 1024);
    mkmsg(b, 1024, &p, 0xe9);
    put32(b, &p, 0x11111111);
    send_hal(b, 1024);
    mkmsg(b, 1024, &p, 0xea);
    put32(b, &p, 0x22222222);
    send_hal(b, 1024);
    for (int fl = 1; fl <= 4; fl++) {
        mkmsg(b, 1024, &p, 0xe6);
        put32(b, &p, 100 + fl);
        put32(b, &p, (uint32_t)fl);
        putstr(b, &p, "REQ");
        putstr(b, &p, "TEXT");
        send_hal(b, 1024);
    }
    mkmsg(b, 1024, &p, 0xec);
    put32(b, &p, 200);
    put32(b, &p, 1);
    putstr(b, &p, "REQ2");
    putstr(b, &p, "TEXT2");
    put32(b, &p, 3);
    put32(b, &p, 3);
    send_hal(b, 1024);
    mkmsg(b, 1024, &p, 0xeb);
    {
        unsigned char wl[0x48];
        memset(wl, 0, sizeof(wl));
        double lat = 48.1173, lon = 11.516667, alt = 545.4;
        memcpy(wl + 0, &lat, 8);
        memcpy(wl + 8, &lon, 8);
        wl[0x10] = 1;
        memcpy(wl + 0x18, &alt, 8);
        wl[0x20] = 1;
        float spd = 22.4f, brg = 84.4f, acc = 1.5f;
        memcpy(wl + 0x24, &spd, 4);
        wl[0x28] = 1;
        memcpy(wl + 0x2c, &brg, 4);
        wl[0x30] = 1;
        memcpy(wl + 0x34, &acc, 4);
        wl[0x38] = 1;
        int64_t ts = 1234567890123LL;
        memcpy(wl + 0x40, &ts, 8);
        memcpy(b + p, wl, 0x48);
        p += 0x48;
    }
    send_hal(b, 1024);
    mkmsg(b, 1024, &p, 0x48);
    send_hal(b, 1024);
    mkmsg(b, 1024, &p, 0x42);
    put32(b, &p, 1);
    send_hal(b, 1024);
    mkmsg(b, 1024, &p, 0x42);
    put32(b, &p, 0);
    send_hal(b, 1024);
    mkmsg(b, 1024, &p, 0x36);
    send_hal(b, 1024);
    mkmsg(b, 1024, &p, 0x38);
    send_hal(b, 1024);
    mkmsg(b, 300, &p, 0x77);
    {
        unsigned char nv[0x38];
        memset(nv, 0, sizeof(nv));
        nv[4] = 7;
        nv[5] = 1;
        int16_t mid = 12, sub = 3;
        memcpy(nv + 6, &mid, 2);
        memcpy(nv + 8, &sub, 2);
        uint32_t dl = 4;
        memcpy(nv + 0xc, &dl, 4);
        nv[0x10] = 0xde;
        nv[0x11] = 0xad;
        nv[0x12] = 0xbe;
        nv[0x13] = 0xef;
        memcpy(b + p, nv, 0x38);
        p += 0x38;
    }
    send_hal(b, 300);
    mkmsg(b, 1024, &p, 0x49);
    send_hal(b, 1024);
    dump_location_dat("after_49");

    printf("stop=%d\n", gi->stop());
    drain("stop");
    usleep(100000);

    mkmsg(b, 1024, &p, 0x41);
    send_hal(b, 1024);
    usleep(100000);
    printf("cleanup\n");
    gi->cleanup();
    drain("cleanup");
    printf("END\n");
    _exit(0);
}
