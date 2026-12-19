// SPDX-License-Identifier: Apache-2.0
#define _GNU_SOURCE
#include <dlfcn.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "chip_stream.h"
#include "ephemeris.h"
#include "pvt.h"
#include "startup_vector.h"

static int failures;

#define CHECK(cond, ...)                                                      \
    do {                                                                      \
        if (!(cond)) {                                                        \
            failures++;                                                       \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                       \
            printf(__VA_ARGS__);                                              \
            printf("\n");                                                     \
        }                                                                     \
    } while (0)

typedef int (*fn_build_t)(void *, uint32_t, const void *, uint32_t);
typedef int (*fn_ser_t)(void *, const void *);
typedef void (*fn_reset_t)(void);
typedef int (*fn_feed_t)(uint32_t);
typedef int (*fn_extract_t)(uint8_t *, uint16_t *);
typedef uint32_t (*fn_sum_t)(const void *);
typedef int (*fn_obf_t)(uint8_t *, uint32_t);
typedef int (*fn_hdrchk_t)(const uint8_t *);

typedef struct {
    uint8_t *write_ptr;
    uint8_t *unused;
    uint8_t *base;
    uint8_t *end;
} mock_stream_t;

static uintptr_t lib_base;
static fn_build_t stock_build;
static fn_ser_t stock_serialize;
static fn_reset_t stock_deframer_reset;
static fn_feed_t stock_deframer_feed;
static fn_extract_t stock_deframer_extract;
static fn_sum_t stock_checksum;
static fn_obf_t stock_obfuscate;
static fn_hdrchk_t stock_header_check;

static void *sym_at(const char *name, uintptr_t off)
{
    (void)name;
    return (void *)(lib_base + off + 1); /* Thumb code address */
}

static int load_stock(void)
{
    void *h = dlopen("/system/lib/libmnl.so", RTLD_NOW);
    if (!h) {
        printf("dlopen libmnl.so failed: %s\n", dlerror());
        return -1;
    }
    void *p = dlsym(h, "mtk_gps_set_param");
    if (!p) {
        printf("dlsym mtk_gps_set_param failed\n");
        return -1;
    }
    /* dynsym value of mtk_gps_set_param is 0xbce1 (Thumb bit set). */
    lib_base = ((uintptr_t)p & ~(uintptr_t)1) - 0xbce0u;
    stock_build = (fn_build_t)sym_at("func_22f66", 0x22f66);
    stock_serialize = (fn_ser_t)sym_at("func_22df4", 0x22df4);
    stock_deframer_reset = (fn_reset_t)sym_at("func_1e148", 0x1e148);
    stock_deframer_feed = (fn_feed_t)sym_at("func_2311c", 0x2311c);
    stock_deframer_extract = (fn_extract_t)sym_at("func_23048", 0x23048);
    stock_checksum = (fn_sum_t)sym_at("func_22e82", 0x22e82);
    stock_obfuscate = (fn_obf_t)sym_at("func_958e", 0x958e);
    stock_header_check = (fn_hdrchk_t)sym_at("func_8a05c", 0x8a05c);
    return 0;
}

static uint32_t rng_state = 0x12345678u;
static uint32_t rng_next(void)
{
    uint32_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

static int stock_encode(uint8_t cmd, const uint8_t *payload, size_t len,
                        uint8_t *wire, size_t cap, size_t *wire_len)
{
    uint8_t hdr[16];
    uint8_t dummy = 0;
    memset(hdr, 0, sizeof(hdr));
    uint32_t type = (uint32_t)(0xFE00u | (uint32_t)cmd);
    int r = stock_build(hdr, type, payload ? payload : &dummy, (uint32_t)len);
    if (r != 0)
        return -1;
    mock_stream_t s;
    memset(wire, 0xCC, cap);
    s.write_ptr = wire;
    s.unused = 0;
    s.base = wire;
    s.end = wire + cap;
    r = stock_serialize(&s, hdr);
    if (r != 0)
        return -1;
    *wire_len = (size_t)(s.write_ptr - wire);
    return 0;
}

static void test_encoder(void)
{
    static const size_t lens[] = {0, 1, 4, 5, 11, 46, 70, 200, 505, 1014};
    uint8_t payload[2048];
    uint8_t wire_stock[4096];
    uint8_t wire_ours[4096];

    for (size_t li = 0; li < sizeof(lens) / sizeof(lens[0]); li++) {
        size_t len = lens[li];
        for (int pattern = 0; pattern < 3; pattern++) {
            for (size_t i = 0; i < len; i++) {
                if (pattern == 0)
                    payload[i] = (uint8_t)i;
                else if (pattern == 1)
                    payload[i] = (i % 4 == 0) ? 0xAA :
                                 (i % 4 == 1) ? 0xDE : (uint8_t)(i * 7);
                else
                    payload[i] = (uint8_t)rng_next();
            }
            for (uint32_t cmd = 0; cmd < 256; cmd++) {
                if (cmd > 0x10 && cmd < 0x80 && ((cmd * 37u + (uint32_t)li) % 31u) != 0)
                    continue;
                size_t slen = 0;
                int sr = stock_encode((uint8_t)cmd, payload, len, wire_stock,
                                      sizeof(wire_stock), &slen);
                int olen = chip_encode_frame((uint8_t)cmd, payload, len,
                                             wire_ours, sizeof(wire_ours));
                CHECK(sr == 0, "stock encode cmd=%02x len=%zu failed", cmd, len);
                CHECK(olen > 0, "ours encode cmd=%02x len=%zu failed", cmd, len);
                if (sr == 0 && olen > 0) {
                    CHECK(slen == (size_t)olen,
                          "wire length mismatch cmd=%02x len=%zu stock=%zu ours=%d",
                          cmd, len, slen, olen);
                    if (slen == (size_t)olen)
                        CHECK(memcmp(wire_stock, wire_ours, slen) == 0,
                              "wire bytes differ cmd=%02x len=%zu pattern=%d",
                              cmd, len, pattern);
                }
            }
        }
    }

    /* Desktop/empty payload with NULL pointer is accepted by our encoder. */
    int n = chip_encode_frame(0x15, NULL, 0, wire_ours, sizeof(wire_ours));
    CHECK(n > 0, "encode NULL/0 payload failed");
}

static void stock_deframe_stream(const uint8_t *stream, size_t len,
                                 uint8_t *frames, size_t *frame_lens,
                                 size_t max_frames, size_t *nframes,
                                 uint8_t *rets)
{
    stock_deframer_reset();
    uint16_t flen = 0;
    *nframes = 0;
    for (size_t i = 0; i < len; i++) {
        stock_deframer_feed(stream[i]);
        int r = stock_deframer_extract(frames + (*nframes) * 2048, &flen);
        if (rets)
            rets[i] = (uint8_t)r;
        if (r == 0 && *nframes < max_frames) {
            frame_lens[*nframes] = flen;
            (*nframes)++;
        }
    }
}

static void our_deframe_stream(const uint8_t *stream, size_t len,
                               uint8_t *frames, size_t *frame_lens,
                               size_t max_frames, size_t *nframes,
                               uint8_t *rets)
{
    chip_decoder_t dec;
    chip_decoder_init(&dec);
    *nframes = 0;
    for (size_t i = 0; i < len; i++) {
        size_t flen = 0;
        int r = chip_decoder_feed(&dec, stream[i],
                                  frames + (*nframes) * 2048, 2048, &flen);
        if (rets)
            rets[i] = (uint8_t)r;
        if (r == 0 && *nframes < max_frames) {
            frame_lens[*nframes] = flen;
            (*nframes)++;
        }
    }
}

static void test_decoder_stream(const uint8_t *stream, size_t len,
                                const char *name)
{
    static uint8_t fs[64 * 2048], fo[64 * 2048];
    size_t ls[64], lo[64], ns = 0, no = 0;
    uint8_t rs[8192], ro[8192];
    if (len > sizeof(rs))
        len = sizeof(rs);
    stock_deframe_stream(stream, len, fs, ls, 64, &ns, rs);
    our_deframe_stream(stream, len, fo, lo, 64, &no, ro);
    CHECK(ns == no, "%s: frame count stock=%zu ours=%zu", name, ns, no);
    CHECK(memcmp(rs, ro, len) == 0, "%s: per-byte return/status differs", name);
    size_t n = ns < no ? ns : no;
    for (size_t i = 0; i < n; i++) {
        CHECK(ls[i] == lo[i], "%s: frame %zu length stock=%zu ours=%zu",
              name, i, ls[i], lo[i]);
        if (ls[i] == lo[i])
            CHECK(memcmp(fs + i * 2048, fo + i * 2048, ls[i]) == 0,
                  "%s: frame %zu bytes differ", name, i);
    }
}

static void test_decoder(void)
{
    uint8_t wire[4096];
    uint8_t payload[1200];
    uint8_t stream[4096];

    /* Single frame, with escapes. */
    for (size_t i = 0; i < 106; i++)
        payload[i] = (i % 9 == 0) ? 0xAA : (i % 9 == 1) ? 0xDE : (uint8_t)i;
    int n = chip_encode_frame(0x2b, payload, 106, wire, sizeof(wire));
    CHECK(n > 0, "encode decoder vector failed");
    test_decoder_stream(wire, (size_t)n, "single");

    /* Concatenated frames with garbage/truncated frames in between. */
    size_t pos = 0;
    const uint8_t garbage[] = {0x00, 0xFF, 0x55, 0xAA, 0xAA, 0x12,
                               0xAA, 0xF0, 0x01, 0x02, 0xAA, 0x0F};
    memcpy(stream + pos, garbage, sizeof(garbage));
    pos += sizeof(garbage);
    memcpy(stream + pos, wire, (size_t)n);
    pos += (size_t)n;
    uint8_t w2[512];
    int n2 = chip_encode_frame(0x31, (const uint8_t *)"xyz", 3, w2, sizeof(w2));
    memcpy(stream + pos, w2, (size_t)n2);
    pos += (size_t)n2;
    /* Split a frame byte-wise into a larger stream (feed one byte at a time
     * is the same loop, so also repeat a long invalid sequence > 512). */
    memset(stream + pos, 0x33, 600);
    pos += 600;
    memcpy(stream + pos, wire, (size_t)n);
    pos += (size_t)n;
    test_decoder_stream(stream, pos, "mixed");

    /* Bad length field and bad escape-ish sequences. */
    uint8_t bad[64];
    memcpy(bad, wire, (size_t)n < sizeof(bad) ? (size_t)n : sizeof(bad));
    size_t blen = (size_t)n < sizeof(bad) ? (size_t)n : sizeof(bad);
    bad[2] ^= 0x01;
    test_decoder_stream(bad, blen, "badlen");

    /* Max-ish frame at the stock deframer ring limit. */
    for (size_t i = 0; i < 505; i++)
        payload[i] = (uint8_t)(i * 3);
    int n3 = chip_encode_frame(0x40, payload, 505, wire, sizeof(wire));
    CHECK(n3 > 0, "encode 505 frame failed");
    test_decoder_stream(wire, (size_t)n3, "ring505");

    /* Escaping inversion and stock obfuscation. */
    uint8_t a[64], b[64];
    for (int i = 0; i < 64; i++)
        a[i] = (uint8_t)(i == 0 ? 0xAA : i == 1 ? 0xDE : i * 11);
    memcpy(b, a, sizeof(a));
    chip_obfuscate(b, sizeof(b));
    uint8_t c[64];
    memcpy(c, a, sizeof(a));
    int rr = stock_obfuscate(c, sizeof(c));
    CHECK(rr == (int)sizeof(c), "stock obfuscate return %d", rr);
    CHECK(memcmp(b, c, sizeof(c)) == 0, "obfuscate differs from stock");
    chip_deobfuscate(b, sizeof(b));
    CHECK(memcmp(a, b, sizeof(a)) == 0, "obfuscate/deobfuscate not inverse");
}

static void test_known_vector(void)
{
    static const uint8_t wire[] = {
        0xaa, 0xf0, 0x6e, 0x00, 0x08, 0xfe, 0x1a, 0x00, 0x00, 0x00,
        0x00, 0x00, 0xc3, 0x01, 0xa5, 0x02, 0x00, 0x00, 0x00, 0x00,
        0x5a, 0x45, 0x00, 0x80, 0x04, 0x80, 0x00, 0x00, 0x1a, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x05, 0x00, 0x96, 0x00, 0x6f, 0x3c,
        0xde, 0xdf, 0x8b, 0x6d, 0x04, 0x04, 0x00, 0xd2, 0x00, 0xb7,
        0x00, 0x28, 0x00, 0x5d, 0x4a, 0x1e, 0x00, 0xc6, 0x37, 0x28,
        0x00, 0x5d, 0x4a, 0x8e, 0x65, 0x00, 0x00, 0x01, 0x00, 0x28,
        0x00, 0xff, 0x00, 0x80, 0x00, 0x47, 0x00, 0x64, 0x00, 0x50,
        0x00, 0xd8, 0x00, 0x50, 0x00, 0xbb, 0x00, 0x03, 0x00, 0x3c,
        0x00, 0x6f, 0x00, 0x89, 0x00, 0x88, 0x00, 0x02, 0x00, 0xfb,
        0x00, 0x01, 0x00, 0x00, 0x00, 0x48, 0x49, 0x4a, 0x4b, 0x4c,
        0x4d, 0x4e, 0x4f, 0x7a, 0x16, 0xaa, 0x0f
    };
    static uint8_t f2[64 * 2048];
    size_t l2[64], nf2 = 0;
    stock_deframe_stream(wire, sizeof(wire), f2, l2, 64, &nf2, NULL);
    CHECK(nf2 == 1, "known vector stock extracted %zu frames", nf2);
    if (nf2 == 1) {
        CHECK(l2[0] == 116, "known vector decoded length %zu", l2[0]);
        chip_frame_view_t v;
        int r = chip_frame_validate(f2, l2[0], &v);
        CHECK(r == 0, "known vector validate failed");
        CHECK(v.cmd == 0x08 && v.payload_len == 106,
              "known vector cmd=%02x len=%u", v.cmd, v.payload_len);
        uint8_t re[256];
        int rn = chip_encode_frame(v.cmd, v.payload, v.payload_len,
                                   re, sizeof(re));
        CHECK(rn == (int)sizeof(wire), "known vector reencode len=%d", rn);
        if (rn == (int)sizeof(wire))
            CHECK(memcmp(re, wire, sizeof(wire)) == 0,
                  "known vector reencode differs");
        /* Stock serializer must also reproduce the exact 117 bytes. */
        uint8_t sw[256];
        size_t sl = 0;
        int sr = stock_encode(0x08, v.payload, v.payload_len, sw, sizeof(sw),
                              &sl);
        CHECK(sr == 0 && sl == sizeof(wire) &&
                  memcmp(sw, wire, sizeof(wire)) == 0,
              "stock reencode of known vector differs");
    }
}

static void make_eph(gps_ephemeris_t *e, int i)
{
    memset(e, 0, sizeof(*e));
    e->week = 900;
    e->toc = 300000.0;
    e->toe = 300000.0;
    e->af0 = 3.5e-5 + i * 1e-7;
    e->af1 = -2.5e-12;
    e->af2 = 0.0;
    e->iode = 42 + i;
    e->iodc = 42 + i;
    e->crs = -12.5 + i * 1.0;
    e->delta_n = 4.5e-9;
    e->m0 = 0.5 + i * 0.7;
    e->cuc = 2e-6;
    e->ecc = 0.0125;
    e->cus = 8e-6;
    e->sqrt_a = 5153.6;
    e->cic = -7e-8;
    e->omega0 = 1.2 + i * 0.3;
    e->cis = 3e-8;
    e->i0 = 0.96;
    e->crc = 250.0;
    e->omega = -0.7 + i * 0.2;
    e->omega_dot = -8e-9;
    e->idot = 1e-10;
    e->tgd = -4e-9;
    e->health = 0;
    e->ura = 2;
}

static void test_ephemeris(void)
{
    gps_ephemeris_t enc, dec;
    make_eph(&enc, 0);
    gps_how_t how;
    uint32_t words[10];
    memset(&dec, 0, sizeof(dec));

    gps_encode_subframe(1, &enc, enc.week, 50000, words);
    CHECK(gps_decode_subframe(words, &how, &dec) == 0, "decode sf1 failed");
    CHECK(how.subframe_id == 1 && how.tow6 == 50000, "sf1 HOW wrong");
    gps_encode_subframe(2, &enc, enc.week, 50000, words);
    CHECK(gps_decode_subframe(words, &how, &dec) == 0, "decode sf2 failed");
    CHECK(how.subframe_id == 2, "sf2 id wrong");
    gps_encode_subframe(3, &enc, enc.week, 50000, words);
    CHECK(gps_decode_subframe(words, &how, &dec) == 0, "decode sf3 failed");
    CHECK(how.subframe_id == 3, "sf3 id wrong");

    CHECK(dec.week == enc.week, "week %d != %d", dec.week, enc.week);
    CHECK(dec.iode == enc.iode, "iode %d != %d", dec.iode, enc.iode);
    CHECK(fabs(dec.af0 - enc.af0) < 2.0 * ldexp(1.0, -31),
          "af0 %.12g != %.12g", dec.af0, enc.af0);
    CHECK(fabs(dec.af1 - enc.af1) < 2.0 * ldexp(1.0, -43),
          "af1 %.12g != %.12g", dec.af1, enc.af1);
    CHECK(fabs(dec.toe - enc.toe) < 1e-9, "toe mismatch");
    CHECK(fabs(dec.toc - enc.toc) < 1e-9, "toc mismatch");
    CHECK(fabs(dec.sqrt_a - enc.sqrt_a) < 2.0 * ldexp(1.0, -19),
          "sqrtA mismatch");
    CHECK(fabs(dec.ecc - enc.ecc) < 2.0 * ldexp(1.0, -33),
          "ecc mismatch");
    CHECK(fabs(dec.crs - enc.crs) < 2.0 * ldexp(1.0, -5),
          "crs mismatch");
    CHECK(fabs(dec.cuc - enc.cuc) < 2.0 * ldexp(1.0, -29),
          "cuc mismatch");
    CHECK(fabs(dec.m0 - enc.m0) < 4.0 * ldexp(1.0, -31) * 3.141592653589793,
          "m0 mismatch %.12g %.12g", dec.m0, enc.m0);
    CHECK(fabs(dec.omega0 - enc.omega0) <
              4.0 * ldexp(1.0, -31) * 3.141592653589793,
          "omega0 mismatch");
    CHECK(fabs(dec.i0 - enc.i0) < 4.0 * ldexp(1.0, -31) * 3.141592653589793,
          "i0 mismatch");
    CHECK(fabs(dec.omega_dot - enc.omega_dot) <
              2.0 * ldexp(1.0, -43) * 3.141592653589793,
          "omega_dot mismatch");

    double t = (double)enc.week * 604800.0 + enc.toe + 120.0;
    double pos[3], bias = 0.0;
    CHECK(gps_sv_position(&dec, t, pos, &bias) == 0, "sv position failed");
    double radius = sqrt(pos[0] * pos[0] + pos[1] * pos[1] + pos[2] * pos[2]);
    CHECK(radius > 2.5e7 && radius < 2.8e7,
          "unexpected GPS orbit radius %.3f", radius);
    CHECK(isfinite(bias) && fabs(bias) < 1e-3,
          "unexpected clock bias %.12g", bias);
    {
        /* Independent reference computation (Python) for this synthetic
         * ephemeris at week 900, toe 300000, t = toe + 120 s. */
        const double ref_pos[3] = {-9235239.859733816,
                                   -24324773.323734548,
                                   -3640294.545071468};
        const double ref_clk = 3.500392449495848e-05;
        for (int k = 0; k < 3; k++)
            CHECK(fabs(pos[k] - ref_pos[k]) < 0.01,
                  "sat pos[%d] %.6f != ref %.6f", k, pos[k], ref_pos[k]);
        /* plus the relativistic term -2 sqrt(mu) / c^2 e sqrt(A) sin E */
        double n = sqrt(3.986005e14) / pow(dec.sqrt_a, 3) + dec.delta_n;
        double m = dec.m0 + n * 120.0, e_anom = m;
        for (int k = 0; k < 30; k++)
            e_anom = m + dec.ecc * sin(e_anom);
        double rel = -4.442807633e-10 * dec.ecc * dec.sqrt_a * sin(e_anom);
        CHECK(fabs(bias - (ref_clk + rel)) < 1e-11,
              "sat clock %.12g != ref %.12g", bias, ref_clk + rel);
    }

    /* Preamble/HOW validation must reject random words. */
    words[0] = 0;
    CHECK(gps_decode_subframe(words, &how, &dec) != 0,
          "accepted subframe without TLM preamble");
}

static void test_pvt(void)
{
    enum { NSAT = 6 };
    gnss_obs_t obs[NSAT];
    gps_ephemeris_t eph;
    double rx_true[3] = {2500000.0, -4300000.0, 4000000.0};
    double cb_true = 1234.5;
    double t = (double)900 * 604800.0 + 300000.0 + 60.0;

    for (int i = 0; i < NSAT; i++) {
        make_eph(&eph, i);
        double sat[3], clk = 0.0;
        CHECK(gps_sv_position(&eph, t, sat, &clk) == 0, "pvt sv position %d", i);
        double dx = sat[0] - rx_true[0];
        double dy = sat[1] - rx_true[1];
        double dz = sat[2] - rx_true[2];
        double range = sqrt(dx * dx + dy * dy + dz * dz);
        obs[i].sat_ecef[0] = sat[0];
        obs[i].sat_ecef[1] = sat[1];
        obs[i].sat_ecef[2] = sat[2];
        obs[i].sat_clock_s = clk;
        obs[i].pseudorange_m = range + cb_true - 299792458.0 * clk;
        obs[i].weight = 1.0;
    }

    gnss_pvt_t out;
    double init[3] = {0.0, 0.0, 0.0};
    int r = gnss_pvt_solve(obs, NSAT, init, &out);
    CHECK(r == 0 && out.valid, "pvt solve failed");
    if (r == 0) {
        double err = sqrt((out.ecef[0] - rx_true[0]) *
                              (out.ecef[0] - rx_true[0]) +
                          (out.ecef[1] - rx_true[1]) *
                              (out.ecef[1] - rx_true[1]) +
                          (out.ecef[2] - rx_true[2]) *
                              (out.ecef[2] - rx_true[2]));
        CHECK(err < 1e-3, "pvt position error %.6f m", err);
        CHECK(fabs(out.clock_bias_m - cb_true) < 1e-3,
              "pvt clock error %.6f m", out.clock_bias_m - cb_true);
        CHECK(out.residual_rms_m < 1e-3, "pvt rms %.6f", out.residual_rms_m);
    }

    /* Insufficient data must fail. */
    CHECK(gnss_pvt_solve(obs, 3, init, &out) != 0, "pvt accepted 3 sats");
}


/* ------------------------------------------------------------------------- */
/* Command payload decoder and start-up vector differential tests            */
/* ------------------------------------------------------------------------- */

typedef int (*fn_dispatch_t)(int, int, int, const void *);

static int hex_nibble(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

static void test_startup_vector(void)
{
    unsigned cmd_count[256];
    memset(cmd_count, 0, sizeof(cmd_count));
    int seen_8 = 0, seen_5 = 0;
    uint8_t seq_expected = 1;

    for (size_t k = 0; k < STARTUP_FRAMES_COUNT; k++) {
        const char *hex = startup_frames_hex[k];
        size_t n = strlen(hex) / 2;
        uint8_t wire[4096], frame[2048], reenc[4096];
        CHECK(n * 2 == strlen(hex) && n < sizeof(wire),
              "startup frame %zu bad hex length", k);
        for (size_t i = 0; i < n; i++) {
            int hi = hex_nibble(hex[2 * i]);
            int lo = hex_nibble(hex[2 * i + 1]);
            CHECK(hi >= 0 && lo >= 0, "startup frame %zu bad hex", k);
            wire[i] = (uint8_t)((hi << 4) | lo);
        }

        CHECK(n >= 6 && wire[0] == 0xAA && wire[1] == 0xF0 &&
                  wire[n - 2] == 0xAA && wire[n - 1] == 0x0F,
              "startup frame %zu bad sync/trailer", k);
        size_t flen = 0;
        for (size_t i = 2; i < n - 2; i++) {
            if (wire[i] == 0xDE && i + 1 < n - 2 &&
                (wire[i + 1] == 0xDF || wire[i + 1] == 0xE0)) {
                CHECK(flen < sizeof(frame), "startup frame %zu too long", k);
                frame[flen++] = wire[i + 1] == 0xDF ? 0xAA : 0xDE;
                i++;
            } else {
                CHECK(flen < sizeof(frame), "startup frame %zu too long", k);
                frame[flen++] = wire[i];
            }
        }
        /* Add the raw sync/trailer so chip_frame_validate can check it. */
        uint8_t full[2056];
        CHECK(flen + 4 <= sizeof(full), "startup frame %zu too long", k);
        full[0] = 0xAA;
        full[1] = 0xF0;
        memcpy(full + 2, frame, flen);
        full[flen + 2] = 0xAA;
        full[flen + 3] = 0x0F;
        /* Start-up TX frames exceed the 1014-byte receiver validator cap,
         * so decode the header fields directly here. */
        size_t len_field = (size_t)full[2] | (((size_t)full[3] & 0x0Fu) << 8);
        size_t payload_len = len_field - 4;
        uint8_t cmd = full[4];
        CHECK(full[5] == 0xFE && len_field + 6 == flen + 4,
              "startup frame %zu bad header", k);
        uint16_t sum = 0;
        for (size_t i = 2; i < 6 + payload_len; i++)
            sum = (uint16_t)(sum + full[i]);
        size_t csum_off = 6 + payload_len;
        uint16_t csum = (uint16_t)full[csum_off] |
                        ((uint16_t)full[csum_off + 1] << 8);
        CHECK(sum == csum, "startup frame %zu checksum differs", k);
        const uint8_t *payload = full + 6;
        int olen = chip_encode_frame(cmd, payload, payload_len, reenc,
                                     sizeof(reenc));
        CHECK(olen == (int)n && memcmp(reenc, wire, n) == 0,
              "startup frame %zu re-encode differs (stock %zu ours %d)",
              k, n, olen);
        cmd_count[cmd]++;
        if (k == 0) {
            CHECK(cmd == 0x08 && payload_len == 106,
                  "startup first frame cmd=%02x len=%zu", cmd, payload_len);
            seen_8 = 1;
        } else if (cmd == 0x0c) {
            CHECK(payload_len > 2 && payload[0] == seq_expected &&
                      payload[1] == 0,
                  "startup cmd0c seq %u (expected %u) in frame %zu",
                  payload_len > 1 ? payload[0] : 0, seq_expected, k);
            seq_expected++;
        } else if (cmd == 0x05) {
            seen_5++;
            if (seen_5 == 1) {
                const uint8_t exp[5] = {0x32, 0x00, 0x00, 0x01, 0x00};
                CHECK(payload_len == 5 && memcmp(payload, exp, 5) == 0,
                      "startup first cmd05 payload differs");
            } else {
                const uint8_t exp[2] = {0x04, 0x00};
                CHECK(payload_len == 2 && memcmp(payload, exp, 2) == 0,
                      "startup second cmd05 payload differs");
            }
        }
    }
    CHECK(seen_8 && seen_5 == 2, "startup vector missing cmd08/cmd05");
    CHECK(seq_expected == 29, "startup cmd0c sequence count %u",
          seq_expected - 1);
    CHECK(cmd_count[0x08] == 1 && cmd_count[0x0c] == 28 &&
              cmd_count[0x05] == 2 && STARTUP_FRAMES_COUNT == 31,
          "startup frame mix changed: %u/%u/%u/%zu",
          cmd_count[0x08], cmd_count[0x0c], cmd_count[0x05],
          (size_t)STARTUP_FRAMES_COUNT);
}

static uintptr_t stock_got_ptr(uint32_t got_off)
{
    return *(volatile uintptr_t *)(lib_base + got_off);
}

static void reset_stock_parser_state(void)
{
    memset((void *)stock_got_ptr(0x1e26e0), 0, 0x1400); /* command state S */
    memset((void *)stock_got_ptr(0x1e26c0), 0, 0x240);  /* config G_cfg */
    *(volatile uint8_t *)(lib_base + 0x1e42a9) = 0;      /* shared slot counter */
    *(volatile uint8_t *)(lib_base + 0x1e42a8) = 0;      /* cmd4c first flag */
    *(volatile uint8_t *)stock_got_ptr(0x1e27b4) = 0;    /* cmd2c event flag */
}

static void check_one_command(fn_dispatch_t dispatch, uint8_t cmd, int len,
                              int dest_sel, uint32_t dest_off)
{
    uint8_t payload[512];
    uint8_t msg_buf[512];
    for (int i = 0; i < len && i < (int)sizeof(payload); i++)
        payload[i] = (uint8_t)(0xA1 + ((i * 7 + cmd) % 0x5D));
    if (cmd == 0x29) {
        payload[0] = 0x00; /* channel 0 */
        payload[1] = 0x01; /* non-zero: exercise pre-handler mapping table */
    }
    if (cmd == 0x1D)
        payload[0] = 0x05;

    chip_message_t msg;
    int dr = chip_decode_message(cmd, payload, (size_t)len, &msg);
    CHECK(dr == 0 && msg.known, "cmd %02x decode failed rc=%d known=%u",
          cmd, dr, msg.known);
    /* 0x30 carries a variable length up to 61: the stock handler copies while
     * the payload fits its 61-byte destination. */
    CHECK(msg.expected_len == (cmd == 0x30 ? 0 : (uint16_t)len),
          "cmd %02x expected_len %u != %d", cmd, msg.expected_len, len);
    CHECK(memcmp(msg.raw, payload, (size_t)len) == 0,
          "cmd %02x raw copy differs", cmd);

    if (cmd == 0x31 || cmd == 0x32 || cmd == 0x33) {
        uint16_t v = (uint16_t)(payload[0] | ((uint16_t)payload[1] << 8));
        uint16_t got = cmd == 0x31 ? msg.u.c31.field0 :
                       cmd == 0x32 ? msg.u.c32.value : msg.u.c33.value;
        CHECK(got == v, "cmd %02x u16 field %04x != %04x", cmd, got, v);
        if (cmd == 0x31)
            CHECK(msg.u.c31.field1 ==
                      (uint16_t)(payload[2] | ((uint16_t)payload[3] << 8)),
                  "cmd31 field1 mismatch");
    }

    reset_stock_parser_state();
    dispatch(cmd, len, 0, payload);
    uint8_t *base = dest_sel == 0 ? (uint8_t *)stock_got_ptr(0x1e26e0)
                                  : (uint8_t *)stock_got_ptr(0x1e26c0);
    if (len > 0)
        CHECK(memcmp(base + dest_off, payload, (size_t)len) == 0,
              "cmd %02x stock destination %s+0x%x differs",
              cmd, dest_sel == 0 ? "S" : "G_cfg", dest_off);

    if (cmd == 0x30) {
        chip_message_t bad;
        static const uint8_t lens[] = {0, 1, 56, 57, 61};
        for (size_t i = 0; i < sizeof(lens); i++) {
            CHECK(chip_decode_message(cmd, payload, lens[i], &bad) == 0,
                  "cmd 0x30 rejected %u-byte payload", lens[i]);
        }
        CHECK(chip_decode_message(cmd, payload, 62, &bad) == -1,
              "cmd 0x30 accepted a 62-byte payload");
    } else if (len > 0) {
        chip_message_t bad;
        CHECK(chip_decode_message(cmd, payload, (size_t)len - 1, &bad) == -1,
              "cmd %02x accepted truncated payload", cmd);
    }
    (void)msg_buf;
}

static void test_command_decode(void)
{
    fn_dispatch_t dispatch = (fn_dispatch_t)sym_at("func_95c4", 0x95c4);
    void (*f73a4)(void) = (void (*)(void))sym_at("func_73a4", 0x73a4);
    void (*f7554)(void) = (void (*)(void))sym_at("func_7554", 0x7554);
    void (*f7a44)(int) = (void (*)(int))sym_at("func_7a44", 0x7a44);
    f73a4();
    f7554();
    f7a44(0);

    struct fixed_case {
        uint8_t cmd;
        uint16_t len;
        uint8_t dest_sel;
        uint32_t dest_off;
    } fixed[] = {
        {0x14, 4, 0, 0x31},   {0x1D, 2, 0, 0x35},   {0x28, 8, 0, 0x37},
        {0x29, 57, 0, 0x3F},  {0x2A, 11, 0, 0x75F}, {0x2B, 46, 0, 0x76A},
        {0x2C, 44, 0, 0xF32}, {0x2E, 40, 0, 0xF62},
        /* 0x30: 57 is what the recorded chip sends; the stock destination is
         * 61 bytes, so the length is a capacity. */
        {0x30, 57, 0, 0xF8A},
        {0x31, 10, 1, 0x1E7}, {0x32, 2, 0, 0x35},   {0x33, 10, 1, 0x1E7},
        {0x37, 70, 0, 0xEEC}, {0x3A, 5, 0, 0xE23},  {0x3B, 14, 0, 0xE28},
        {0x40, 13, 0, 0xC16}, {0x41, 32, 0, 0xC23}, {0x42, 24, 0, 0xFC7},
        {0x4A, 10, 0, 0xFDF}, {0x4B, 47, 0, 0xFE9}, {0x4C, 10, 0, 0x11EE},
        {0x4D, 47, 0, 0x11F8},
    };
    for (size_t i = 0; i < sizeof(fixed) / sizeof(fixed[0]); i++)
        check_one_command(dispatch, fixed[i].cmd, fixed[i].len,
                          fixed[i].dest_sel, fixed[i].dest_off);

    /* Command 0x2f: nested subcommand selects both length and destination. */
    struct sub_case {
        uint8_t sub;
        int len;
        uint32_t dest_off;
    } subs[] = {
        {0x04, 4, 0x1D9},  {0x05, 2, 0x1D7},  {0x06, 6, 0x02B},
        {0x07, 4, 0x027},  {0x08, 4, 0x031},  {0x09, 12, 0x01B},
        {0x0A, 6, 0x015},  {0x0B, 6, 0x00F},  {0x0C, 14, 0x001},
        {0x0D, 414, 0x035}, {0x0E, 1, 0x1F9}, {0x0F, 4, 0x1D3},
        {0x10, 10, 0x1E7}, {0x11, 4, 0x203},  {0x13, 10, 0x1DD},
    };
    for (size_t i = 0; i < sizeof(subs) / sizeof(subs[0]); i++) {
        int len = subs[i].len;
        uint8_t payload[512];
        memset(payload, 0, sizeof(payload));
        payload[0] = subs[i].sub;
        for (int j = 1; j < len; j++)
            payload[j] = (uint8_t)(0x31 + ((j * 5 + subs[i].sub) % 0x55));
        chip_message_t msg;
        int rc = chip_decode_message(0x2F, payload, (size_t)len, &msg);
        CHECK(rc == 0 && msg.known && msg.expected_len == (uint16_t)len &&
                  msg.u.c2f.sub == subs[i].sub,
              "cmd2f sub %02x decode failed rc=%d len=%d", subs[i].sub, rc,
              len);
        reset_stock_parser_state();
        dispatch(0x2F, len, 0, payload);
        uint8_t *gcfg = (uint8_t *)stock_got_ptr(0x1e26c0);
        if (len > 0)
            CHECK(memcmp(gcfg + subs[i].dest_off, payload, (size_t)len) == 0,
                  "cmd2f sub %02x destination differs", subs[i].sub);
        if (len > 0) {
            chip_message_t bad;
            CHECK(chip_decode_message(0x2F, payload, (size_t)len - 1, &bad) ==
                      -1,
                  "cmd2f sub %02x accepted truncated payload", subs[i].sub);
        }
    }
    {
        uint8_t payload[4] = {0x12, 0, 0, 0};
        chip_message_t msg;
        CHECK(chip_decode_message(0x2F, payload, 4, &msg) == -1,
              "cmd2f unsupported sub 0x12 accepted");
    }

    /* Ids outside the recovered layout are accepted as unknown. */
    static const uint8_t unknown[] = {0x15, 0x1F, 0x2D, 0x34, 0x43, 0x49};
    for (size_t i = 0; i < sizeof(unknown); i++) {
        uint8_t payload[3] = {1, 2, 3};
        chip_message_t msg;
        int rc = chip_decode_message(unknown[i], payload, 3, &msg);
        CHECK(rc == 0 && !msg.known && msg.valid,
              "unknown cmd %02x changed status rc=%d", unknown[i], rc);
    }
}

/* The splitter must return exactly the frames the stock builder produced, for
 * both directions: the engine download carries payloads far above the receive
 * deframer's 512-byte ring. */
static void test_splitter(void)
{
    static uint8_t raw[8192];
    static uint8_t payload_buf[CHIP_SPLITTER_PAYLOAD_MAX];
    static uint8_t stream[65536];
    uint8_t payload[2048];
    size_t total = 0, expect_frames = 0;
    size_t lens[16];
    uint8_t cmds[16];

    static const struct {
        uint8_t cmd;
        size_t len;
    } cases[] = {
        {0x1c, 0}, {0x08, 106}, {0x00, 702}, {0x0c, 1402}, {0x05, 2},
        {0x29, 57}, {0x0c, 1242}, {0x03, 94},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        for (size_t k = 0; k < cases[i].len; k++)
            payload[k] = (uint8_t)((k * 37 + i * 11) & 0xFF);
        int n = chip_encode_frame(cases[i].cmd, payload, cases[i].len, stream + total,
                                  sizeof(stream) - total);
        CHECK(n > 0, "splitter vector encode cmd=%02x len=%zu", cases[i].cmd,
              cases[i].len);
        if (n <= 0)
            return;
        lens[expect_frames] = cases[i].len;
        cmds[expect_frames] = cases[i].cmd;
        expect_frames++;
        total += (size_t)n;
    }

    /* Push the whole stream one chunk at a time, in chunk sizes that do not
     * align with frame boundaries, and collect what comes out. */
    for (size_t chunk = 1; chunk <= 7; chunk++) {
        chip_splitter_t sp;
        chip_frame_view_t v;
        size_t wire = 0, got = 0, fed = 0;
        chip_splitter_init(&sp, raw, sizeof(raw), payload_buf, sizeof(payload_buf));
        while (fed < total) {
            size_t n = total - fed < chunk ? total - fed : chunk;
            CHECK(chip_splitter_push(&sp, stream + fed, n) == 0,
                  "splitter push failed chunk=%zu", chunk);
            fed += n;
            while (chip_splitter_pop(&sp, &v, &wire) == 1) {
                CHECK(got < expect_frames, "splitter returned extra frames");
                if (got >= expect_frames)
                    break;
                CHECK(v.cmd == cmds[got], "chunk=%zu frame %zu cmd %02x != %02x",
                      chunk, got, v.cmd, cmds[got]);
                CHECK(v.payload_len == lens[got],
                      "chunk=%zu frame %zu len %u != %zu", chunk, got,
                      v.payload_len, lens[got]);
                got++;
            }
        }
        CHECK(got == expect_frames, "chunk=%zu splitter returned %zu of %zu frames",
              chunk, got, expect_frames);
        CHECK(sp.raw_len == 0, "chunk=%zu splitter left %zu bytes", chunk,
              sp.raw_len);
    }

    /* Junk before a frame is dropped and counted; a corrupt checksum makes the
     * splitter resynchronise on the next sync instead of returning it. */
    {
        chip_splitter_t sp;
        chip_frame_view_t v;
        size_t wire = 0;
        static const uint8_t junk[] = {0x00, 0xAA, 0x0F, 0x11, 0x22, 0xAA};
        chip_splitter_init(&sp, raw, sizeof(raw), payload_buf, sizeof(payload_buf));
        chip_splitter_push(&sp, junk, sizeof(junk));
        chip_splitter_push(&sp, stream, total);
        int frames = 0;
        while (chip_splitter_pop(&sp, &v, &wire) == 1)
            frames++;
        CHECK(frames == (int)expect_frames, "junk prefix: %d frames", frames);
        CHECK(sp.dropped >= sizeof(junk), "junk prefix: dropped=%u", sp.dropped);
    }
    {
        size_t first = (size_t)(stream[2] | ((stream[3] & 0x0F) << 8)) + 6;
        uint8_t copy[4096];
        size_t n = first < sizeof(copy) ? first : sizeof(copy);
        memcpy(copy, stream, n);
        copy[n - 3] ^= 0xFF; /* blow up the checksum low byte */
        chip_splitter_t sp;
        chip_frame_view_t v;
        size_t wire = 0;
        chip_splitter_init(&sp, raw, sizeof(raw), payload_buf, sizeof(payload_buf));
        chip_splitter_push(&sp, copy, n);
        CHECK(chip_splitter_pop(&sp, &v, &wire) == 0,
              "corrupt checksum was returned as a frame");
    }
}

#include "test_meas.c"

int main(void)
{
    if (load_stock() != 0)
        return 2;
    test_encoder();
    test_decoder();
    test_known_vector();
    test_ephemeris();
    test_pvt();
    test_command_decode();
    test_splitter();
    test_startup_vector();
    test_meas_stock_fields();
    test_meas_stock_functions();
    test_meas_sky_fix();
    if (failures) {
        printf("FAILED (%d)\n", failures);
        return 1;
    }
    printf("PASS\n");
    return 0;
}
