// SPDX-License-Identifier: Apache-2.0
/*
 * Differential driver for the decode engine (MtkossAvcCore).
 *
 * The same engine runs twice on the same stream: once with the stock
 * libvcodecdrv.so (plus the stock libvcodec_utility.so) and once with the open
 * driver component.  Everything the engine sees is printed - driver return
 * codes, the physical address of every picture buffer and the order in which
 * pictures come back - and tests/run.sh compares the two runs together with
 * the emulated register windows and ioctl log.
 *
 *   core_t <stream.h264>
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <vector>

#include "MtkossAvcCore.h"
#include "MtkossIonPool.h"
#include "vcodec_abi.h"

/* The engine's picture memory is the component's own pool
 * (src/c2/MtkossIonPool.cpp), so the same ION conversation is exercised here as
 * on the phone; tests/pool_t.cpp is what compares that conversation. */

/* ---- stream splitting -------------------------------------------------- */

struct AccessUnit {
    std::vector<uint8_t> data;
};

static std::vector<uint8_t> read_file(const char *path)
{
    std::vector<uint8_t> data;
    FILE *f = fopen(path, "rb");
    long n;

    if (!f) {
        perror(path);
        return data;
    }
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    data.resize((size_t)n);
    if (fread(data.data(), 1, data.size(), f) != data.size())
        data.clear();
    fclose(f);
    return data;
}

static size_t find_start(const std::vector<uint8_t> &d, size_t from, size_t *sc_len)
{
    for (size_t i = from; i + 3 <= d.size(); i++) {
        if (d[i] == 0 && d[i + 1] == 0) {
            if (d[i + 2] == 1) {
                *sc_len = 3;
                return i;
            }
            if (i + 4 <= d.size() && d[i + 2] == 0 && d[i + 3] == 1) {
                *sc_len = 4;
                return i;
            }
        }
    }
    return d.size();
}

/* first_mb_in_slice, the first ue(v) of a slice header, after the
 * emulation-prevention bytes of the NAL payload are removed. */
static size_t first_mb_in_slice(const uint8_t *nal, size_t len)
{
    uint8_t rbsp[64];
    size_t i, n = 0, bits = 0, zeros = 0;
    size_t value = 0;

    for (i = 1; i < len && n < sizeof(rbsp); i++) { /* skip the NAL header byte */
        if (zeros >= 2 && nal[i] == 3) {
            zeros = 0;
            continue;
        }
        rbsp[n++] = nal[i];
        zeros = (nal[i] == 0) ? zeros + 1 : 0;
    }
    /* ue(v): count leading zeros, then read that many bits after the one. */
    for (i = 0; i < n * 8; i++) {
        int bit = (rbsp[i >> 3] >> (7 - (i & 7))) & 1;
        if (bit)
            break;
        bits++;
        if (bits > 31)
            return (size_t)-1;
    }
    for (i = bits + 1; i <= bits * 2 && i < n * 8; i++)
        value = (value << 1) | ((rbsp[i >> 3] >> (7 - (i & 7))) & 1);
    return ((size_t)1 << bits) - 1 + value;
}

int main(int argc, char **argv)
{
    MtkossIonPool pool;
    MtkossAvcCore core;
    std::vector<uint8_t> data, csd;
    std::vector<AccessUnit> aus;
    uint32_t frame = 0;
    int pictures = 0;

    if (argc < 2) {
        fprintf(stderr, "usage: %s <stream.h264>\n", argv[0]);
        return 2;
    }
    data = read_file(argv[1]);
    if (data.empty())
        return 2;

    /* Split into NAL units; SPS/PPS become the codec-specific data.  A VCL NAL
     * whose slice header has first_mb_in_slice == 0 starts a new access unit,
     * so the slices of one picture stay together. */
    {
        size_t off = 0, sc = 0;

        while (off < data.size()) {
            size_t sc_off = find_start(data, off, &sc);
            size_t nal_start, nal_end;
            int type;

            if (sc_off >= data.size())
                break;
            nal_start = sc_off + sc;
            nal_end = find_start(data, nal_start, &sc);
            if (nal_end >= data.size())
                nal_end = data.size();
            type = data[nal_start] & 0x1f;
            if (type == 7 || type == 8) {
                csd.insert(csd.end(), data.begin() + sc_off, data.begin() + nal_end);
            } else if (type == 1 || type == 5) {
                size_t first_mb = first_mb_in_slice(&data[nal_start], nal_end - nal_start);
                if (aus.empty() || first_mb == 0) {
                    AccessUnit au;
                    aus.push_back(au);
                }
                aus.back().data.insert(aus.back().data.end(), data.begin() + sc_off,
                                       data.begin() + nal_end);
            }
            off = nal_end;
            if (nal_end <= sc_off)
                break;
        }
    }

    core.on_call = [](const char *call, int result, uint32_t pa) {
        printf("call %s ret=%d pa=%08x\n", call, result, pa);
    };
    core.on_output = [](const MtkossOutput &out) {
        printf("out id=%d pa=%08x ts=%u %ux%u\n", out.buffer_id, out.pa, out.timestamp,
               out.width, out.height);
    };

    if (csd.empty() || aus.empty()) {
        fprintf(stderr, "no SPS/PPS or no picture in %s\n", argv[1]);
        return 2;
    }
    printf("stream aus=%zu csd=%zu\n", aus.size(), csd.size());
    if (!core.init(&pool, csd.data(), csd.size(), 1920, 1088)) {
        printf("init failed\n");
        return 1;
    }
    printf("seq %ux%u pic=%ux%u\n", core.codedWidth(), core.codedHeight(), core.width(),
           core.height());
    for (size_t i = 0; i < aus.size(); i++) {
        if (!core.decode(aus[i].data.data(), aus[i].data.size(), frame++))
            printf("decode failed at au %zu\n", i);
        pictures++;
    }
    core.flush();
    printf("pictures=%d\n", pictures);
    core.release();
    return 0;
}
