// SPDX-License-Identifier: Apache-2.0
#include "gnss_fix.h"

#include <math.h>
#include <string.h>

#define C_LIGHT 299792458.0
#define OMEGA_E 7.2921151467e-5
#define WEEK_S 604800.0

void gnss_ecef_to_geodetic(const double x[3], double *lat, double *lon,
                           double *alt)
{
    const double a = 6378137.0, f = 1.0 / 298.257223563;
    const double e2 = f * (2.0 - f), b = a * (1.0 - f);
    const double ep2 = (a * a - b * b) / (b * b);
    double p = hypot(x[0], x[1]);
    double th = atan2(x[2] * a, p * b);
    double st = sin(th), ct = cos(th);
    double la = atan2(x[2] + ep2 * b * st * st * st, p - e2 * a * ct * ct * ct);
    double sl = sin(la);
    double n = a / sqrt(1.0 - e2 * sl * sl);
    *lat = la;
    *lon = atan2(x[1], x[0]);
    *alt = fabs(cos(la)) > 1e-9 ? p / cos(la) - n : fabs(x[2]) - b;
}

static void enu_rot(double lat, double lon, double r[3][3])
{
    double sl = sin(lat), cl = cos(lat), so = sin(lon), co = cos(lon);
    double m[3][3] = {{-so, co, 0}, {-sl * co, -sl * so, cl}, {cl * co, cl * so, sl}};
    memcpy(r, m, sizeof(m));
}

/* Inverse of a symmetric 4x4 (Gauss-Jordan); returns -1 when singular. */
static int inv4(double a[4][4], double out[4][4])
{
    double m[4][8];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 8; j++)
            m[i][j] = j < 4 ? a[i][j] : (j - 4 == i);
    for (int c = 0; c < 4; c++) {
        int p = c;
        for (int r = c + 1; r < 4; r++)
            if (fabs(m[r][c]) > fabs(m[p][c]))
                p = r;
        if (fabs(m[p][c]) < 1e-12)
            return -1;
        for (int j = 0; j < 8; j++) {
            double t = m[c][j];
            m[c][j] = m[p][j];
            m[p][j] = t;
        }
        double d = m[c][c];
        for (int j = 0; j < 8; j++)
            m[c][j] /= d;
        for (int r = 0; r < 4; r++) {
            if (r == c)
                continue;
            double f = m[r][c];
            for (int j = 0; j < 8; j++)
                m[r][j] -= f * m[c][j];
        }
    }
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            out[i][j] = m[i][j + 4];
    return 0;
}

static void dops(gnss_fix_t *f)
{
    double r[3][3], q[4][4] = {{0}}, inv[4][4];
    enu_rot(f->lat, f->lon, r);
    for (int i = 0; i < f->nsv; i++) {
        gnss_sv_obs_t *s = &f->sv[i];
        double d[3] = {s->sat_ecef[0] - f->ecef[0], s->sat_ecef[1] - f->ecef[1],
                       s->sat_ecef[2] - f->ecef[2]};
        double rng = sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        double enu[3];
        for (int k = 0; k < 3; k++)
            enu[k] = (r[k][0] * d[0] + r[k][1] * d[1] + r[k][2] * d[2]) / rng;
        s->elevation = asin(enu[2]);
        s->azimuth = atan2(enu[0], enu[1]);
        if (s->azimuth < 0)
            s->azimuth += 2.0 * M_PI;
        if (!s->used)
            continue;
        double h[4] = {-enu[0], -enu[1], -enu[2], 1.0};
        for (int a = 0; a < 4; a++)
            for (int b = 0; b < 4; b++)
                q[a][b] += h[a] * h[b];
    }
    if (inv4(q, inv) != 0) {
        f->pdop = f->hdop = f->vdop = 99.99;
        return;
    }
    f->hdop = sqrt(inv[0][0] + inv[1][1]);
    f->vdop = sqrt(inv[2][2]);
    f->pdop = sqrt(inv[0][0] + inv[1][1] + inv[2][2]);
}

int gnss_fix_epoch(const chip_meas_t *meas, size_t n,
                   const gps_ephemeris_t *const eph[33], gnss_fix_t *out)
{
    if (!meas || !eph || !out)
        return -1;
    memset(out, 0, sizeof(*out));
    double t_rx = -1.0;
    for (size_t i = 0; i < n && out->nsv < GNSS_FIX_MAX_SV; i++) {
        const chip_meas_t *m = &meas[i];
        if (!chip_meas_usable(m) || !(m->system & CHIP_SYS_GPS) || m->svid < 1 ||
            m->svid > 32 || !eph[m->svid] || eph[m->svid]->sqrt_a <= 0.0)
            continue;
        gnss_sv_obs_t *s = &out->sv[out->nsv++];
        s->prn = m->svid;
        s->tx_time = chip_meas_tx_time(m);
        s->prr = chip_meas_prr(m);
        s->cn0 = m->cn0;
        if (t_rx < 0.0) /* libmnl 0x35268: nominal 75 ms travel time */
            t_rx = (floor(s->tx_time * 1000.0 + 0.5) + 75.0) / 1000.0;
        double dt = t_rx - s->tx_time;
        if (dt < -WEEK_S / 2)
            dt += WEEK_S;
        if (dt > WEEK_S / 2)
            dt -= WEEK_S;
        s->pseudorange = dt * C_LIGHT;
    }
    if (out->nsv < 4)
        return -1;
    out->week = eph[out->sv[0].prn]->week;

    gnss_obs_t obs[GNSS_FIX_MAX_SV];
    gnss_pvt_t pvt;
    double x0[3] = {0.0, 0.0, 0.0};
    double tau[GNSS_FIX_MAX_SV];
    for (int i = 0; i < out->nsv; i++)
        tau[i] = 0.075;
    for (int pass = 0; pass < 4; pass++) {
        for (int i = 0; i < out->nsv; i++) {
            gnss_sv_obs_t *s = &out->sv[i];
            const gps_ephemeris_t *e = eph[s->prn];
            double base = (double)e->week * WEEK_S, pos[3], clk = 0.0;
            /* satellite time -> GPS time needs the satellite clock first */
            gps_sv_position(e, base + s->tx_time, pos, &clk);
            gps_sv_position(e, base + s->tx_time - clk, pos, &clk);
            double th = OMEGA_E * tau[i]; /* earth rotation during flight */
            s->sat_ecef[0] = pos[0] * cos(th) + pos[1] * sin(th);
            s->sat_ecef[1] = -pos[0] * sin(th) + pos[1] * cos(th);
            s->sat_ecef[2] = pos[2];
            s->sat_clock_s = clk;
            memcpy(obs[i].sat_ecef, s->sat_ecef, sizeof(s->sat_ecef));
            obs[i].sat_clock_s = clk;
            obs[i].pseudorange_m = s->pseudorange;
            obs[i].weight = s->cn0 > 0 ? pow(10.0, (s->cn0 - 45.0) / 10.0) : 1.0;
        }
        if (gnss_pvt_solve(obs, (size_t)out->nsv, x0, &pvt) != 0 || !pvt.valid)
            return -1;
        memcpy(x0, pvt.ecef, sizeof(x0));
        for (int i = 0; i < out->nsv; i++) {
            const double *p = out->sv[i].sat_ecef;
            tau[i] = sqrt((p[0] - x0[0]) * (p[0] - x0[0]) + (p[1] - x0[1]) * (p[1] - x0[1]) +
                          (p[2] - x0[2]) * (p[2] - x0[2])) / C_LIGHT;
        }
    }
    memcpy(out->ecef, pvt.ecef, sizeof(out->ecef));
    out->clock_bias_m = pvt.clock_bias_m;
    out->residual_rms_m = pvt.residual_rms_m;
    out->used = pvt.used;
    for (int i = 0; i < out->nsv; i++)
        out->sv[i].used = 1;
    out->rx_tow = fmod(t_rx - pvt.clock_bias_m / C_LIGHT + WEEK_S, WEEK_S);
    gnss_ecef_to_geodetic(out->ecef, &out->lat, &out->lon, &out->alt);
    dops(out);

    /* Plausibility: near the ground, small residuals, usable geometry. */
    double r = sqrt(out->ecef[0] * out->ecef[0] + out->ecef[1] * out->ecef[1] +
                    out->ecef[2] * out->ecef[2]);
    out->valid = r > 6.2e6 && r < 6.5e6 && out->alt > -1000.0 &&
                 out->alt < 20000.0 && out->residual_rms_m < 100.0 &&
                 out->pdop < 20.0 && out->used >= 4;
    return out->valid ? 0 : -1;
}
