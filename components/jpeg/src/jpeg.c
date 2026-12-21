// SPDX-License-Identifier: Apache-2.0
/*
 * Open JPEG encoder for the MT6735/MT6737 family: the hardware encoder over /proc/mtk_jpeg and a
 * software fallback through the platform libjpeg.
 *
 * This file is the C core: the command helpers (internal.h) and the convenience API the open
 * camera HAL uses (mtkoss_jpeg.h). The stock-compatible C interface lives in stock_api.cpp,
 * because the stock library is C++ and its callers link against mangled names.
 *
 * Written from SPEC.md; see NOTES.md for what is not implemented.
 */
#include "internal.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "swcodec.h"

/* ---- command helpers ------------------------------------------------------------------------- */

int mtkoss_enc_open(void)
{
    /* The stock library opens read-only (libJpgEncPipe.so+0x37be: flags 0); the driver ignores the
     * flags either way (SPEC.md section 1). */
    return open(JPEG_NODE, O_RDONLY);
}

int mtkoss_enc_init(int fd)
{
    return ioctl(fd, JPEG_ENC_IOCTL_INIT);
}

void mtkoss_enc_build_config(const struct jpeg_enc_hal_in *in, struct jpeg_enc_drv_in *cfg)
{
    uint32_t is_nv = (in->format == JPEG_ENC_FORMAT_NV12 || in->format == JPEG_ENC_FORMAT_NV21);
    uint32_t w = in->width, h = in->height;
    uint32_t img_stride, aligned_h, total_du;

    memset(cfg, 0, sizeof(*cfg));

    /* imgStride: 16-byte rows for the semi-planar formats, 32-byte rows of packed 4:2:2 otherwise
     * (libJpgEncPipe.so+0x38ba-0x3906). */
    if (is_nv)
        img_stride = (((w + 1) & ~1u) + 15u) & ~15u;
    else
        img_stride = (((((w + 1) & ~1u) * 2u) + 31u)) & ~31u;

    /* MCU rows: 16 lines per MCU for 4:2:0, 8 for 4:2:2 (:0x38a6-0x38cc, :0x390a-0x391a). */
    aligned_h = is_nv ? ((h + 15u) & ~15u) : ((h + 7u) & ~7u);

    /* totalEncDU = MCUs per row * MCU rows * DUs per MCU - 1 (:0x3920-0x3944). */
    total_du = (((w + 15u) & ~15u) >> 4) * (aligned_h >> (is_nv ? 4 : 3)) * (is_nv ? 6u : 4u) - 1u;

    cfg->dstBufferAddr = in->dst_addr & ~0xfu;
    cfg->dstBufferSize = in->dst_size;
    cfg->encWidth = w;
    cfg->encHeight = h;
    cfg->enableEXIF = in->exif;
    cfg->encQuality = in->quality;
    cfg->encFormat = in->format;
    cfg->restartInterval = in->restart;
    cfg->srcBufferAddr = in->src_luma;
    cfg->srcChromaAddr = in->src_chroma;
    cfg->imgStride = img_stride;
    cfg->memStride = in->mem_stride;
    cfg->totalEncDU = total_du;
    cfg->dstBufAddrOffsetMask = in->dst_addr & 0xfu;
}

int mtkoss_enc_config(int fd, const struct jpeg_enc_hal_in *in)
{
    struct jpeg_enc_drv_in cfg;

    mtkoss_enc_build_config(in, &cfg);
    return ioctl(fd, JPEG_ENC_IOCTL_CONFIG, &cfg);
}

int mtkoss_enc_start(int fd)
{
    return ioctl(fd, JPEG_ENC_IOCTL_START);
}

int mtkoss_enc_wait(int fd, long timeout_ms, uint32_t *file_size, uint32_t *result,
                    uint32_t *cycle_count)
{
    struct jpeg_enc_wait32 wait;
    uint32_t fs = 0, res = 0, cc = 0;
    int ret;

    /* The 16-byte compat block carries three *pointers*; the driver writes through them
     * (SPEC.md section 2). */
    wait.timeout_ms = (int32_t)timeout_ms;
    wait.fileSize = (uint32_t)(uintptr_t)&fs;
    wait.result = (uint32_t)(uintptr_t)&res;
    wait.cycleCount = (uint32_t)(uintptr_t)&cc;

    ret = ioctl(fd, JPEG_ENC_IOCTL_WAIT, &wait);
    if (ret == 0) {
        *file_size = fs;
        *result = res;
        *cycle_count = cc;
    }
    return ret;
}

int mtkoss_enc_deinit(int fd)
{
    return ioctl(fd, JPEG_ENC_IOCTL_DEINIT);
}

/* ---- convenience interface for the open HAL --------------------------------------------------- */

/* Maps a JPEG_ENC_QUALITY_* index to the 0-100 scale the software codec uses. The enum names are
 * the quality numbers (JpegDrvEncQuality, jpeg_drv_common.h:29-46). */
static int quality_scalar(uint32_t q)
{
    static const int table[16] = {
        60, 80, 90, 95, 39, 68, 84, 92, 0, 48, 74, 87, 0, 34, 64, 82
    };

    if (q < 16 && table[q] != 0)
        return table[q];
    return 75;
}

int mtkoss_jpeg_quality_index(int quality)
{
    static const int table[16] = {
        60, 80, 90, 95, 39, 68, 84, 92, 0, 48, 74, 87, 0, 34, 64, 82
    };
    int best = 2; /* JPEG_ENC_QUALITY_Q90 */
    int best_diff = 1000;

    if (quality < 1)
        quality = 1;
    if (quality > 100)
        quality = 100;
    for (int i = 0; i < 16; i++) {
        int diff;

        if (table[i] == 0)
            continue;
        diff = table[i] - quality;
        if (diff < 0)
            diff = -diff;
        if (diff < best_diff) {
            best_diff = diff;
            best = i;
        }
    }
    return best;
}

/* One hardware encode attempt. Returns 0 on success, -1 with errno set otherwise; a failure here
 * is what sends the caller to the software path. */
static int encode_hw(const struct mtkoss_jpeg_job *job, size_t *out_len)
{
    struct jpeg_enc_hal_in in;
    uint32_t file_size = 0, result = 0, cycle = 0;
    int fd, ret = -1;

    if (!job->dst_pa || !job->src_luma_pa) {
        errno = ENODEV;
        return -1;
    }

    fd = mtkoss_enc_open();
    if (fd < 0)
        return -1;
    if (mtkoss_enc_init(fd) != 0)
        goto out_close;

    memset(&in, 0, sizeof(in));
    in.dst_addr = job->dst_pa;
    in.dst_size = (uint32_t)job->dst_size;
    in.width = job->width;
    in.height = job->height;
    in.restart = job->restart;
    in.mem_stride = job->mem_stride;
    in.src_luma = job->src_luma_pa;
    in.src_chroma = job->src_chroma_pa;
    in.exif = (uint8_t)(job->exif ? 1 : 0);
    in.quality = job->quality;
    in.format = job->format;

    if (mtkoss_enc_config(fd, &in) != 0)
        goto out_deinit;
    if (mtkoss_enc_start(fd) != 0)
        goto out_deinit;
    if (mtkoss_enc_wait(fd, 3000, &file_size, &result, &cycle) != 0)
        goto out_deinit;
    if (result != JPEG_ENC_RESULT_DONE || file_size == 0 || file_size > job->dst_size) {
        errno = EIO;
        goto out_deinit;
    }
    *out_len = file_size;
    ret = 0;

out_deinit:
    mtkoss_enc_deinit(fd);
out_close:
    close(fd);
    return ret;
}

int mtkoss_jpeg_encode(const struct mtkoss_jpeg_job *job, size_t *out_len)
{
    if (!job || !out_len || !job->dst_va || job->dst_size == 0) {
        errno = EINVAL;
        return -1;
    }
    if (encode_hw(job, out_len) == 0)
        return 0;
    return swjpeg_encode(job, quality_scalar(job->quality), out_len);
}

int mtkoss_jpeg_decode(const uint8_t *jpg, size_t jpg_len, struct mtkoss_jpeg_image *out)
{
    if (!jpg || jpg_len == 0 || !out) {
        errno = EINVAL;
        return -1;
    }
    return swjpeg_decode(jpg, jpg_len, out);
}
