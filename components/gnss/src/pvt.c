// SPDX-License-Identifier: Apache-2.0
#include "pvt.h"

#include <math.h>
#include <string.h>

#define LIGHT_SPEED 299792458.0

static int solve4(double a[4][4], double b[4], double x[4])
{
    for (int col = 0; col < 4; col++) {
        int piv = col;
        double best = fabs(a[col][col]);
        for (int r = col + 1; r < 4; r++) {
            if (fabs(a[r][col]) > best) {
                best = fabs(a[r][col]);
                piv = r;
            }
        }
        if (best < 1e-12)
            return -1;
        if (piv != col) {
            for (int c = col; c < 4; c++) {
                double t = a[col][c];
                a[col][c] = a[piv][c];
                a[piv][c] = t;
            }
            double t = b[col];
            b[col] = b[piv];
            b[piv] = t;
        }
        for (int r = col + 1; r < 4; r++) {
            double f = a[r][col] / a[col][col];
            if (f == 0.0)
                continue;
            for (int c = col; c < 4; c++)
                a[r][c] -= f * a[col][c];
            b[r] -= f * b[col];
        }
    }
    for (int r = 3; r >= 0; r--) {
        double s = b[r];
        for (int c = r + 1; c < 4; c++)
            s -= a[r][c] * x[c];
        x[r] = s / a[r][r];
    }
    return 0;
}

int gnss_pvt_solve(const gnss_obs_t *obs, size_t n,
                   const double init_ecef[3], gnss_pvt_t *out)
{
    if (!obs || !out || n < 4)
        return -1;

    double x[4] = {0.0, 0.0, 0.0, 0.0};
    if (init_ecef) {
        x[0] = init_ecef[0];
        x[1] = init_ecef[1];
        x[2] = init_ecef[2];
    }
    /* A rough clock bias seed helps the first iteration if the caller has no
     * prior; 0 is fine for synthetic/normal pseudoranges. */
    if (n > 0)
        x[3] = obs[0].pseudorange_m -
               hypot(hypot(obs[0].sat_ecef[0] - x[0],
                           obs[0].sat_ecef[1] - x[1]),
                     obs[0].sat_ecef[2] - x[2]) +
               LIGHT_SPEED * obs[0].sat_clock_s;

    int iter = 0;
    int converged = 0;
    for (; iter < 15; iter++) {
        double ata[4][4];
        double atb[4];
        memset(ata, 0, sizeof(ata));
        memset(atb, 0, sizeof(atb));
        int used = 0;
        double sum_sq = 0.0;

        for (size_t i = 0; i < n; i++) {
            double dx = obs[i].sat_ecef[0] - x[0];
            double dy = obs[i].sat_ecef[1] - x[1];
            double dz = obs[i].sat_ecef[2] - x[2];
            double rho = sqrt(dx * dx + dy * dy + dz * dz);
            if (rho < 1.0)
                continue;
            double pred = rho + x[3] - LIGHT_SPEED * obs[i].sat_clock_s;
            double res = obs[i].pseudorange_m - pred;
            double h[4] = {-dx / rho, -dy / rho, -dz / rho, 1.0};
            double w = (obs[i].weight > 0.0) ? obs[i].weight : 1.0;
            for (int r = 0; r < 4; r++) {
                atb[r] += w * h[r] * res;
                for (int c = 0; c < 4; c++)
                    ata[r][c] += w * h[r] * h[c];
            }
            used++;
            sum_sq += w * res * res;
        }
        if (used < 4)
            return -1;

        double delta[4];
        if (solve4(ata, atb, delta) != 0)
            return -1;
        x[0] += delta[0];
        x[1] += delta[1];
        x[2] += delta[2];
        x[3] += delta[3];
        if (sqrt(delta[0] * delta[0] + delta[1] * delta[1] +
                 delta[2] * delta[2] + delta[3] * delta[3]) < 1e-4) {
            converged = 1;
            iter++;
            break;
        }
    }

    if (!converged)
        return -1;

    /* Recompute final residual RMS. */
    double sum_sq = 0.0;
    int used = 0;
    for (size_t i = 0; i < n; i++) {
        double dx = obs[i].sat_ecef[0] - x[0];
        double dy = obs[i].sat_ecef[1] - x[1];
        double dz = obs[i].sat_ecef[2] - x[2];
        double rho = sqrt(dx * dx + dy * dy + dz * dz);
        double pred = rho + x[3] - LIGHT_SPEED * obs[i].sat_clock_s;
        double res = obs[i].pseudorange_m - pred;
        double w = (obs[i].weight > 0.0) ? obs[i].weight : 1.0;
        sum_sq += w * res * res;
        used++;
    }

    out->ecef[0] = x[0];
    out->ecef[1] = x[1];
    out->ecef[2] = x[2];
    out->clock_bias_m = x[3];
    out->used = used;
    out->iterations = iter;
    out->residual_rms_m = used ? sqrt(sum_sq / (double)used) : 0.0;
    out->valid = 1;
    return 0;
}
