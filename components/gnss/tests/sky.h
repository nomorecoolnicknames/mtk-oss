// SPDX-License-Identifier: Apache-2.0
// A made-up sky for the tests: a made-up receiver location and 24 made-up
// orbits, turned into the chip frames of one epoch (clear payloads).
#ifndef SKY_H
#define SKY_H

#include <math.h>
#include <stdint.h>

#include "ephemeris.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define SKY_NSAT 24
#define SKY_MAX_FRAMES 64
#define SKY_NAV_MAX_GUARD 40

typedef struct {
    uint8_t cmd;
    uint16_t len;
    uint8_t payload[64];
} sky_frame_t;

typedef struct {
    double rx[3];     /* receiver ECEF, metres */
    double lat, lon;  /* geodetic, radians */
    int week;         /* full GPS week */
    double tow0;      /* GPS time of week of tick 0 */
    gps_ephemeris_t eph[SKY_NSAT];
    double prev_tx[SKY_NSAT];
    /* truth of the last epoch, per satellite index (0 when not visible) */
    double tx[SKY_NSAT];
    double el[SKY_NSAT];
    double prr[SKY_NSAT];
} sky_t;

void sky_init(sky_t *s, double lat_deg, double lon_deg, double h_m, int week,
              double tow0);

/* Receive time of a tick: tow0 + tick seconds; millisecond tick 1000*(tick+1). */
double sky_rx_time(const sky_t *s, uint32_t tick);
uint32_t sky_tick_ms(uint32_t tick);

/* Frames of one epoch, in the order the chip sends them: 0x28, one 0x29 per
 * satellite above 10 degrees, 0x2a and 0x2b when navigation words are due,
 * 0x30, 0x2c.  nav: 0 none, 1 the subframe 1..3 that just completed, 2 all
 * three subframes of every visible satellite.  Returns the frame count. */
int sky_epoch(sky_t *s, uint32_t tick, int nav, sky_frame_t *f, int max);

#endif
