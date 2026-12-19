// SPDX-License-Identifier: Apache-2.0
#ifndef PVT_H
#define PVT_H

#include <stddef.h>

typedef struct {
    double sat_ecef[3];       /* satellite position, metres */
    double sat_clock_s;       /* satellite clock bias, seconds */
    double pseudorange_m;     /* measured pseudorange, metres */
    double weight;            /* >=0; 0 means unweighted (weight 1) */
} gnss_obs_t;

typedef struct {
    double ecef[3];           /* receiver position, metres */
    double clock_bias_m;      /* receiver clock bias * c, metres */
    double residual_rms_m;
    int iterations;
    int used;
    int valid;
} gnss_pvt_t;

/* Weighted least-squares single-epoch PVT from pseudoranges.
 * Pseudorange is modelled as |sat - rx| + clock_bias_m - c*sat_clock_s.
 * Returns 0 on success, -1 on invalid input or singular normal matrix. */
int gnss_pvt_solve(const gnss_obs_t *obs, size_t n,
                   const double init_ecef[3], gnss_pvt_t *out);

#endif
