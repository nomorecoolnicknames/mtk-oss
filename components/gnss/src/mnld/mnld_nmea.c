// SPDX-License-Identifier: Apache-2.0
//
// The NMEA pipe: mnld writes text sentences to /dev/gps, the driver buffers
// them and the GPS HAL reads them back (SPEC.md section 8.1).  The sentence
// set, its order and the field layout are the ones the recorded daemon emits;
// the values come from this daemon's own state, so a phone with no fix prints
// the same "no fix" shape the recording has.

#include "mnld.h"

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

int mnld_nmea_open(mnld_state_t *st)
{
    st->nmea_fd = open(st->cfg.nmea_dev, O_WRONLY | O_CLOEXEC);
    if (st->nmea_fd < 0) {
        mnld_log(&st->cfg, "nmea: %s: %s", st->cfg.nmea_dev, strerror(errno));
        return -1;
    }
    return 0;
}

void mnld_nmea_close(mnld_state_t *st)
{
    if (st->nmea_fd >= 0) {
        close(st->nmea_fd);
        st->nmea_fd = -1;
    }
}

/* XOR checksum over the bytes between '$' and '*'. */
static void nmea_finish(char *line, size_t cap)
{
    size_t n = strlen(line);
    if (n < 2 || n + 4 > cap)
        return;
    unsigned sum = 0;
    for (size_t i = 1; i < n; i++)
        sum ^= (unsigned char)line[i];
    snprintf(line + n, cap - n, "*%02X\r\n", sum & 0xFFu);
}

/* Checksum one sentence and append it, with its CR LF, to the output buffer. */
static void nmea_append(char *out, size_t cap, size_t *used, const char *line)
{
    char tmp[160];
    snprintf(tmp, sizeof(tmp), "%s", line);
    nmea_finish(tmp, sizeof(tmp));
    size_t len = strlen(tmp);
    if (*used + len + 1 > cap)
        return;
    memcpy(out + *used, tmp, len + 1);
    *used += len;
}

static void tm_fields(const struct tm *tm, int ms, char *time_buf, size_t tcap,
                      char *date_buf, size_t dcap)
{
    snprintf(time_buf, tcap, "%02d%02d%02d.%03d", tm->tm_hour, tm->tm_min,
             tm->tm_sec, ms);
    snprintf(date_buf, dcap, "%02d%02d%02d", tm->tm_mday, tm->tm_mon + 1,
             (tm->tm_year + 1900) % 100);
}

static void utc_fields(char *time_buf, size_t tcap, char *date_buf, size_t dcap)
{
    time_t now = time(NULL);
    struct tm tm;
    gmtime_r(&now, &tm);
    tm_fields(&tm, 0, time_buf, tcap, date_buf, dcap);
}

/* UTC of a fix: GPS week and time of week, the 10-bit week unwrapped against
 * the system clock.  The GPS-UTC offset is the 18 s in force since 2017 (the
 * subframe 4 page 18 parameters are not decoded). */
#define GPS_UTC_LEAP 18
#define GPS_EPOCH_UNIX 315964800L

static void fix_utc_fields(const gnss_fix_t *f, char *time_buf, size_t tcap,
                           char *date_buf, size_t dcap)
{
    long now_week = (long)(time(NULL) - GPS_EPOCH_UNIX + GPS_UTC_LEAP) / 604800L;
    long week = f->week & 1023;
    week += 1024L * ((now_week - week + 512) / 1024);
    double t = (double)week * 604800.0 + f->rx_tow - GPS_UTC_LEAP;
    double whole = floor(t);
    time_t unix_s = (time_t)(whole + (double)GPS_EPOCH_UNIX);
    int ms = (int)((t - whole) * 1000.0);
    struct tm tm;
    gmtime_r(&unix_s, &tm);
    tm_fields(&tm, ms, time_buf, tcap, date_buf, dcap);
}

/* ddmm.mmmm / dddmm.mmmm with hemisphere letter. */
static void nmea_angle(double rad, int lon, char *buf, size_t cap, char *hemi)
{
    double deg = rad * 180.0 / M_PI;
    *hemi = lon ? (deg < 0 ? 'W' : 'E') : (deg < 0 ? 'S' : 'N');
    deg = fabs(deg);
    int d = (int)deg;
    double m = (deg - d) * 60.0;
    if (m >= 59.99995) {
        d++;
        m = 0.0;
    }
    snprintf(buf, cap, lon ? "%03d%07.4f" : "%02d%07.4f", d, m);
}

static int nmea_write(mnld_state_t *st, const char *buf, size_t len)
{
    size_t done = 0;
    while (done < len) {
        ssize_t n = write(st->nmea_fd, buf + done, len - done);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        done += (size_t)n;
    }
    st->nmea_writes++;
    return 0;
}

/* One second of output.  The eight sentence types and their order are the
 * ones the recorded daemon writes; each is checksummed and CR LF terminated.
 * The position fields carry this daemon's own solution (gnss_fix.c) only
 * while it is valid; otherwise they are the zero placeholder of the
 * recording and the status is "no fix" - a position not computed from the
 * chip's data is never reported. */
int mnld_nmea_emit(mnld_state_t *st, uint32_t elapsed_ms)
{
    char out[1536];
    char tbuf[16], dbuf[8];
    size_t used = 0;

    (void)elapsed_ms;
    if (st->nmea_fd < 0)
        return -1;

    pthread_mutex_lock(&st->lock);
    /* no epoch from the chip for three cycles: the fix is stale */
    if (st->epochs_closed != st->nmea_epochs_seen) {
        st->nmea_epochs_seen = st->epochs_closed;
        st->nmea_idle = 0;
    } else if (++st->nmea_idle >= 3) {
        st->fix_valid = 0;
    }
    int fix = st->fix_valid;
    gnss_fix_t f = st->fix;
    int in_view = st->last.n;
    pthread_mutex_unlock(&st->lock);

    if (fix)
        fix_utc_fields(&f, tbuf, sizeof(tbuf), dbuf, sizeof(dbuf));
    else
        utc_fields(tbuf, sizeof(tbuf), dbuf, sizeof(dbuf));

    char lat[16] = "0000.0000", lon[16] = "00000.0000";
    char ns = 'N', ew = 'E';
    if (fix) {
        nmea_angle(f.lat, 0, lat, sizeof(lat), &ns);
        nmea_angle(f.lon, 1, lon, sizeof(lon), &ew);
    }

    /* GGA: time, position, quality, satellites used, HDOP, height, geoid. */
    char gga[128];
    if (fix)
        snprintf(gga, sizeof(gga), "$GNGGA,%s,%s,%c,%s,%c,1,%02d,%.2f,%.1f,M,0.0,M,,",
                 tbuf, lat, ns, lon, ew, f.used, f.hdop, f.alt);
    else
        snprintf(gga, sizeof(gga), "$GNGGA,%s,0000.0000,N,00000.0000,E,0,00,,0.0,M,0.0,M,,",
                 tbuf);
    nmea_append(out, sizeof(out), &used, gga);

    /* GSA for each constellation: mode A, fix type, twelve SV slots, PDOP,
     * HDOP, VDOP; 99.99 stands for "unknown". */
    char line[160];
    if (fix) {
        int m = snprintf(line, sizeof(line), "$GPGSA,A,3");
        int k = 0;
        for (int i = 0; i < f.nsv && k < 12; i++) {
            if (!f.sv[i].used)
                continue;
            m += snprintf(line + m, sizeof(line) - (size_t)m, ",%02d", f.sv[i].prn);
            k++;
        }
        for (; k < 12; k++)
            m += snprintf(line + m, sizeof(line) - (size_t)m, ",");
        snprintf(line + m, sizeof(line) - (size_t)m, ",%.2f,%.2f,%.2f", f.pdop, f.hdop,
                 f.vdop);
    } else {
        snprintf(line, sizeof(line), "$GPGSA,A,1,,,,,,,,,,,,,99.99,99.99,99.99");
    }
    nmea_append(out, sizeof(out), &used, line);
    nmea_append(out, sizeof(out), &used, "$GLGSA,A,1,,,,,,,,,,,,,99.99,99.99,99.99");

    /* GSV: the satellites of the solution with elevation, azimuth and C/N0
     * while there is a fix; otherwise only the count of tracked channels. */
    if (fix && f.nsv > 0) {
        int msgs = (f.nsv + 3) / 4;
        for (int g = 0; g < msgs; g++) {
            int m = snprintf(line, sizeof(line), "$GPGSV,%d,%d,%02d", msgs, g + 1, f.nsv);
            for (int i = g * 4; i < f.nsv && i < g * 4 + 4; i++) {
                const gnss_sv_obs_t *s = &f.sv[i];
                m += snprintf(line + m, sizeof(line) - (size_t)m, ",%02d,%02d,%03d,%02d",
                              s->prn, (int)lround(s->elevation * 180.0 / M_PI),
                              (int)lround(s->azimuth * 180.0 / M_PI) % 360,
                              (int)lround(s->cn0));
            }
            nmea_append(out, sizeof(out), &used, line);
        }
    } else {
        snprintf(line, sizeof(line), "$GPGSV,1,1,%d", in_view);
        nmea_append(out, sizeof(out), &used, line);
    }
    nmea_append(out, sizeof(out), &used, "$GLGSV,1,1,0");

    /* RMC: time, status, position, speed, course, date, mode.  Speed and
     * course are not computed (no velocity solution yet): empty fields. */
    char rmc[128];
    if (fix)
        snprintf(rmc, sizeof(rmc), "$GNRMC,%s,A,%s,%c,%s,%c,,,%s,,,A", tbuf, lat, ns,
                 lon, ew, dbuf);
    else
        snprintf(rmc, sizeof(rmc),
                 "$GNRMC,%s,V,0000.0000,N,00000.0000,E,0.000,0.00,%s,,,N", tbuf, dbuf);
    nmea_append(out, sizeof(out), &used, rmc);

    /* VTG: course and speed in knots and km/h (not computed with a fix). */
    nmea_append(out, sizeof(out), &used,
                fix ? "$GNVTG,,T,,M,,N,,K,A" : "$GNVTG,0.00,T,,M,0.000,N,0.000,K,N");

    /* GNACCURACY: MediaTek's own sentence, one value in metres; here a
     * rough HDOP-based figure (5 m user range error assumed). */
    char acc[40];
    if (fix)
        snprintf(acc, sizeof(acc), "$GNACCURACY,%.1f", f.hdop * 5.0);
    else
        snprintf(acc, sizeof(acc), "$GNACCURACY,9999.9");
    nmea_append(out, sizeof(out), &used, acc);

    return nmea_write(st, out, used);
}
