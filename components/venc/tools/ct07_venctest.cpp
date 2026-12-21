// SPDX-License-Identifier: Apache-2.0
/*
 * ct07_venctest: encode synthetic frames to an .h264 file on the phone.
 *
 * The emulated kernel cannot run the RCPU, so the differential tests
 * (tests/run.sh) prove the register program and the buffer contents but
 * never a real bitstream.  This tool produces one on the device: it
 * encodes N deterministic synthetic frames through the open driver
 * (src/c2/MtkossVenCore.cpp, the same wrapper the Codec2 component uses)
 * and writes the produced bytes to a file, SPS/PPS first, annex B —
 * exactly what the engine wrote, nothing re-framed.
 *
 *   ct07_venctest [options] out.h264
 *     -w W        width           (default 320)
 *     -h H        height          (default 240)
 *     -f FPS      15 or 30       (default 30)
 *     -b BPS      bitrate, bps    (default 384000)
 *     -i N        intra period   (default 30 frames)
 *     -p P        profile enum   (default 1: 1 baseline, 4 main, 16 high)
 *     -n N        frames         (default 30)
 *     -c FILE     device configuration (default /vendor/etc/mtkoss/venc.conf)
 *     -y          also write out.yuv, the exact bytes fed to the encoder
 *
 * The frame content is a deterministic function of the frame index (a
 * moving box over a gradient with a frame-counter bar), so two runs
 * produce identical input and their outputs are comparable byte for byte.
 * out.yuv holds those input bytes in the driver's frame-buffer layout
 * (SPEC.md 8.4), so the owner can decode out.h264 with any software
 * H.264 decoder and compare the pictures against out.yuv (NOTES.md
 * describes the flow and what to compare against the stock encoder).
 *
 * Exit status 0 only if every frame encoded.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>

#include "MtkossVenCore.h"

using android::MtkossVenCore;

extern "C" void venc_drv_set_config_path(const char *path);

namespace {

/* The synthetic frame: a gradient background, a white box moving one
 * pixel per frame diagonally, and a bar whose length counts the frames.
 * Everything is a function of (x, y, frame), so the input is exactly
 * reproducible. */
void paint_frame(MtkossVenCore &core, int frame) {
    const uint32_t w = core.width(), h = core.height();
    uint8_t *y = core.frameY();
    uint8_t *v = core.frameV();
    uint8_t *u = core.frameU();
    const size_t ys = core.lumaStride(), cs = core.chromaStride();

    const int box = 32;
    const int bx = (frame * 3) % (int)w;
    const int by = (frame * 2) % (int)h;

    for (uint32_t r = 0; r < h; r++) {
        uint8_t *row = y + r * ys;
        for (uint32_t c = 0; c < w; c++) {
            int in_box = (int)c >= bx && (int)c < bx + box &&
                         (int)r >= by && (int)r < by + box;
            /* The counter bar: the top frame rows fill left to right. */
            int in_bar = r < 4 && c < (uint32_t)(frame * (int)w / 64);
            row[c] = (uint8_t)(in_box ? 235 : in_bar ? 180 : (r + c) / 2);
        }
    }
    for (uint32_t r = 0; r < h / 2; r++) {
        uint8_t *ru = u + r * cs;
        uint8_t *rv = v + r * cs;
        for (uint32_t c = 0; c < w / 2; c++) {
            ru[c] = (uint8_t)(96 + ((r + c + frame) & 0x3f));
            rv[c] = (uint8_t)(160 - ((r + c + frame) & 0x3f));
        }
    }
}

int env_int(int argc, char **argv, const char *opt, int def) {
    for (int i = 1; i + 1 < argc; i++)
        if (strcmp(argv[i], opt) == 0)
            return atoi(argv[i + 1]);
    return def;
}

const char *env_str(int argc, char **argv, const char *opt, const char *def) {
    for (int i = 1; i + 1 < argc; i++)
        if (strcmp(argv[i], opt) == 0)
            return argv[i + 1];
    return def;
}

bool has_opt(int argc, char **argv, const char *opt) {
    for (int i = 1; i < argc; i++)
        if (strcmp(argv[i], opt) == 0)
            return true;
    return false;
}

}  // namespace

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr,
                "usage: ct07_venctest [-w W] [-h H] [-f FPS] [-b BPS] [-i INTRA]\n"
                "                     [-p PROFILE] [-n FRAMES] [-c CONF] [-y] out.h264\n");
        return 2;
    }
    const char *out_path = argv[argc - 1];
    if (out_path[0] == '-') {
        fprintf(stderr, "ct07_venctest: missing output file\n");
        return 2;
    }

    const uint32_t w = (uint32_t)env_int(argc, argv, "-w", 320);
    const uint32_t h = (uint32_t)env_int(argc, argv, "-h", 240);
    const uint32_t fps = (uint32_t)env_int(argc, argv, "-f", 30);
    const uint32_t bitrate = (uint32_t)env_int(argc, argv, "-b", 384000);
    const uint32_t intra = (uint32_t)env_int(argc, argv, "-i", 30);
    const uint32_t profile = (uint32_t)env_int(argc, argv, "-p", 1);
    const int frames = env_int(argc, argv, "-n", 30);
    const char *conf = env_str(argc, argv, "-c", nullptr);
    const bool dump_yuv = has_opt(argc, argv, "-y");

    if (conf)
        venc_drv_set_config_path(conf);

    MtkossVenCore core;
    if (!core.init(w, h, fps, bitrate, intra, profile)) {
        fprintf(stderr, "ct07_venctest: driver refused %ux%u %u fps %u bps intra %u profile %u\n",
                w, h, fps, bitrate, intra, profile);
        return 1;
    }

    std::string yuv_path;
    FILE *yuv = nullptr;
    if (dump_yuv) {
        yuv_path = out_path;
        size_t dot = yuv_path.find_last_of('.');
        yuv_path = (dot == std::string::npos ? yuv_path : yuv_path.substr(0, dot)) + ".yuv";
        yuv = fopen(yuv_path.c_str(), "wb");
        if (!yuv) {
            fprintf(stderr, "ct07_venctest: cannot write %s\n", yuv_path.c_str());
            return 1;
        }
    }

    FILE *out = fopen(out_path, "wb");
    if (!out) {
        fprintf(stderr, "ct07_venctest: cannot write %s\n", out_path);
        return 1;
    }

    /* SPS/PPS first, the bytes the driver generated (SPEC.md 9). */
    size_t n = core.writeHeader();
    if (n == 0) {
        fprintf(stderr, "ct07_venctest: header write failed\n");
        fclose(out);
        return 1;
    }
    fwrite(core.bitstream(), 1, n, out);
    printf("header bytes=%zu\n", n);

    size_t total = n;
    int keys = 0;
    for (int f = 0; f < frames; f++) {
        paint_frame(core, f);
        if (yuv) {
            /* The exact bytes the engine reads: Y, then V, then U, each
             * with its stride (SPEC.md 8.4). */
            for (uint32_t r = 0; r < h; r++)
                fwrite(core.frameY() + r * core.lumaStride(), 1, w, yuv);
            for (uint32_t r = 0; r < h / 2; r++) {
                fwrite(core.frameV() + r * core.chromaStride(), 1, w / 2, yuv);
                fwrite(core.frameU() + r * core.chromaStride(), 1, w / 2, yuv);
            }
        }
        bool key = false;
        if (!core.encodeFrame(&key)) {
            fprintf(stderr, "ct07_venctest: encode failed at frame %d\n", f);
            fclose(out);
            return 1;
        }
        fwrite(core.bitstream(), 1, core.bitstreamSize(), out);
        total += core.bitstreamSize();
        keys += key ? 1 : 0;
        printf("frame %d key=%d bytes=%zu\n", f, key ? 1 : 0, core.bitstreamSize());
    }

    fclose(out);
    if (yuv)
        fclose(yuv);
    core.release();
    printf("done frames=%d keys=%d total_bytes=%zu file=%s\n", frames, keys, total, out_path);
    return 0;
}
