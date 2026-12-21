// SPDX-License-Identifier: Apache-2.0
/*
 * Drives MtkossVenCore — the driver wrapper the Codec2 component
 * c2.mtkoss.avc.encoder uses — through a scripted scenario, for the
 * differential test (tests/run.sh, core-* cases).
 *
 * The same object code is linked twice: against the stock libraries
 * (libvcodecdrv.so + libvcodec_utility.so + libvcodec_oal.so) and against
 * the open driver (components/venc/src).  run.sh compares the emulated
 * kernel's trace, this program's output and the engine's buffer hashes
 * between the two runs, so what is proven here is that the wrapper drives
 * both drivers identically: the parameter mapping (fps enum, profile enum,
 * intra period, Q16 frame rate), the frame and bitstream buffer geometry,
 * the SPS/PPS header write and the per-frame encode loop with its key-frame
 * flag.
 *
 * Environment:
 *   V_W, V_H        frame size (default 320x240)
 *   V_FPS           15 or 30 (default 30)
 *   V_BITRATE       bits per second (default 384000)
 *   V_INTRA         intra period in frames (default 30)
 *   V_PROFILE       driver profile enum: 1 baseline, 4 main, 16 high
 *   V_FRAMES        frames to encode (default 8)
 *   V_CONF          device configuration for the open driver (the stock
 *                   libraries do not provide venc_drv_set_config_path, so
 *                   the weak reference stays NULL there)
 *
 * The Codec2 component itself cannot run here: the emulated sysroot is the
 * phone's Android 6 userland, which has no codec2.  What would settle the
 * component's own logic (work flow, config updates, buffer hand-off) is a
 * run on the phone or in a full Android 11 build.
 */
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "MtkossVenCore.h"

using android::MtkossVenCore;

extern "C" void venc_drv_set_config_path(const char *path) __attribute__((weak));

static int env_int(const char *name, int def)
{
    const char *e = getenv(name);
    return e ? atoi(e) : def;
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);

    if (venc_drv_set_config_path) {
        const char *conf = getenv("V_CONF");
        venc_drv_set_config_path(conf);
    }

    uint32_t w = (uint32_t)env_int("V_W", 320);
    uint32_t h = (uint32_t)env_int("V_H", 240);
    uint32_t fps = (uint32_t)env_int("V_FPS", 30);
    uint32_t bitrate = (uint32_t)env_int("V_BITRATE", 384000);
    uint32_t intra = (uint32_t)env_int("V_INTRA", 30);
    uint32_t profile = (uint32_t)env_int("V_PROFILE", 1);
    int frames = env_int("V_FRAMES", 8);

    MtkossVenCore core;
    if (!core.init(w, h, fps, bitrate, intra, profile)) {
        printf("init ret=fail\n");
        return 1;
    }
    printf("init ret=ok %ux%u fps=%u bitrate=%u intra=%u profile=%u\n", w, h, fps, bitrate,
           intra, profile);
    printf("geometry ystride=%zu cstride=%zu bscap=%zu\n", core.lumaStride(),
           core.chromaStride(), core.bitstreamCapacity());

    size_t n = core.writeHeader();
    printf("header n=%zu bytes=", n);
    for (size_t i = 0; i < n; i++)
        printf("%02x", core.bitstream()[i]);
    printf("\n");
    if (n == 0)
        return 1;

    /* A deterministic pattern per frame, written through the wrapper's plane
     * accessors exactly like the component's copyFrame() does. */
    for (int f = 0; f < frames; f++) {
        uint8_t *y = core.frameY();
        for (uint32_t r = 0; r < h; r++)
            for (uint32_t c = 0; c < w; c++)
                y[r * core.lumaStride() + c] = (uint8_t)(r + c + f * 3);
        uint8_t *v = core.frameV();
        uint8_t *u = core.frameU();
        for (uint32_t r = 0; r < h / 2; r++)
            for (uint32_t c = 0; c < w / 2; c++) {
                v[r * core.chromaStride() + c] = (uint8_t)(0x80 + f);
                u[r * core.chromaStride() + c] = (uint8_t)(0x40 + f);
            }

        bool key = false;
        if (!core.encodeFrame(&key)) {
            printf("encode idx=%d ret=fail\n", f);
            return 1;
        }
        printf("encode idx=%d key=%d bsSize=%zu\n", f, key ? 1 : 0, core.bitstreamSize());
    }

    core.release();
    printf("release ret=ok\n");
    return 0;
}
