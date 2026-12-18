// SPDX-License-Identifier: Apache-2.0
#define _GNU_SOURCE

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <cutils/properties.h>

#include "gps_framework.h"
#include "gps_hal.h"
#include "gps_mnld.h"
#include "gps_nmea.h"

#define MAX_FIELDS GPS_NMEA_MAX_FIELDS

struct field {
    const char* s;
    const char* e;
};

static int64_t days_from_civil(int y, unsigned m, unsigned d) {
    y -= m <= 2;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (int64_t)era * 146097 + (int64_t)doe - 719468;
}

static int64_t utc_epoch(int y, int mon, int day, int h, int mi, int s) {
    return days_from_civil(y, (unsigned)mon, (unsigned)day) * 86400LL + (int64_t)h * 3600 +
           (int64_t)mi * 60 + s;
}

static int slice_int(struct field f) {
    int neg = 0;
    int v = 0;
    int digits = 0;
    const char* p = f.s;

    if (p >= f.e) return -1;
    if (*p == '-') {
        neg = 1;
        p++;
    }
    while (p < f.e) {
        if (*p < '0' || *p > '9') return -1;
        v = v * 10 + (*p - '0');
        digits++;
        p++;
    }
    if (!digits) return -1;
    return neg ? -v : v;
}

static double slice_double(struct field f) {
    char tmp[16];
    size_t n = (size_t)(f.e - f.s);
    if (n == 0 || n > 15) return 0.0;
    memcpy(tmp, f.s, n);
    tmp[n] = 0;
    return strtod(tmp, NULL);
}

static void nmea_add(struct nmea_state* st, char c) {
    if (st->line_overflow) return;
    if (st->line_len >= (int)sizeof(st->line) - 1) {
        st->line_overflow = 1;
        st->line_len = 0;
        return;
    }
    st->line[st->line_len++] = c;
}

static void update_time(struct nmea_state* st, struct field f) {
    int h, mi, sec;
    int y, mon, day;
    int64_t ep;
    size_t n = (size_t)(f.e - f.s);

    if (n < 6) return;
    h = (f.s[0] - '0') * 10 + (f.s[1] - '0');
    mi = (f.s[2] - '0') * 10 + (f.s[3] - '0');
    sec = (f.s[4] - '0') * 10 + (f.s[5] - '0');
    if (h > 23 || mi > 59 || sec > 60) return;
    if (!st->have_date) {
        time_t now = time(NULL);
        struct tm tmv;
        if (gmtime_r(&now, &tmv)) {
            st->year = tmv.tm_year + 1900;
            st->mon = tmv.tm_mon + 1;
            st->day = tmv.tm_mday;
            st->have_date = 1;
        }
    }
    y = st->year;
    mon = st->mon;
    day = st->day;
    ep = utc_epoch(y, mon, day, h, mi, sec);
    st->timestamp_ms = ep * 1000LL;
}

static void update_latlong(struct nmea_state* st, struct field latf, char ns, struct field lonf,
                           char ew) {
    double lat = slice_double(latf);
    double lon = slice_double(lonf);
    double deg, mins;

    deg = floor(lat / 100.0);
    mins = lat - deg * 100.0;
    lat = deg + mins / 60.0;
    if (ns == 'S') lat = -lat;

    deg = floor(lon / 100.0);
    mins = lon - deg * 100.0;
    lon = deg + mins / 60.0;
    if (ew == 'W') lon = -lon;

    st->latitude = lat;
    st->longitude = lon;
    st->flags |= 0x1;
}

static void update_date(struct nmea_state* st, struct field f) {
    int d, m, y;

    if ((size_t)(f.e - f.s) != 6) return;
    if (f.s[0] < '0' || f.s[0] > '9' || f.s[1] < '0' || f.s[1] > '9' || f.s[2] < '0' ||
        f.s[2] > '9' || f.s[3] < '0' || f.s[3] > '9' || f.s[4] < '0' || f.s[4] > '9' ||
        f.s[5] < '0' || f.s[5] > '9')
        return;
    d = (f.s[0] - '0') * 10 + (f.s[1] - '0');
    m = (f.s[2] - '0') * 10 + (f.s[3] - '0');
    y = 2000 + (f.s[4] - '0') * 10 + (f.s[5] - '0');
    if (m < 1 || m > 12 || d < 1 || d > 31) return;
    st->year = y;
    st->mon = m;
    st->day = d;
    st->have_date = 1;
}

static int split_fields(struct nmea_state* st, struct field* out, int max) {
    const char* b = st->line;
    const char* e = st->line + st->line_len;
    int n = 0;
    const char* p;

    /* Strip trailing newline/CR, leading '$' and checksum '*XX'. */
    while (e > b && (e[-1] == '\n' || e[-1] == '\r')) e--;
    if (b < e && *b == '$') b++;
    if (e - b >= 3 && e[-3] == '*') e -= 3;

    p = b;
    while (p <= e && n < max) {
        const char* comma = memchr(p, ',', (size_t)(e - p));
        out[n].s = p;
        out[n].e = comma ? comma : e;
        n++;
        if (!comma) break;
        p = comma + 1;
    }
    return n;
}

static char field_char(struct field* f, int i, int n) {
    if (i < 0 || i >= n) return 0;
    if (f[i].s >= f[i].e) return 0;
    return f[i].s[0];
}

static int field_empty(struct field* f, int i, int n) {
    return i < 0 || i >= n || f[i].s >= f[i].e;
}

static void parse_gga(struct nmea_state* st, struct field* f, int n) {
    if (n < 10) return;
    update_time(st, f[1]);
    if (!field_empty(f, 2, n) && !field_empty(f, 4, n))
        update_latlong(st, f[2], field_char(f, 3, n), f[4], field_char(f, 5, n));
    if (!field_empty(f, 9, n)) {
        st->flags |= 0x2;
        st->altitude = slice_double(f[9]);
    }
}

static void parse_gsa(struct nmea_state* st, struct field* f, int n, int bd) {
    int fix;
    int i;

    if (n < 3) return;
    fix = slice_int(f[2]);
    st->fix_mode = fix;
    if (fix != 2 && fix != 3) return;
    for (i = 3; i < 15; i++) {
        int id;
        if (field_empty(f, i, n)) break;
        id = slice_int(f[i]);
        if (id < 0) break;
        if (bd) id += GPS_NMEA_BD_OFFSET;
        if (id >= 1 && id <= 32) {
            st->sv_used[id] = 1;
        } else if (id >= GPS_NMEA_QZSS_MIN && id <= GPS_NMEA_QZSS_MAX) {
            st->sv_used[id] = 0;
        } else if ((id >= GPS_NMEA_GLONASS_MIN && id <= GPS_NMEA_GLONASS_MAX) ||
                   (id >= GPS_NMEA_BD_MIN && id <= GPS_NMEA_BD_MAX)) {
            if (id <= GPS_NMEA_MAX_SV_BITS - 1) st->sv_used[id] = 1;
        } else {
            break;
        }
    }
}

static void parse_rmc(struct nmea_state* st, struct field* f, int n) {
    if (n < 10) return;
    if (field_char(f, 2, n) != 'A') return;
    update_date(st, f[9]);
    update_time(st, f[1]);
    if (!field_empty(f, 3, n) && !field_empty(f, 5, n))
        update_latlong(st, f[3], field_char(f, 4, n), f[5], field_char(f, 6, n));
    if (!field_empty(f, 7, n)) {
        st->flags |= 0x4;
        st->speed = (float)(slice_double(f[7]) / GPS_NMEA_SPEED_DIVISOR);
    }
    if (!field_empty(f, 8, n)) {
        st->flags |= 0x8;
        st->bearing = (float)slice_double(f[8]);
    }
}

static void parse_gsv(struct nmea_state* st, struct field* f, int n) {
    int total, idx, expected;
    int i, base;
    int blocks;

    if (n < 4) return;
    total = slice_int(f[1]);
    idx = slice_int(f[2]);
    expected = slice_int(f[3]);
    if (total <= 0 || idx <= 0 || idx > total) return;
    if (idx == 1) st->sv_count = 0;
    blocks = (n - 4) / 4;
    if (blocks > 4) blocks = 4;
    for (i = 0; i < blocks; i++) {
        int prn, elev, azim, snr;
        base = 4 + i * 4;
        if (field_empty(f, base, n) || field_empty(f, base + 1, n) || field_empty(f, base + 2, n) ||
            field_empty(f, base + 3, n))
            break;
        prn = slice_int(f[base]);
        elev = slice_int(f[base + 1]);
        azim = slice_int(f[base + 2]);
        snr = slice_int(f[base + 3]);
        if (prn <= 0 || (prn >= GPS_NMEA_QZSS_MIN && prn <= GPS_NMEA_QZSS_MAX) ||
            prn > GPS_NMEA_MAX_PRN)
            continue;
        if (st->sv_count >= GNSS_MAX_SVS) break;
        st->sv[st->sv_count].prn = prn;
        st->sv[st->sv_count].elevation = (float)elev;
        st->sv[st->sv_count].azimuth = (float)azim;
        st->sv[st->sv_count].snr = (float)snr;
        st->sv_count++;
    }
    if (idx == total) {
        if (expected != st->sv_count) st->sv_count = 0;
    }
}

static void parse_accuracy(struct nmea_state* st, struct field* f, int n) {
    if (n < 2 || field_empty(f, 1, n)) return;
    if (st->fix_mode != 2 && st->fix_mode != 3) return;
    st->accuracy = (float)slice_double(f[1]);
    st->flags |= 0x10;
}

static uint32_t used_mask32(struct nmea_state* st) {
    uint32_t m = 0;
    int i;
    for (i = 1; i <= 32; i++)
        if (st->sv_used[i]) m |= (1U << (i - 1));
    return m;
}

static void write_location_dat_nmea(struct nmea_state* st) {
    FILE* fp;
    uint8_t b[GPS_MNLD_LOCATION_RECORD_SIZE];
    int64_t sec, nsec;

    memset(b, 0, sizeof(b));
    memcpy(b + 0, &st->latitude, 8);
    memcpy(b + 8, &st->longitude, 8);
    memcpy(b + 0x10, &st->accuracy, 4);
    sec = st->timestamp_ms / 1000;
    nsec = (st->timestamp_ms % 1000) * 1000000LL;
    memcpy(b + 0x14, &sec, 4);
    memcpy(b + 0x18, &nsec, 4);
    b[0x1c] = 1;
    b[0x1d] = (uint8_t)(g_gps.started ? 1 : 0);
    fp = fopen(g_gps_config.location_file, "w");
    if (!fp) return;
    fwrite(b, GPS_MNLD_LOCATION_RECORD_SIZE, 1, fp);
    fclose(fp);
}

static void emit_location(struct nmea_state* st) {
    GpsLocation loc;
    char prop[PROP_VALUE_MAX];

    memset(&loc, 0, sizeof(loc));
    loc.size = 0; /* The NMEA path leaves GpsLocation.size at 0 (SPEC.md section 5.4). */
    loc.flags = st->flags;
    loc.latitude = st->latitude;
    loc.longitude = st->longitude;
    loc.altitude = st->altitude;
    loc.speed = st->speed;
    loc.bearing = st->bearing;
    loc.accuracy = st->accuracy;
    loc.timestamp = st->timestamp_ms;
    if (g_gps.location_cb) g_gps.location_cb(&loc);

    write_location_dat_nmea(st);

    {
        /* A short property value leaves buf[index] NUL; subtracting '0'
         * yields a nonzero value and sends message 0x40 (SPEC.md section
         * 5.4). */
        memset(prop, 0, sizeof(prop));
        if (property_get(GPS_PROP_MNL, prop, "") > 0) {
            int v = (int)(unsigned char)prop[GPS_PROP_MNL_FORWARD_INDEX] - '0';
            if (v != 0) proto_update_location_to_mnld(st->latitude, st->longitude);
        }
    }
}

static void emit_sv(struct nmea_state* st) {
    if (st->sv_count <= 0) return;
    if (g_gps.modern_sv) {
        GnssSvStatus ss;
        int i, n = st->sv_count;
        if (n > GNSS_MAX_SVS) n = GNSS_MAX_SVS;
        memset(&ss, 0, sizeof(ss));
        /* Stock writes the legacy 256-entry size; Android 11 uses the entry
         * layout and num_svs (SPEC.md sections 2.3 and 5.4). */
        ss.size = GPS_FRAMEWORK_GNSS_SV_STATUS_SIZE;
        ss.num_svs = n;
        for (i = 0; i < n; i++) {
            ss.gnss_sv_list[i].svid = (int16_t)st->sv[i].prn;
            ss.gnss_sv_list[i].constellation = 0;
            ss.gnss_sv_list[i].c_n0_dbhz = st->sv[i].snr;
            ss.gnss_sv_list[i].elevation = st->sv[i].elevation;
            ss.gnss_sv_list[i].azimuth = st->sv[i].azimuth;
            ss.gnss_sv_list[i].flags = 0;
        }
        if (g_gps.gnss_sv_status_cb) g_gps.gnss_sv_status_cb(&ss);
    } else {
        GpsSvStatus sv;
        int i, n = st->sv_count;
        if (n > GPS_MAX_SVS) n = GPS_MAX_SVS;
        memset(&sv, 0, sizeof(sv));
        sv.size = 0;
        sv.num_svs = n;
        for (i = 0; i < n; i++) {
            sv.sv_list[i].size = 0;
            sv.sv_list[i].prn = st->sv[i].prn;
            sv.sv_list[i].snr = st->sv[i].snr;
            sv.sv_list[i].elevation = st->sv[i].elevation;
            sv.sv_list[i].azimuth = st->sv[i].azimuth;
        }
        sv.ephemeris_mask = 0;
        sv.almanac_mask = 0;
        sv.used_in_fix_mask = used_mask32(st);
        if (g_gps.sv_status_cb) g_gps.sv_status_cb(&sv);
    }
    st->sv_count = 0;
    memset(st->sv_used, 0, sizeof(st->sv_used));
}

static void nmea_parse_line(struct nmea_state* st) {
    struct field f[MAX_FIELDS];
    int n;
    const char* sid;
    size_t sidlen;
    int bd = 0;
    char line_copy[GPS_NMEA_LINE_MAX];
    int line_len = st->line_len;

    memcpy(line_copy, st->line, (size_t)line_len);
    line_copy[line_len] = 0;

    n = split_fields(st, f, MAX_FIELDS);
    if (n > 0) {
        sid = f[0].s;
        sidlen = (size_t)(f[0].e - f[0].s);
        if (sidlen >= 2 && sid[0] == 'B' && sid[1] == 'D') bd = 1;
        if (sidlen >= 5 && !memcmp(sid + 2, "GGA", 3)) {
            parse_gga(st, f, n);
        } else if (sidlen >= 5 && !memcmp(sid + 2, "GSA", 3)) {
            parse_gsa(st, f, n, bd);
        } else if (sidlen >= 5 && !memcmp(sid + 2, "RMC", 3)) {
            parse_rmc(st, f, n);
        } else if (sidlen >= 5 && !memcmp(sid + 2, "GSV", 3)) {
            parse_gsv(st, f, n);
        } else if (sidlen == 8 && !memcmp(sid, "ACCURACY", 8)) {
            parse_accuracy(st, f, n);
        }
    }

    if (st->end_tag) {
        if ((st->fix_mode == 2 || st->fix_mode == 3) && st->flags != 0) emit_location(st);
        if (st->sv_count > 0) emit_sv(st);
    }
    if (g_gps.nmea_cb) g_gps.nmea_cb(st->timestamp_ms, line_copy, line_len);
}

void nmea_state_init(struct nmea_state* st) {
    time_t now = time(NULL);
    struct tm tmv;
    memset(st, 0, sizeof(*st));
    if (gmtime_r(&now, &tmv)) {
        st->year = tmv.tm_year + 1900;
        st->mon = tmv.tm_mon + 1;
        st->day = tmv.tm_mday;
        st->have_date = 1;
    }
    st->timestamp_ms = (int64_t)now * 1000;
}

void nmea_process_chunk(struct nmea_state* st, const uint8_t* data, size_t len) {
    size_t i;

    st->end_tag = 0;
    for (i = 0; i < len; i++) {
        char c = (char)data[i];
        if (i == len - 1) st->end_tag = 1;
        if (c == '\n') {
            if (st->line_overflow) {
                st->line_len = 0;
                st->line_overflow = 0;
                continue;
            }
            nmea_add(st, c);
            if (st->line_len > 0) nmea_parse_line(st);
            st->line_len = 0;
            continue;
        }
        nmea_add(st, c);
    }
}
