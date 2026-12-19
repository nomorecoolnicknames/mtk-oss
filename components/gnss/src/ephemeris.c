// SPDX-License-Identifier: Apache-2.0
#include "ephemeris.h"

#include <math.h>
#include <string.h>

#define GPS_PI 3.14159265358979323846
#define GPS_MU 3.986005e14
#define GPS_OMEGA_E 7.2921151467e-5
#define GPS_WEEK_SECONDS 604800.0

static uint32_t bits_get(uint32_t data24, int first_bit, int len)
{
    if (first_bit < 1 || len < 1 || first_bit + len - 1 > 24)
        return 0;
    int shift = 24 - (first_bit + len - 1);
    uint32_t mask = (len == 32) ? 0xFFFFFFFFu : ((1u << len) - 1u);
    return (data24 >> shift) & mask;
}

static void bits_put(uint32_t *data24, int first_bit, int len, uint32_t value)
{
    if (first_bit < 1 || len < 1 || first_bit + len - 1 > 24)
        return;
    int shift = 24 - (first_bit + len - 1);
    uint32_t mask = (len == 32) ? 0xFFFFFFFFu : ((1u << len) - 1u);
    *data24 &= ~(mask << shift);
    *data24 |= (value & mask) << shift;
}

static int32_t sign_extend(uint32_t v, int bits)
{
    uint32_t sign = 1u << (bits - 1);
    if (v & sign)
        return (int32_t)(v | ~((1u << bits) - 1u));
    return (int32_t)v;
}

static double two_pow(int n)
{
    return ldexp(1.0, n);
}

static void decode_how(const uint32_t words[10], gps_how_t *how)
{
    uint32_t how_data = gps_word_data(words[1]);
    how->tow6 = bits_get(how_data, 1, 17);
    how->subframe_id = (int)bits_get(how_data, 20, 3);
    how->tow = (double)how->tow6 * 6.0;
}

int gps_decode_subframe1(const uint32_t words[10], gps_ephemeris_t *eph)
{
    uint32_t w2 = gps_word_data(words[2]);
    uint32_t w3 = gps_word_data(words[3]);
    uint32_t w8 = gps_word_data(words[7]);
    uint32_t w9 = gps_word_data(words[8]);
    uint32_t w10 = gps_word_data(words[9]);

    eph->week = (int)bits_get(w2, 1, 10);
    eph->ura = (int)bits_get(w2, 11, 4);
    eph->health = (int)bits_get(w2, 15, 6);
    unsigned iodc_msb = bits_get(w2, 21, 2);
    eph->iodc = (int)((iodc_msb << 8) | bits_get(w3, 1, 8));
    eph->tgd = (double)sign_extend(bits_get(w3, 9, 8), 8) * two_pow(-31);

    eph->toc = (double)bits_get(w8, 1, 16) * 16.0;
    eph->af2 = (double)sign_extend(bits_get(w8, 17, 8), 8) * two_pow(-55);
    eph->af1 = (double)sign_extend(bits_get(w9, 1, 16), 16) * two_pow(-43);
    eph->af0 = (double)sign_extend(bits_get(w10, 1, 22), 22) *
               two_pow(-31);
    return 0;
}

int gps_decode_subframe2(const uint32_t words[10], gps_ephemeris_t *eph)
{
    uint32_t w2 = gps_word_data(words[2]);
    uint32_t w3 = gps_word_data(words[3]);
    uint32_t w4 = gps_word_data(words[4]);
    uint32_t w5 = gps_word_data(words[5]);
    uint32_t w6 = gps_word_data(words[6]);
    uint32_t w7 = gps_word_data(words[7]);
    uint32_t w8 = gps_word_data(words[8]);
    uint32_t w9 = gps_word_data(words[9]);

    eph->iode = (int)bits_get(w2, 1, 8);
    eph->crs = (double)sign_extend(bits_get(w2, 9, 16), 16) * two_pow(-5);
    eph->delta_n = (double)sign_extend(bits_get(w3, 1, 16), 16) *
                   two_pow(-43) * GPS_PI;
    eph->m0 = (double)sign_extend((bits_get(w3, 17, 8) << 24) |
                                  bits_get(w4, 1, 24), 32) *
              two_pow(-31) * GPS_PI;
    eph->cuc = (double)sign_extend(bits_get(w5, 1, 16), 16) * two_pow(-29);
    eph->ecc = (double)((bits_get(w5, 17, 8) << 24) | bits_get(w6, 1, 24)) *
               two_pow(-33);
    eph->cus = (double)sign_extend(bits_get(w7, 1, 16), 16) * two_pow(-29);
    eph->sqrt_a = (double)((bits_get(w7, 17, 8) << 24) | bits_get(w8, 1, 24)) *
                  two_pow(-19);
    eph->toe = (double)bits_get(w9, 1, 16) * 16.0;
    return 0;
}

int gps_decode_subframe3(const uint32_t words[10], gps_ephemeris_t *eph)
{
    uint32_t w2 = gps_word_data(words[2]);
    uint32_t w3 = gps_word_data(words[3]);
    uint32_t w4 = gps_word_data(words[4]);
    uint32_t w5 = gps_word_data(words[5]);
    uint32_t w6 = gps_word_data(words[6]);
    uint32_t w7 = gps_word_data(words[7]);
    uint32_t w8 = gps_word_data(words[8]);
    uint32_t w9 = gps_word_data(words[9]);

    eph->cic = (double)sign_extend(bits_get(w2, 1, 16), 16) * two_pow(-29);
    eph->omega0 = (double)sign_extend((bits_get(w2, 17, 8) << 24) |
                                      bits_get(w3, 1, 24), 32) *
                  two_pow(-31) * GPS_PI;
    eph->cis = (double)sign_extend(bits_get(w4, 1, 16), 16) * two_pow(-29);
    eph->i0 = (double)sign_extend((bits_get(w4, 17, 8) << 24) |
                                  bits_get(w5, 1, 24), 32) *
              two_pow(-31) * GPS_PI;
    eph->crc = (double)sign_extend(bits_get(w6, 1, 16), 16) * two_pow(-5);
    eph->omega = (double)sign_extend((bits_get(w6, 17, 8) << 24) |
                                     bits_get(w7, 1, 24), 32) *
                 two_pow(-31) * GPS_PI;
    eph->omega_dot = (double)sign_extend(bits_get(w8, 1, 24), 24) *
                     two_pow(-43) * GPS_PI;
    eph->iode = (int)bits_get(w9, 1, 8);
    eph->idot = (double)sign_extend(bits_get(w9, 9, 14), 14) *
                two_pow(-43) * GPS_PI;
    return 0;
}

int gps_decode_subframe(const uint32_t words[10], gps_how_t *how,
                        gps_ephemeris_t *eph)
{
    if (!words)
        return -1;
    if ((gps_word_data(words[0]) >> 16) != 0x8Bu)
        return -1; /* TLM preamble */

    gps_how_t h;
    decode_how(words, &h);
    if (h.subframe_id < 1 || h.subframe_id > 3)
        return -1;
    if (how)
        *how = h;
    if (!eph)
        return 0;

    switch (h.subframe_id) {
    case 1:
        return gps_decode_subframe1(words, eph);
    case 2:
        return gps_decode_subframe2(words, eph);
    case 3:
        return gps_decode_subframe3(words, eph);
    default:
        return -1;
    }
}

static void make_word(uint32_t words[10], int idx, uint32_t data24)
{
    words[idx] = (data24 & 0xFFFFFFu) << 6;
}

void gps_encode_subframe(int subframe_id, const gps_ephemeris_t *eph,
                         int week, uint32_t tow6, uint32_t words[10])
{
    memset(words, 0, sizeof(uint32_t) * 10);
    uint32_t tlm = 0x8B0000u | 0x0000u;
    make_word(words, 0, tlm);
    uint32_t how = 0;
    bits_put(&how, 1, 17, tow6);
    bits_put(&how, 20, 3, (uint32_t)subframe_id);
    make_word(words, 1, how);

    if (subframe_id == 1) {
        uint32_t w2 = 0, w3 = 0, w8 = 0, w9 = 0, w10 = 0;
        bits_put(&w2, 1, 10, (uint32_t)week & 0x3FFu);
        bits_put(&w2, 11, 4, (uint32_t)eph->ura & 0xFu);
        bits_put(&w2, 15, 6, (uint32_t)eph->health & 0x3Fu);
        bits_put(&w2, 21, 2, (uint32_t)((eph->iodc >> 8) & 3u));
        bits_put(&w3, 1, 8, (uint32_t)eph->iodc & 0xFFu);
        int32_t tgd = (int32_t)llround(eph->tgd / two_pow(-31));
        bits_put(&w3, 9, 8, (uint32_t)tgd & 0xFFu);
        bits_put(&w8, 1, 16, (uint32_t)llround(eph->toc / 16.0) & 0xFFFFu);
        int32_t af2 = (int32_t)llround(eph->af2 / two_pow(-55));
        bits_put(&w8, 17, 8, (uint32_t)af2 & 0xFFu);
        int32_t af1 = (int32_t)llround(eph->af1 / two_pow(-43));
        bits_put(&w9, 1, 16, (uint32_t)af1 & 0xFFFFu);
        int32_t af0 = (int32_t)llround(eph->af0 / two_pow(-31));
        bits_put(&w10, 1, 22, (uint32_t)af0 & 0x3FFFFFu);
        make_word(words, 2, w2);
        make_word(words, 3, w3);
        make_word(words, 7, w8);
        make_word(words, 8, w9);
        make_word(words, 9, w10);
        return;
    }

    if (subframe_id == 2) {
        uint32_t w2 = 0, w3 = 0, w4 = 0, w5 = 0, w6 = 0, w7 = 0, w8 = 0,
                 w9 = 0;
        bits_put(&w2, 1, 8, (uint32_t)eph->iode & 0xFFu);
        int32_t crs = (int32_t)llround(eph->crs / two_pow(-5));
        bits_put(&w2, 9, 16, (uint32_t)crs & 0xFFFFu);
        int32_t dn = (int32_t)llround(eph->delta_n / (two_pow(-43) * GPS_PI));
        bits_put(&w3, 1, 16, (uint32_t)dn & 0xFFFFu);
        int32_t m0 = (int32_t)llround(eph->m0 / (two_pow(-31) * GPS_PI));
        bits_put(&w3, 17, 8, (uint32_t)(m0 >> 24) & 0xFFu);
        bits_put(&w4, 1, 24, (uint32_t)m0 & 0xFFFFFFu);
        int32_t cuc = (int32_t)llround(eph->cuc / two_pow(-29));
        bits_put(&w5, 1, 16, (uint32_t)cuc & 0xFFFFu);
        uint64_t ecc = (uint64_t)llround(eph->ecc / two_pow(-33));
        bits_put(&w5, 17, 8, (uint32_t)(ecc >> 24) & 0xFFu);
        bits_put(&w6, 1, 24, (uint32_t)ecc & 0xFFFFFFu);
        int32_t cus = (int32_t)llround(eph->cus / two_pow(-29));
        bits_put(&w7, 1, 16, (uint32_t)cus & 0xFFFFu);
        uint64_t sa = (uint64_t)llround(eph->sqrt_a / two_pow(-19));
        bits_put(&w7, 17, 8, (uint32_t)(sa >> 24) & 0xFFu);
        bits_put(&w8, 1, 24, (uint32_t)sa & 0xFFFFFFu);
        bits_put(&w9, 1, 16, (uint32_t)llround(eph->toe / 16.0) & 0xFFFFu);
        make_word(words, 2, w2);
        make_word(words, 3, w3);
        make_word(words, 4, w4);
        make_word(words, 5, w5);
        make_word(words, 6, w6);
        make_word(words, 7, w7);
        make_word(words, 8, w8);
        make_word(words, 9, w9);
        return;
    }

    if (subframe_id == 3) {
        uint32_t w2 = 0, w3 = 0, w4 = 0, w5 = 0, w6 = 0, w7 = 0, w8 = 0,
                 w9 = 0;
        int32_t cic = (int32_t)llround(eph->cic / two_pow(-29));
        bits_put(&w2, 1, 16, (uint32_t)cic & 0xFFFFu);
        int32_t om0 = (int32_t)llround(eph->omega0 / (two_pow(-31) * GPS_PI));
        bits_put(&w2, 17, 8, (uint32_t)(om0 >> 24) & 0xFFu);
        bits_put(&w3, 1, 24, (uint32_t)om0 & 0xFFFFFFu);
        int32_t cis = (int32_t)llround(eph->cis / two_pow(-29));
        bits_put(&w4, 1, 16, (uint32_t)cis & 0xFFFFu);
        int32_t i0 = (int32_t)llround(eph->i0 / (two_pow(-31) * GPS_PI));
        bits_put(&w4, 17, 8, (uint32_t)(i0 >> 24) & 0xFFu);
        bits_put(&w5, 1, 24, (uint32_t)i0 & 0xFFFFFFu);
        int32_t crc = (int32_t)llround(eph->crc / two_pow(-5));
        bits_put(&w6, 1, 16, (uint32_t)crc & 0xFFFFu);
        int32_t om = (int32_t)llround(eph->omega / (two_pow(-31) * GPS_PI));
        bits_put(&w6, 17, 8, (uint32_t)(om >> 24) & 0xFFu);
        bits_put(&w7, 1, 24, (uint32_t)om & 0xFFFFFFu);
        int32_t od = (int32_t)llround(eph->omega_dot / (two_pow(-43) * GPS_PI));
        bits_put(&w8, 1, 24, (uint32_t)od & 0xFFFFFFu);
        bits_put(&w9, 1, 8, (uint32_t)eph->iode & 0xFFu);
        int32_t idot = (int32_t)llround(eph->idot / (two_pow(-43) * GPS_PI));
        bits_put(&w9, 9, 14, (uint32_t)idot & 0x3FFFu);
        make_word(words, 2, w2);
        make_word(words, 3, w3);
        make_word(words, 4, w4);
        make_word(words, 5, w5);
        make_word(words, 6, w6);
        make_word(words, 7, w7);
        make_word(words, 8, w8);
        make_word(words, 9, w9);
        return;
    }
}

int gps_sv_position(const gps_ephemeris_t *eph, double gps_seconds,
                    double ecef[3], double *clock_bias)
{
    if (!eph || !ecef)
        return -1;
    double toe_abs = (double)eph->week * GPS_WEEK_SECONDS + eph->toe;
    double tk = gps_seconds - toe_abs;
    if (tk > GPS_WEEK_SECONDS / 2.0)
        tk -= GPS_WEEK_SECONDS;
    if (tk < -GPS_WEEK_SECONDS / 2.0)
        tk += GPS_WEEK_SECONDS;

    double a = eph->sqrt_a * eph->sqrt_a;
    if (a <= 0.0)
        return -1;
    double n0 = sqrt(GPS_MU / (a * a * a));
    double n = n0 + eph->delta_n;
    double mk = eph->m0 + n * tk;
    double e = eph->ecc;
    if (e < 0.0 || e >= 1.0)
        return -1;

    double ek = mk;
    for (int i = 0; i < 12; i++) {
        double f = ek - e * sin(ek) - mk;
        double fp = 1.0 - e * cos(ek);
        if (fp == 0.0)
            return -1;
        double d = f / fp;
        ek -= d;
        if (fabs(d) < 1e-14)
            break;
    }

    double sin_e = sin(ek), cos_e = cos(ek);
    double vk = atan2(sqrt(1.0 - e * e) * sin_e, cos_e - e);
    double pk = vk + eph->omega;
    double sin2p = sin(2.0 * pk), cos2p = cos(2.0 * pk);

    double uk = pk + eph->cus * sin2p + eph->cuc * cos2p;
    double rk = a * (1.0 - e * cos_e) + eph->crs * sin2p + eph->crc * cos2p;
    double ik = eph->i0 + eph->idot * tk + eph->cis * sin2p +
                eph->cic * cos2p;
    double xp = rk * cos(uk), yp = rk * sin(uk);
    double omegak = eph->omega0 + (eph->omega_dot - GPS_OMEGA_E) * tk -
                    GPS_OMEGA_E * eph->toe;

    double cosO = cos(omegak), sinO = sin(omegak);
    double cosi = cos(ik), sini = sin(ik);
    ecef[0] = xp * cosO - yp * cosi * sinO;
    ecef[1] = xp * sinO + yp * cosi * cosO;
    ecef[2] = yp * sini;

    if (clock_bias) {
        double dtc = tk;
        double toc_abs = (double)eph->week * GPS_WEEK_SECONDS + eph->toc;
        dtc = gps_seconds - toc_abs;
        if (dtc > GPS_WEEK_SECONDS / 2.0)
            dtc -= GPS_WEEK_SECONDS;
        if (dtc < -GPS_WEEK_SECONDS / 2.0)
            dtc += GPS_WEEK_SECONDS;
        *clock_bias = eph->af0 + eph->af1 * dtc +
                      eph->af2 * dtc * dtc - eph->tgd;
    }
    return 0;
}
