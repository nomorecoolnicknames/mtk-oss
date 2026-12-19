// SPDX-License-Identifier: Apache-2.0
#include "sky.h"

#include <math.h>
#include <string.h>

#include "chip_stream.h"

#define C_LIGHT 299792458.0
#define OMEGA_E 7.2921151467e-5
#define L1_WAVELENGTH (C_LIGHT / 1575.42e6)

static void geo2ecef(double lat, double lon, double h, double out[3])
{
    const double a = 6378137.0, f = 1.0 / 298.257223563, e2 = f * (2 - f);
    double sl = sin(lat), cl = cos(lat);
    double n = a / sqrt(1 - e2 * sl * sl);
    out[0] = (n + h) * cl * cos(lon);
    out[1] = (n + h) * cl * sin(lon);
    out[2] = (n * (1 - e2) + h) * sl;
}

void sky_init(sky_t *s, double lat_deg, double lon_deg, double h_m, int week,
              double tow0)
{
    memset(s, 0, sizeof(*s));
    s->lat = lat_deg * M_PI / 180.0;
    s->lon = lon_deg * M_PI / 180.0;
    geo2ecef(s->lat, s->lon, h_m, s->rx);
    s->week = week;
    s->tow0 = tow0;
    double toe = floor(tow0 / 16.0) * 16.0;
    for (int i = 0; i < SKY_NSAT; i++) {
        gps_ephemeris_t *e = &s->eph[i];
        int plane = i / 4, slot = i % 4;
        e->week = week & 1023;
        e->toe = e->toc = toe;
        e->sqrt_a = 5153.6 + 0.3 * i;
        e->ecc = 0.004 + 0.0005 * slot;
        e->i0 = 55.0 * M_PI / 180 + 0.002 * plane;
        e->omega0 = plane * M_PI / 3.0 - 0.3;
        e->m0 = slot * M_PI / 2.0 + plane * 0.26 - 2.0;
        e->omega = 0.4 + 0.1 * slot;
        e->delta_n = 4.5e-9;
        e->omega_dot = -8.0e-9;
        e->idot = 1e-10;
        e->af0 = 1e-5 * ((i % 5) - 2);
        e->af1 = 1e-12;
        e->iode = e->iodc = 10 + i;
        /* store what the broadcast can carry, so the decoded copy matches */
        uint32_t w[10];
        gps_ephemeris_t q = *e;
        for (int sf = 1; sf <= 3; sf++) {
            gps_encode_subframe(sf, e, week, 1, w);
            gps_decode_subframe(w, NULL, &q);
        }
        q.week = week & 1023;
        *e = q;
        s->prev_tx[i] = -1.0;
    }
}

double sky_rx_time(const sky_t *s, uint32_t tick)
{
    return s->tow0 + (double)tick;
}

uint32_t sky_tick_ms(uint32_t tick)
{
    return 1000u * (tick + 1u);
}

/* Satellite time of transmission of the signal received at GPS time t_rx. */
static double sv_tx(const sky_t *s, int i, double t_rx, double *el, double *prr)
{
    const gps_ephemeris_t *e = &s->eph[i];
    double base = (double)e->week * 604800.0;
    double tau = 0.075, pos[3] = {0, 0, 0}, clk = 0.0;
    for (int it = 0; it < 8; it++) {
        gps_sv_position(e, base + t_rx - tau, pos, &clk);
        double th = OMEGA_E * tau;
        double x = pos[0] * cos(th) + pos[1] * sin(th);
        double y = -pos[0] * sin(th) + pos[1] * cos(th);
        double d[3] = {x - s->rx[0], y - s->rx[1], pos[2] - s->rx[2]};
        tau = sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) / C_LIGHT;
    }
    double d[3] = {pos[0] - s->rx[0], pos[1] - s->rx[1], pos[2] - s->rx[2]};
    double r = sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    double up[3] = {cos(s->lat) * cos(s->lon), cos(s->lat) * sin(s->lon), sin(s->lat)};
    *el = asin((d[0] * up[0] + d[1] * up[1] + d[2] * up[2]) / r);
    double p2[3], c2;
    gps_sv_position(e, base + t_rx - tau + 0.5, p2, &c2);
    double v[3] = {(p2[0] - pos[0]) * 2, (p2[1] - pos[1]) * 2, (p2[2] - pos[2]) * 2};
    *prr = (v[0] * d[0] + v[1] * d[1] + v[2] * d[2]) / r;
    return t_rx - tau + clk;
}

static void put16(uint8_t *p, unsigned v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void nav_frame(const sky_t *s, int i, int sf, uint32_t tow6, sky_frame_t *f)
{
    uint32_t w[10], cw[10];
    gps_encode_subframe(sf, &s->eph[i], s->week, tow6, w);
    gps_subframe_to_chip(w, cw);
    memset(f, 0, sizeof(*f));
    f->cmd = 0x2b;
    f->len = 46;
    put16(&f->payload[2], (unsigned)(i + 1));
    f->payload[4] = (uint8_t)sf;
    for (int k = 0; k < 10; k++)
        chip_wr_split32(&f->payload[6 + 4 * k], cw[k]);
}

int sky_epoch(sky_t *s, uint32_t tick, int nav, sky_frame_t *f, int max)
{
    double t_rx = sky_rx_time(s, tick);
    uint32_t ms = sky_tick_ms(tick);
    sky_frame_t navf[SKY_NAV_MAX_GUARD];
    int nn = 0, n = 0;
    if (max < 4)
        return 0;
    memset(f, 0, sizeof(*f) * (size_t)max);
    f[n].cmd = 0x28;
    f[n].len = 8;
    chip_wr_split32(&f[n].payload[1], ms);
    n++;
    int ch = 0;
    for (int i = 0; i < SKY_NSAT; i++) {
        double el, prr;
        double tx = sv_tx(s, i, t_rx, &el, &prr);
        double prev = s->prev_tx[i];
        s->prev_tx[i] = tx;
        s->tx[i] = s->el[i] = s->prr[i] = 0.0;
        if (el < 10.0 * M_PI / 180.0 || n >= max - 3)
            continue;
        s->tx[i] = tx;
        s->el[i] = el;
        s->prr[i] = prr;
        chip_meas_t m;
        memset(&m, 0, sizeof(m));
        m.slot = (uint8_t)ch++;
        m.svid = (uint8_t)(i + 1);
        m.system = CHIP_SYS_GPS;
        m.cn0 = (uint8_t)(30.0 + 20.0 * el / (M_PI / 2.0));
        m.quality = 64;
        m.flags = 0x0b88;
        m.lock_ms = 5000;
        m.state = 5;
        m.epochs = (uint32_t)floor(tx / 1.5);
        double rem = (tx - m.epochs * 1.5) * 1.023e6;
        m.chips = (uint32_t)floor(rem);
        m.chip_frac = (uint16_t)floor((rem - m.chips) * 65536.0);
        m.range_rate = (int32_t)lround(-prr * 65536.0);
        double cyc = -prr / L1_WAVELENGTH * (double)(tick + 1);
        m.adr_cycles = (int32_t)floor(cyc);
        m.adr_frac = (uint16_t)floor((cyc - floor(cyc)) * 65536.0);
        f[n].cmd = 0x29;
        f[n].len = 57;
        chip_meas_encode(&m, f[n].payload);
        n++;

        int know = (int)floor(tx / 6.0);
        if (nav == 1 && prev >= 0.0 && (int)floor(prev / 6.0) != know) {
            int sf = ((know - 1) % 5) + 1;
            if (sf <= 3 && nn < SKY_NAV_MAX_GUARD)
                nav_frame(s, i, sf, (uint32_t)know, &navf[nn++]);
        } else if (nav == 2) {
            for (int sf = 1; sf <= 3 && nn < SKY_NAV_MAX_GUARD; sf++) {
                int k = know; /* latest HOW count whose subframe is sf */
                while (((k - 1) % 5) + 1 != sf)
                    k--;
                nav_frame(s, i, sf, (uint32_t)k, &navf[nn++]);
            }
        }
    }
    if (nn && n + nn + 3 <= max) {
        f[n].cmd = 0x2a;
        f[n].len = 11;
        f[n].payload[0] = (uint8_t)nn;
        chip_wr_split32(&f[n].payload[1], ms);
        n++;
        for (int k = 0; k < nn; k++)
            f[n++] = navf[k];
    }
    f[n].cmd = 0x30;
    f[n].len = 57;
    n++;
    f[n].cmd = 0x2c;
    f[n].len = 44;
    chip_wr_split32(&f[n].payload[0], ms);
    chip_wr_split32(&f[n].payload[40], ms);
    n++;
    return n;
}
