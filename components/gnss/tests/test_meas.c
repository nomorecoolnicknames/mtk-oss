// SPDX-License-Identifier: Apache-2.0
// Measurement path tests: the 0x29/0x28 field map, the transmit time, the
// synchronisation level and the navigation-word parity against the stock
// libmnl.so functions, then the whole open pipeline (frames -> pseudoranges
// -> position) on a made-up sky.  Included by test_gnss.c (shares CHECK and
// the stock loader).

#include "gnss_fix.h"
#include "sky.h"

#define MNL_M_OFF 0x2433d0u  /* static measurement input struct of 0x7b40 */
#define MNL_R1_OFF 0x5ccu    /* channel record 1, 0x24 bytes each */
#define MNL_R2_OFF 0x0ccu    /* channel record 2, 0x28 bytes each */

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static void random_meas(chip_meas_t *m, int slot)
{
    uint8_t p[57];
    for (int i = 0; i < 57; i++)
        p[i] = (uint8_t)rng_next();
    chip_meas_decode(p, sizeof(p), m);
    m->slot = (uint8_t)slot;
    m->svid = (uint8_t)(1 + rng_next() % 32);
    m->system = CHIP_SYS_GPS;
    m->epochs = rng_next() % 403200u;
    m->chips = rng_next() % 1534500u;
}

/* 0x29 and 0x28 through the stock dispatcher 0x95c4 and state parser 0x7b40:
 * every field of chip_meas_t must land where SPEC.md 5.5 says. */
static void test_meas_stock_fields(void)
{
    fn_dispatch_t dispatch = (fn_dispatch_t)sym_at("func_95c4", 0x95c4);
    void (*f7554)(void) = (void (*)(void))sym_at("func_7554", 0x7554);
    void (*f756c)(void) = (void (*)(void))sym_at("func_756c", 0x756c);
    uint8_t *M = (uint8_t *)(lib_base + MNL_M_OFF);
    int checked = 0;
    /* 0x7b40 clears quality, flags and lock of GPS/QZSS channels unless bit 0
     * of this config byte is set (GPS enabled in the running engine). */
    uint8_t *gps_on = (uint8_t *)stock_got_ptr(0x1e270c) + 76;
    uint8_t gps_on_saved = *gps_on;
    *gps_on |= 1;

    for (int round = 0; round < 40; round++) {
        chip_meas_t m, back;
        random_meas(&m, round % 8);
        uint8_t p[57];
        chip_meas_encode(&m, p);
        CHECK(chip_meas_decode(p, 57, &back) == 0 && memcmp(&back, &m, sizeof(m)) == 0,
              "0x29 encode/decode round trip");

        reset_stock_parser_state();
        memset(M, 0, 0x1000);
        f7554();
        dispatch(0x29, 57, 0, p);
        f756c();
        int idx = -1;
        for (int i = 0; i < 32; i++)
            if (M[MNL_R1_OFF + 0x24 * i + 1] == m.svid && M[MNL_R1_OFF + 0x24 * i] != 0)
                idx = i;
        CHECK(idx >= 0, "round %d: stock kept no record for sv %u", round, m.svid);
        if (idx < 0)
            continue;
        const uint8_t *r1 = M + MNL_R1_OFF + 0x24 * idx;
        const uint8_t *r2 = M + MNL_R2_OFF + 0x28 * idx;
        CHECK(r1[0] == m.system, "R1+0 system %u/%u", r1[0], m.system);
        CHECK(r1[2] == m.b5, "R1+2 byte5");
        CHECK(r1[4] == m.cn0, "R1+4 cn0 %u/%u", r1[4], m.cn0);
        CHECK(r1[6] == m.b4, "R1+6 byte4");
        CHECK(r1[7] == m.quality, "R1+7 quality");
        CHECK(r1[8] == m.b45, "R1+8 byte45");
        CHECK(rd16(r1 + 10) == m.flags, "R1+10 flags %04x/%04x", rd16(r1 + 10), m.flags);
        CHECK(rd16(r1 + 12) == m.b9, "R1+12 bytes9-10");
        CHECK(rd16(r1 + 16) == m.lock_ms, "R1+16 lock %u/%u", rd16(r1 + 16), m.lock_ms);
        CHECK(rd16(r1 + 18) == m.b14, "R1+18 bytes14-15");
        CHECK(rd16(r1 + 20) == m.b16, "R1+20 bytes16-17");
        CHECK(r1[22] == m.state, "R1+22 state %u/%u", r1[22], m.state);
        CHECK(rd16(r1 + 24) == m.b55, "R1+24 bytes55-56");
        CHECK(rd16(r1 + 28) == m.b49, "R1+28 bytes49-50");
        CHECK(rd16(r1 + 30) == m.b51, "R1+30 bytes51-52");
        CHECK((int32_t)rd32(r1 + 32) == m.b47, "R1+32 bytes47-48");
        CHECK(r2[1] == m.b43, "R2+1 byte43");
        CHECK(rd16(r2 + 2) == m.chip_frac, "R2+2 chip_frac %04x/%04x", rd16(r2 + 2), m.chip_frac);
        CHECK(rd16(r2 + 4) == m.adr_frac, "R2+4 adr_frac");
        CHECK(rd16(r2 + 6) == m.b41, "R2+6 bytes41-42");
        CHECK(rd16(r2 + 0x0c) == m.b19, "R2+0x0c bytes19-20");
        CHECK(rd32(r2 + 0x10) == m.epochs, "R2+0x10 epochs %u/%u", rd32(r2 + 0x10), m.epochs);
        CHECK(rd32(r2 + 0x14) == m.chips, "R2+0x14 chips %u/%u", rd32(r2 + 0x14), m.chips);
        CHECK(rd16(r2 + 0x18) == m.b53, "R2+0x18 bytes53-54");
        CHECK((int32_t)rd32(r2 + 0x1c) == m.range_rate, "R2+0x1c range rate");
        CHECK(rd16(r2 + 0x20) == m.b51, "R2+0x20 bytes51-52");
        CHECK((int32_t)rd32(r2 + 0x24) == m.adr_cycles, "R2+0x24 adr cycles");
        checked++;
    }
    CHECK(checked == 40, "0x29 field map: %d/40 rounds compared", checked);
    *gps_on = gps_on_saved;

    /* 0x28: the receiver millisecond tick, bytes 1..4 split. */
    for (int round = 0; round < 8; round++) {
        uint8_t p[8];
        for (int i = 0; i < 8; i++)
            p[i] = (uint8_t)rng_next();
        reset_stock_parser_state();
        memset(M, 0, 0x100);
        f7554();
        dispatch(0x28, 8, 0, p);
        f756c();
        CHECK(rd32(M + 0x44) == chip_epoch_tick_ms(0x28, p, 8),
              "0x28 tick %08x/%08x", rd32(M + 0x44), chip_epoch_tick_ms(0x28, p, 8));
    }
}

/* Transmit time 0x34170, synchronisation level 0x345f4 and the navigation
 * word parity check 0x83d14, called directly. */
static void test_meas_stock_functions(void)
{
    double (*tx)(int32_t, int32_t, uint32_t) =
        (double (*)(int32_t, int32_t, uint32_t))sym_at("func_34170", 0x34170);
    int (*level)(const uint8_t *) = (int (*)(const uint8_t *))sym_at("func_345f4", 0x345f4);
    int (*parity)(uint32_t) = (int (*)(uint32_t))sym_at("func_83d14", 0x83d14);

    for (int i = 0; i < 2000; i++) {
        chip_meas_t m;
        random_meas(&m, 0);
        if (i < 4) /* the week edges */
            m.epochs = i < 2 ? 0 : 403199u;
        double a = tx((int32_t)m.epochs, (int32_t)m.chips, m.chip_frac);
        double b = chip_meas_tx_time(&m);
        CHECK(a == b, "tx time %.12f / %.12f", a, b);
    }
    for (int i = 0; i < 4000; i++) {
        chip_meas_t m;
        random_meas(&m, 0);
        m.state = (uint8_t)(rng_next() % 8);
        m.flags = (uint16_t)rng_next();
        if (i % 3 == 0)
            m.svid = 0;
        uint8_t r1[36];
        memset(r1, 0, sizeof(r1));
        r1[3] = m.svid; /* mapped id: 0 means empty */
        r1[10] = (uint8_t)m.flags;
        r1[11] = (uint8_t)(m.flags >> 8);
        r1[22] = m.state;
        CHECK(level(r1) == chip_meas_sync_level(&m), "sync level flags %04x state %u: %d/%d",
              m.flags, m.state, level(r1), chip_meas_sync_level(&m));
    }
    uint32_t prev = 0;
    for (int i = 0; i < 3000; i++) {
        uint32_t d = rng_next() & 0xFFFFFFu;
        if (i % 7 == 0)
            prev = rng_next();
        uint32_t w = gps_word_to_chip(d, prev);
        uint32_t back = 0;
        /* 0x83dd0 undoes the inversion (D30* set) before the check */
        uint32_t src = (w & 0x40000000u) ? w ^ 0x3FFFFFC0u : w;
        CHECK(parity(src) == 1, "stock parity rejects %08x", w);
        CHECK(gps_word_from_chip(w, &back) == 0 && gps_word_data(back) == d,
              "word %06x not recovered", d);
        uint32_t bad = w ^ (1u << (rng_next() % 30));
        uint32_t bsrc = (bad & 0x40000000u) ? bad ^ 0x3FFFFFC0u : bad;
        CHECK(parity(bsrc) == 0 && gps_word_from_chip(bad, NULL) != 0,
              "flipped bit accepted %08x", bad);
        prev = w;
    }
}

/* The open pipeline on the made-up sky: clear frames, obfuscated on the wire
 * as the chip does after the download, decoded, ephemerides from the
 * navigation words, pseudoranges and a position. */
static void test_meas_sky_fix(void)
{
    static const struct {
        double lat, lon, h;
        int week;
        double tow;
    } where[] = {
        {30.25, 20.5, 100.0, 2449, 380030.0},
        {-33.9, 151.2, 40.0, 2449, 86400.0 * 3 + 7200.0},
        {64.1, -21.9, 10.0, 2450, 604700.0},
    };
    for (size_t w = 0; w < sizeof(where) / sizeof(where[0]); w++) {
        sky_t sky;
        sky_init(&sky, where[w].lat, where[w].lon, where[w].h, where[w].week, where[w].tow);
        gps_eph_builder_t nav[33];
        gps_ephemeris_t eph[33];
        const gps_ephemeris_t *ephp[33];
        memset(nav, 0, sizeof(nav));
        memset(ephp, 0, sizeof(ephp));
        int fixes = 0;
        for (uint32_t tick = 0; tick < 3; tick++) {
            sky_frame_t f[SKY_MAX_FRAMES];
            int n = sky_epoch(&sky, tick, tick == 0 ? 2 : 0, f, SKY_MAX_FRAMES);
            chip_meas_t ch[32];
            int nch = 0;
            uint32_t ms = 0;
            for (int i = 0; i < n; i++) {
                uint8_t wire[64], clear[64];
                memcpy(wire, f[i].payload, f[i].len);
                chip_deobfuscate(wire, f[i].len); /* what the chip sends */
                memcpy(clear, wire, f[i].len);
                chip_obfuscate(clear, f[i].len);  /* what libmnl's 0x958e makes */
                chip_message_t msg;
                CHECK(chip_decode_message(f[i].cmd, clear, f[i].len, &msg) == 0,
                      "sky frame %02x", f[i].cmd);
                if (f[i].cmd == 0x28)
                    ms = chip_epoch_tick_ms(0x28, clear, f[i].len);
                if (f[i].cmd == 0x29 && nch < 32)
                    chip_meas_decode(clear, f[i].len, &ch[nch++]);
                if (f[i].cmd == 0x2b) {
                    chip_nav_head_t h;
                    uint32_t words[10];
                    int ok = chip_nav_head(clear, f[i].len, &h) == 0 && h.svid >= 1 &&
                             h.svid <= 32;
                    for (int k = 0; ok && k < 10; k++)
                        ok = gps_word_from_chip(msg.u.c2b.word[k], &words[k]) == 0;
                    CHECK(ok, "nav block parity/header");
                    gps_ephemeris_t e;
                    if (ok && gps_eph_builder_add(&nav[h.svid], words, &e) == 1) {
                        eph[h.svid] = e;
                        ephp[h.svid] = &eph[h.svid];
                    }
                }
            }
            CHECK(ms == sky_tick_ms(tick), "epoch tick %u", ms);
            gnss_fix_t fix;
            int r = gnss_fix_epoch(ch, (size_t)nch, ephp, &fix);
            CHECK(r == 0 && fix.valid, "sky %zu tick %u: no fix (%d channels, %d usable)", w,
                  tick, nch, fix.nsv);
            if (r != 0)
                continue;
            fixes++;
            double err = sqrt((fix.ecef[0] - sky.rx[0]) * (fix.ecef[0] - sky.rx[0]) +
                              (fix.ecef[1] - sky.rx[1]) * (fix.ecef[1] - sky.rx[1]) +
                              (fix.ecef[2] - sky.rx[2]) * (fix.ecef[2] - sky.rx[2]));
            CHECK(err < 1.0, "sky %zu tick %u: position error %.3f m", w, tick, err);
            CHECK(fabs(fix.lat * 180.0 / M_PI - where[w].lat) < 1e-5 &&
                      fabs(fix.lon * 180.0 / M_PI - where[w].lon) < 1e-5 &&
                      fabs(fix.alt - where[w].h) < 1.0,
                  "sky %zu: lat/lon/alt %.7f %.7f %.2f", w, fix.lat * 180.0 / M_PI,
                  fix.lon * 180.0 / M_PI, fix.alt);
            double t_true = fmod(sky_rx_time(&sky, tick), 604800.0);
            double dt = fix.rx_tow - t_true;
            if (dt > 302400.0)
                dt -= 604800.0;
            if (dt < -302400.0)
                dt += 604800.0;
            CHECK(fabs(dt) < 1e-8, "sky %zu: receive time off by %.3e s", w, dt);
            for (int i = 0; i < fix.nsv; i++) {
                int k = fix.sv[i].prn - 1;
                CHECK(fabs(fix.sv[i].tx_time - sky.tx[k]) < 2e-11 ||
                          fabs(fabs(fix.sv[i].tx_time - sky.tx[k]) - 604800.0) < 2e-11,
                      "sv %d: tx time %.12f / %.12f", k + 1, fix.sv[i].tx_time, sky.tx[k]);
                CHECK(fabs(fix.sv[i].prr - sky.prr[k]) < 1e-4, "sv %d: prr %.5f / %.5f",
                      k + 1, fix.sv[i].prr, sky.prr[k]);
                CHECK(fabs(fix.sv[i].elevation - sky.el[k]) < 1e-4, "sv %d: elevation %.6f / %.6f", k + 1,
                      fix.sv[i].elevation, sky.el[k]);
            }
        }
        CHECK(fixes == 3, "sky %zu: %d fixes of 3", w, fixes);
    }

    /* Too few satellites, or no ephemeris: no fix. */
    sky_t sky;
    sky_init(&sky, 10.0, 10.0, 0.0, 2449, 1000.0);
    sky_frame_t f[SKY_MAX_FRAMES];
    int n = sky_epoch(&sky, 0, 0, f, SKY_MAX_FRAMES);
    chip_meas_t ch[32];
    int nch = 0;
    for (int i = 0; i < n; i++)
        if (f[i].cmd == 0x29)
            chip_meas_decode(f[i].payload, f[i].len, &ch[nch++]);
    const gps_ephemeris_t *none[33];
    memset(none, 0, sizeof(none));
    gnss_fix_t fix;
    CHECK(gnss_fix_epoch(ch, (size_t)nch, none, &fix) != 0 && !fix.valid,
          "fix without ephemeris");
    const gps_ephemeris_t *three[33];
    memset(three, 0, sizeof(three));
    int k = 0;
    for (int i = 0; i < nch && k < 3; i++, k++)
        three[ch[i].svid] = &sky.eph[ch[i].svid - 1];
    CHECK(gnss_fix_epoch(ch, (size_t)nch, three, &fix) != 0 && !fix.valid,
          "fix from three satellites");
    /* channels without code lock (flags below level 10) are not used */
    for (int i = 0; i < nch; i++)
        ch[i].flags = 0x0300;
    const gps_ephemeris_t *all[33];
    memset(all, 0, sizeof(all));
    for (int i = 0; i < SKY_NSAT; i++)
        all[i + 1] = &sky.eph[i];
    CHECK(gnss_fix_epoch(ch, (size_t)nch, all, &fix) != 0, "fix from unlocked channels");
}
