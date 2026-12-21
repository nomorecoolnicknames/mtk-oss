// SPDX-License-Identifier: Apache-2.0
/*
 * The stock-compatible C interface of libmtkoss_jpeg.
 *
 * The phone's libJpgEncPipe.so is C++, so its five encoder functions carry mangled names
 * (_Z18jpegEncLockEncoderPi and friends) and the closed camera stack links against those. This
 * file reproduces them exactly - same names, same parameter types, same by-value struct - so the
 * replacement can be dropped in for the stock library and so the differential test can drive both
 * with one program (SPEC.md section 4).
 *
 * The behaviour follows the stock library, including its single-client rule: lock() records the
 * descriptor in a file-scope global and config/start/wait refuse any other descriptor. One
 * deliberate difference, noted in NOTES.md: unlock() clears the global, where the stock library
 * leaves it set; the visible result is the same (a later call with the old descriptor fails
 * either way), but a recycled descriptor number can no longer slip past the check.
 */
#include <stdint.h>
#include <string.h>
#include <unistd.h>

#include <jpeg.h>

#include "internal.h"
#include "mtkoss_jpeg.h"

/* JPEG_ENC_HAL_IN as the stock headers declare it: same layout as struct jpeg_enc_hal_in
 * (mtkoss_jpeg.h), under the name the mangled symbols encode. */
struct JPEG_ENC_HAL_IN {
    uint32_t dst_addr;
    uint32_t dst_size;
    uint32_t width;
    uint32_t height;
    uint32_t restart;
    uint32_t mem_stride;
    uint32_t src_luma;
    uint32_t src_chroma;
    uint8_t  exif;
    uint8_t  pad[3];
    uint32_t quality;
    uint32_t format;
};

enum JPEG_ENC_RESULT_ENUM {
    JPEG_ENC_OK = 0,
    JPEG_ENC_STALL = 1,
    JPEG_ENC_VCODEC_IRQ = 2,
};

/* Layout checks against the C declaration the core uses. */
static_assert(sizeof(JPEG_ENC_HAL_IN) == sizeof(struct jpeg_enc_hal_in), "JPEG_ENC_HAL_IN size");
static_assert(offsetof(JPEG_ENC_HAL_IN, format) == offsetof(struct jpeg_enc_hal_in, format),
              "JPEG_ENC_HAL_IN layout");

/* The descriptor lock() recorded; config/start/wait compare against it (libJpgEncPipe.so+0x3808,
 * :0x386a, :0x39ca, :0x39f0). */
static int g_stock_fd = -1;

static void to_core(const JPEG_ENC_HAL_IN *in, struct jpeg_enc_hal_in *out)
{
    memset(out, 0, sizeof(*out));
    out->dst_addr = in->dst_addr;
    out->dst_size = in->dst_size;
    out->width = in->width;
    out->height = in->height;
    out->restart = in->restart;
    out->mem_stride = in->mem_stride;
    out->src_luma = in->src_luma;
    out->src_chroma = in->src_chroma;
    out->exif = in->exif;
    out->quality = in->quality;
    out->format = in->format;
}

int jpegEncLockEncoder(int *fd)
{
    int d = mtkoss_enc_open();

    *fd = d; /* the stock library stores the descriptor before checking it (+0x37ce) */
    if (d < 0)
        return 1;
    if (mtkoss_enc_init(d) != 0) {
        close(d);
        *fd = -1;
        return 1;
    }
    g_stock_fd = d;
    return 0;
}

int jpegEncUnlockEncoder(int fd)
{
    /* No global-fd check here in the stock library (+0x3824); a DEINIT failure returns 1 without
     * closing, which leaks the descriptor (+0x3834-0x3840). */
    if (mtkoss_enc_deinit(fd) != 0)
        return 1;
    close(fd);
    if (g_stock_fd == fd)
        g_stock_fd = -1;
    return 0;
}

int jpegEncConfigEncoder(int fd, JPEG_ENC_HAL_IN in)
{
    struct jpeg_enc_hal_in core;

    if (fd != g_stock_fd)
        return 1;
    to_core(&in, &core);
    return mtkoss_enc_config(fd, &core) == 0 ? 0 : 1;
}

int jpegEncStart(int fd)
{
    if (fd != g_stock_fd)
        return 1;
    return mtkoss_enc_start(fd) == 0 ? 0 : 1;
}

int jpegEncWaitIRQ(int fd, long timeout_ms, unsigned int *fileSize,
                   JPEG_ENC_RESULT_ENUM *result)
{
    uint32_t fs = 0, res = 0, cc = 0;

    if (fd != g_stock_fd)
        return 1;
    if (mtkoss_enc_wait(fd, timeout_ms, &fs, &res, &cc) != 0)
        return 1;
    *fileSize = fs;
    /* The stock mapping (+0x3a20-0x3a32): 0, 1 and 2 are stored as they are; a larger code leaves
     * the caller's variable untouched. */
    if (res <= 2)
        *result = (JPEG_ENC_RESULT_ENUM)res;
    return 0;
}
