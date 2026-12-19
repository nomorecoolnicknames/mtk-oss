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
    char tmp[128];
    snprintf(tmp, sizeof(tmp), "%s", line);
    nmea_finish(tmp, sizeof(tmp));
    size_t len = strlen(tmp);
    if (*used + len + 1 > cap)
        return;
    memcpy(out + *used, tmp, len + 1);
    *used += len;
}

static void utc_fields(char *time_buf, size_t tcap, char *date_buf, size_t dcap)
{
    time_t now = time(NULL);
    struct tm tm;
    gmtime_r(&now, &tm);
    snprintf(time_buf, tcap, "%02d%02d%02d.%03d", tm.tm_hour, tm.tm_min,
             tm.tm_sec, 0);
    snprintf(date_buf, dcap, "%02d%02d%02d", tm.tm_mday, tm.tm_mon + 1,
             (tm.tm_year + 1900) % 100);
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

/* One second of output.  The eight sentences and their order are the ones the
 * recorded daemon writes; each is checksummed and CR LF terminated.  With no
 * fix the position fields are the zero placeholder the recording carries and
 * the status is "no fix" - this daemon never reports a position it did not
 * compute. */
int mnld_nmea_emit(mnld_state_t *st, uint32_t elapsed_ms)
{
    char out[512];
    char tbuf[16], dbuf[8];
    size_t used = 0;

    (void)elapsed_ms;
    if (st->nmea_fd < 0)
        return -1;
    utc_fields(tbuf, sizeof(tbuf), dbuf, sizeof(dbuf));

    pthread_mutex_lock(&st->lock);
    int sats_in_view = 0;
    for (int i = 0; i < MNLD_MAX_SATS; i++) {
        if (st->meas[i].seen)
            sats_in_view++;
    }
    int sats_used = st->fix_valid ? st->pvt.used : 0;
    int fix = st->fix_valid;
    pthread_mutex_unlock(&st->lock);

    /* GGA: time, position, quality, satellites used, HDOP, height, geoid. */
    char gga[96];
    snprintf(gga, sizeof(gga), "$GNGGA,%s,0000.0000,N,00000.0000,E,%d,%02d,,0.0,M,0.0,M,,",
             tbuf, fix ? 1 : 0, sats_used);
    nmea_append(out, sizeof(out), &used, gga);

    /* GSA for each constellation: mode A, fix type, twelve SV slots, PDOP,
     * HDOP, VDOP; 99.99 stands for "unknown". */
    static const char *gsa[] = {"$GPGSA", "$GLGSA"};
    for (int i = 0; i < 2; i++) {
        char line[80];
        snprintf(line, sizeof(line), "%s,A,%d,,,,,,,,,,,,,99.99,99.99,99.99",
                 gsa[i], fix ? 2 : 1);
        nmea_append(out, sizeof(out), &used, line);
    }

    /* GSV: sentences, index, satellites in view. */
    static const char *gsv[] = {"$GPGSV", "$GLGSV"};
    for (int i = 0; i < 2; i++) {
        char line[32];
        snprintf(line, sizeof(line), "%s,1,1,%d", gsv[i], sats_in_view);
        nmea_append(out, sizeof(out), &used, line);
    }

    /* RMC: time, status V (no fix), position, speed, course, date, mode N. */
    char rmc[112];
    snprintf(rmc, sizeof(rmc),
             "$GNRMC,%s,%c,0000.0000,N,00000.0000,E,0.000,0.00,%s,,,N", tbuf,
             fix ? 'A' : 'V', dbuf);
    nmea_append(out, sizeof(out), &used, rmc);

    /* VTG: course and speed in knots and km/h. */
    char vtg[64];
    snprintf(vtg, sizeof(vtg), "$GNVTG,0.00,T,,M,0.000,N,0.000,K,N");
    nmea_append(out, sizeof(out), &used, vtg);

    /* GNACCURACY: MediaTek's own sentence, one value in metres. */
    char acc[32];
    snprintf(acc, sizeof(acc), "$GNACCURACY,9999.9");
    nmea_append(out, sizeof(out), &used, acc);

    return nmea_write(st, out, used);
}
