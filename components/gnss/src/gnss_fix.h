// SPDX-License-Identifier: Apache-2.0
#ifndef GNSS_FIX_H
#define GNSS_FIX_H

#include <math.h>
#include <stddef.h>

#include "chip_stream.h"
#include "ephemeris.h"
#include "pvt.h"

#ifndef M_PI /* not in strict C11 headers */
#define M_PI 3.14159265358979323846
#endif

#define GNSS_FIX_MAX_SV 16

typedef struct {
    int prn;
    double tx_time;      /* satellite time of transmission, s of week */
    double pseudorange;  /* m, before the receiver clock bias is removed */
    double prr;          /* m/s */
    double cn0;
    double sat_ecef[3];  /* at transmit time, rotated into the receive frame */
    double sat_clock_s;
    double elevation;    /* radians, valid with a fix */
    double azimuth;
    int used;
} gnss_sv_obs_t;

typedef struct {
    int valid;
    int week;             /* GPS week (10-bit from subframe 1) */
    double rx_tow;        /* receive time, s of week, clock bias removed */
    double ecef[3];
    double lat, lon, alt; /* radians, radians, metres (WGS-84 ellipsoid) */
    double clock_bias_m;
    double residual_rms_m;
    double pdop, hdop, vdop;
    int used;
    int nsv;
    gnss_sv_obs_t sv[GNSS_FIX_MAX_SV];
} gnss_fix_t;

/* One epoch: form pseudoranges from the usable 0x29 channels the way libmnl
 * does (receive time = transmit time of the first channel rounded to the
 * millisecond plus 75 ms, PR = (t_rx - t_tx) * c), look up the ephemeris by
 * PRN (eph[prn], NULL when missing), solve and check the solution.
 * Returns 0 with out->valid set when the fix passes the checks. */
int gnss_fix_epoch(const chip_meas_t *meas, size_t n,
                   const gps_ephemeris_t *const eph[33], gnss_fix_t *out);

void gnss_ecef_to_geodetic(const double ecef[3], double *lat, double *lon,
                           double *alt);

#endif
