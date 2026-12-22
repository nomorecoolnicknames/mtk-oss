// SPDX-License-Identifier: Apache-2.0
//
// Payloads of the frames mnld sends to the chip, rebuilt from the code of the
// stock libmnl.so that produces them (SPEC.md section 7.3 has the field maps
// and the addresses).  Numeric tables of the library are not copied here: the
// daemon reads them from the phone's own libmnl.so at run time
// (mnld_tables_t, gnss.conf chip.config_table_* and chip.sv_order_*).

#include "mnld.h"

#include <math.h>
#include <string.h>

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static float rdf(const uint8_t *p)
{
    uint32_t u = rd32(p);
    float f;
    memcpy(&f, &u, sizeof(f));
    return f;
}

static void wr16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

void mnld_nvram_parse(const uint8_t *rec, size_t len, mnld_nvram_t *nv)
{
    memset(nv, 0, sizeof(*nv));
    if (!rec || len < MNLD_NVRAM_LEN)
        return;
    nv->tcxo_hz = rd32(rec + 0x18);
    nv->lna_mode = rec[0x21];
    nv->valid = 1;
}

/* func_2b670: floor and ceil, then the lower one below their midpoint. */
static int32_t mnl_round(double x)
{
    int32_t lo = (int32_t)floor(x), hi = (int32_t)ceil(x);
    return x < (double)(lo + hi) * 0.5 ? lo : hi;
}

/* func_4df0: the 14-halfword clock block at 08/106 offset 30 and the two
 * divisors at offsets 6 and 8.  flags and alt are its first two arguments. */
static void clock_block(const uint8_t *t, uint32_t clk, unsigned flags, unsigned alt,
                        uint16_t w[14], uint16_t *div_a, uint16_t *div_b)
{
    int32_t base;
    unsigned idx = 0; /* 1-based position of clk in the frequency list */
    if (clk == 16368000u) {
        /* 0x4edc: fixed values for this one clock. */
        *div_a = 288;
        *div_b = 426;
        base = 84;
        idx = 1;
    } else {
        float fc = (float)clk;
        for (unsigned k = 1; k <= 5; k++) {
            if (fc == rdf(t + MNLD_TAB_FREQ + 4 * (k - 1))) {
                idx = k;
                break;
            }
        }
        /* 0x4f1e-0x4fc6: a step value per clock range. */
        double c = (double)clk, m = 1e6;
        if (c == 26 * m)
            base = 157;
        else if (c >= 12 * m && c < 19 * m)
            base = 100;
        else if (c >= 19 * m && c < 26 * m)
            base = 150;
        else if (c > 26 * m && c < 33 * m)
            base = 200;
        else if (c >= 33 * m && c <= 40 * m)
            base = 250;
        else
            base = 0;
        *div_a = (uint16_t)(clk / 57600u);
        *div_b = (uint16_t)(clk / 38400u);
    }

    /* 0x4fe4-0x501c, single precision as in the library. */
    float s16 = (float)clk;
    float s15 = s16 / 1000000.0f;
    float s14 = (float)base / s15;
    s14 = s14 * 3142.656005859375f;
    s15 = s14 * 0.0625f;
    uint16_t w3 = (uint16_t)mnl_round((double)s15);

    /* 0x501e-0x5066: 1571328000 / clk as 8.24 fixed point. */
    uint32_t q = 1571328000u / clk;
    uint32_t rem = 1571328000u - clk * q;
    int32_t fr = mnl_round((double)rem * 16777216.0 / (double)clk);
    uint16_t w2 = (uint16_t)fr;
    uint16_t w1 = (uint16_t)((((uint32_t)fr >> 16) & 0xff) + (q << 8));

    /* 0x506a-0x50dc: listed clocks take two table values, others compute them. */
    uint16_t w5, w6;
    if (idx) {
        w5 = rd16(t + (alt == 1 ? MNLD_TAB_A : MNLD_TAB_B) + 2 * (idx - 1));
        w6 = rd16(t + MNLD_TAB_C + 2 * (idx - 1));
    } else {
        int32_t r9 = (alt == 1 ? 3696 : 4004) + 1848;
        int32_t r8 = alt == 1 ? 14 : 15;
        float a = (float)r9 * 4.0f;
        a = a * 16.0f;
        a = a * s16;
        a = a + a;
        w5 = (uint16_t)(r8 + mnl_round((double)a / 1e11));
        float b = s16 * 322560.0f;
        b = b + b;
        w6 = (uint16_t)(mnl_round((double)b / 1e11) + 15);
    }

    /* 0x50e0-0x5142. */
    double mhz = (double)clk / 1e6;
    uint32_t r9 = (uint32_t)mnl_round(16777216.0 * 4.092 / mhz);
    uint32_t r8 = (uint32_t)mnl_round(16777216.0 * 3.069 / mhz);
    uint32_t r7 = (uint32_t)mnl_round(67108864.0 * 1.023 / mhz);
    uint16_t w13 = (uint16_t)mnl_round((double)(clk / 1000u - 1u));

    w[0] = (uint16_t)base;
    w[1] = w1;
    w[2] = w2;
    w[3] = w3;
    w[4] = (uint16_t)(flags | (alt << 1));
    w[5] = w5;
    w[6] = w6;
    w[7] = (uint16_t)(r9 >> 16);
    w[8] = (uint16_t)r9;
    w[9] = (uint16_t)(r8 >> 16);
    w[10] = (uint16_t)r8;
    w[11] = (uint16_t)(r7 >> 16);
    w[12] = (uint16_t)r7;
    w[13] = w13;
}

/* func_4d10: the 18-halfword row at 08/106 offset 62, picked by the clock
 * from ten thresholds (within 2 ppm).  Returns -1 when no row matches. */
static int clock_row(const uint8_t *t, uint32_t clk, unsigned alt, uint16_t out[18])
{
    double c = (double)clk;
    int row = -1;
    for (int i = 0; i < 10; i++) {
        double thr = (double)rd32(t + MNLD_TAB_THRESH + 4 * i);
        if (c > thr * 1.000002 || c < thr * 0.999998)
            continue;
        row = i;
        break;
    }
    if (row < 0)
        return -1;
    const uint8_t *r = t + MNLD_TAB_ROWS + 72 * row;
    for (int k = 0; k < 18; k++) {
        if (k >= 5 && k <= 8)
            out[k] = alt ? r[4 * k] : r[4 * k + 1];
        else
            out[k] = rd16(r + 4 * k);
    }
    return 0;
}

int mnld_frag_plan(const uint8_t *img, size_t len, uint16_t *lens, int max)
{
    /* func_521c 0x5af4-0x5c06: 1400-byte chunks; one with 14 or more bytes the
     * framing escapes (0xAA, 0xDE; func_51e8) goes as two 700-byte halves. */
    size_t chunks = (len + 1376 + 15) / 1400;
    int n = 0;
    size_t off = 0;
    for (size_t c = 1; c <= chunks; c++) {
        size_t clen = c == chunks ? len - off : 1400;
        unsigned esc = 0;
        for (size_t i = 0; i < clen; i++)
            if (img[off + i] == 0xAA || img[off + i] == 0xDE)
                esc++;
        if (n + 2 > max)
            return -1;
        if (esc >= 14) {
            lens[n++] = 700;
            lens[n++] = 700;
        } else {
            lens[n++] = 1400;
        }
        off += clen;
    }
    /* The last entry carries the remainder (0x6490). */
    size_t used = 0;
    for (int i = 0; i < n - 1; i++)
        used += lens[i];
    if (n > 0)
        lens[n - 1] = (uint16_t)(len - used);
    return n;
}

int mnld_build_cfg(const mnld_tables_t *tab, const mnld_nvram_t *nv, const mnld_chip_t *chip,
                   uint16_t nfrag, uint8_t out[MNLD_CFG_LEN])
{
    int rc = 0;
    memset(out, 0, MNLD_CFG_LEN);
    out[0] = 26; /* 0x5c74 */
    /* [2..5], [10..13] stay 0: download number, baud code (0x5c70-0x5ca6) */
    /* [14..21]: the 8 bytes in front of the image (0x5ae8, download at +8) */
    if (tab && tab->head_ok)
        memcpy(out + 14, tab->head, MNLD_IMAGE_HEAD);
    wr16(out + 22, nfrag);
    out[28] = 5;
    if (nv && nv->valid && nv->tcxo_hz && tab && tab->clock_ok) {
        /* flags bit 2: NVRAM lna_mode == 1 (0x5a4a), or the chip; alt: 0 on this family */
        unsigned flags = (nv->lna_mode == 1 ? 4u : 0u) | (unsigned)chip->clock_flags;
        uint16_t w[14], row[18], da, db;
        clock_block(tab->clock, nv->tcxo_hz, flags, 0, w, &da, &db);
        wr16(out + 6, da);
        wr16(out + 8, db);
        for (int i = 0; i < 14; i++)
            wr16(out + 30 + 2 * i, w[i]);
        if (clock_row(tab->clock, nv->tcxo_hz, 0, row) == 0) {
            for (int i = 0; i < 18; i++)
                wr16(out + 62 + 2 * i, row[i]);
        } else {
            rc = -1;
        }
    } else {
        rc = -1;
    }
    wr16(out + 58, (uint16_t)chip->gnss_mode);
    /* [60] = 1 only when the config byte 23 is 0xfe (0x4e7e); not on CT07 */
    memcpy(out + 98, "HIJKLMNO", 8); /* 0x6002-0x6068 */
    return rc;
}

void mnld_build_sub(uint8_t sub, uint32_t arg, uint8_t out[5])
{
    /* func_91a6c with n = 2: subcommand, then the argument in split order. */
    out[0] = sub;
    chip_wr_split32(out + 1, arg);
}

void mnld_build_time(double utc, int valid, uint8_t out[17])
{
    /* func_91b88 0x91bc2-0x91d4c, with no satellite tracked */
    memset(out, 0, 17);
    out[4] = 0xed; /* engine word at state+6, 0x24ed in every run (0x91bf0) */
    out[5] = 0x24;
    int32_t v = -1;
    if (valid) {
        /* GPS time of week / 1.5 (0x91d04); GPS = UTC + 18 s in every run */
        double gps = utc - 315964800.0 + 18.0;
        double tow = fmod(gps, 604800.0);
        if (tow < 0)
            tow += 604800.0;
        v = (int32_t)(tow / 1.5);
    }
    chip_wr_split32(out + 11, (uint32_t)v);
}

/* Returns the payload length: 94, or 66 for a chip without GLONASS. */
int mnld_build_svlist(const mnld_tables_t *tab, const mnld_chip_t *chip, uint8_t out[94])
{
    /* func_91b88 0x921ec-0x922a8: list type 1, 46 or 32 (id, system) pairs: the
     * GPS search order (system 0x01), then GLONASS 1..14 (system 0x10). */
    int glo = chip->glonass ? 14 : 0;
    memset(out, 0, 94);
    out[0] = 1;
    out[1] = (uint8_t)(32 + glo);
    for (int i = 0; i < 32; i++) {
        out[2 + 2 * i] = tab && tab->sv_order_ok ? tab->sv_order[i] : (uint8_t)(i + 1);
        out[3 + 2 * i] = 0x01;
    }
    for (int i = 0; i < glo; i++) {
        out[66 + 2 * i] = (uint8_t)(i + 1);
        out[67 + 2 * i] = 0x10;
    }
    return 2 + 2 * (32 + glo);
}
