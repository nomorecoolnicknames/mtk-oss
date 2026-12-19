// SPDX-License-Identifier: Apache-2.0
#ifndef EPHEMERIS_H
#define EPHEMERIS_H

#include <stdint.h>

/* GPS L1 C/A broadcast ephemeris (IS-GPS-200 subframes 1, 2 and 3). */
typedef struct {
    int week;
    double af0, af1, af2;
    double toc;
    int iode, iodc;
    double crs, delta_n, m0, cuc, ecc, cus, sqrt_a;
    double toe;
    double cic, omega0, cis, i0, crc, omega, omega_dot, idot;
    double tgd;
    int health;
    int ura;
} gps_ephemeris_t;

typedef struct {
    int week;          /* full GPS week */
    uint32_t tow6;     /* HOW TOW count (units of 6 s) */
    double tow;        /* seconds of week */
    int subframe_id;
} gps_how_t;

/* Extract the 24 data bits of one 30-bit navigation word.
 * A word is represented with the first transmitted bit (bit 1) in bit 29;
 * the last six transmitted bits (bit 25..30) are the parity bits. */
static inline uint32_t gps_word_data(uint32_t word)
{
    return (word >> 6) & 0xFFFFFFu;
}

/* Decode a 300-bit subframe (10 words, word 0 = TLM).  Returns 0 on success,
 * -1 if not a subframe 1/2/3 with the expected preamble/HOW. */
int gps_decode_subframe(const uint32_t words[10], gps_how_t *how,
                        gps_ephemeris_t *eph);

/* Fill the fields belonging to one subframe (1, 2 or 3). */
int gps_decode_subframe1(const uint32_t words[10], gps_ephemeris_t *eph);
int gps_decode_subframe2(const uint32_t words[10], gps_ephemeris_t *eph);
int gps_decode_subframe3(const uint32_t words[10], gps_ephemeris_t *eph);

/* Synthetic encoder for tests: pack eph into words for subframe subframe_id. */
void gps_encode_subframe(int subframe_id, const gps_ephemeris_t *eph,
                         int week, uint32_t tow6, uint32_t words[10]);

/* Satellite ECEF position (m) and clock bias (s) at GPS time gps_seconds.
 * Returns 0 on success, -1 on invalid ephemeris/time. */
int gps_sv_position(const gps_ephemeris_t *eph, double gps_seconds,
                    double ecef[3], double *clock_bias);

#endif
