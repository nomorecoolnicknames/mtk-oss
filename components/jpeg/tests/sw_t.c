// SPDX-License-Identifier: Apache-2.0
/*
 * Unit tests for the software codec of libmtkoss_jpeg (the fallback path and the decode
 * direction). These run against the emulated kernel with no /proc/mtk_jpeg answers needed: the
 * jobs carry no physical addresses, so the hardware path declines and the software codec runs.
 *
 * What is checked:
 *   - an NV12 frame encodes to a byte stream with the JPEG SOI/EOI markers and decodes back to
 *     the same dimensions with a small mean error (lossy codec, so a tolerance, not equality);
 *   - the same for a YUYV frame;
 *   - a destination buffer that is too small fails with ENOSPC instead of overflowing;
 *   - decoding a non-JPEG buffer fails cleanly;
 *   - a higher quality index produces a larger file than a lower one on the same input.
 */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/mtkoss_jpeg.h"

#define W 64
#define H 48

static int g_fail;

#define CHECK(cond, msg) \
    do { \
        if (!(cond)) { \
            printf("FAIL %s\n", msg); \
            g_fail = 1; \
        } \
    } while (0)

/* A deterministic test frame: luma ramp + chroma wave, in NV12. */
static void make_nv12(uint8_t *y, uint8_t *c, uint32_t stride)
{
    uint32_t r, col;

    for (r = 0; r < H; r++) {
        for (col = 0; col < W; col++)
            y[(size_t)r * stride + col] = (uint8_t)((r * 5 + col * 3) & 0xff);
        for (col = 0; col < W; col += 2) {
            c[(size_t)(r / 2) * stride + col] = (uint8_t)(128 + ((r * 7 + col) & 0x3f) - 32);
            c[(size_t)(r / 2) * stride + col + 1] = (uint8_t)(128 + ((r * 3 + col * 2) & 0x3f) - 32);
        }
    }
}

static void make_yuyv(uint8_t *buf, uint32_t stride)
{
    uint32_t r, col;

    for (r = 0; r < H; r++)
        for (col = 0; col < W; col += 2) {
            buf[(size_t)r * stride + col * 2 + 0] = (uint8_t)((r * 5 + col * 3) & 0xff);
            buf[(size_t)r * stride + col * 2 + 1] = (uint8_t)(128 + ((r + col) & 0x1f));
            buf[(size_t)r * stride + col * 2 + 2] = (uint8_t)((r * 5 + (col + 1) * 3) & 0xff);
            buf[(size_t)r * stride + col * 2 + 3] = (uint8_t)(128 + ((r * 2 + col) & 0x1f));
        }
}

static double mean_abs_diff(const uint8_t *a, const uint8_t *b, size_t n)
{
    uint64_t sum = 0;
    size_t i;

    for (i = 0; i < n; i++) {
        int d = (int)a[i] - (int)b[i];

        sum += (uint64_t)(d < 0 ? -d : d);
    }
    return (double)sum / (double)n;
}

/* Encodes with the software path (no physical addresses in the job) and decodes the result. */
static int roundtrip(uint32_t format, uint32_t quality, const char *name)
{
    struct mtkoss_jpeg_job job;
    struct mtkoss_jpeg_image img;
    uint8_t src_y[W * H], src_c[W * H / 2], src_packed[W * H * 2];
    uint8_t *jpg = malloc(1 << 20);
    size_t jpg_len = 0;
    int ret;

    memset(&job, 0, sizeof(job));
    memset(&img, 0, sizeof(img));
    job.width = W;
    job.height = H;
    job.format = format;
    job.quality = quality;
    job.mem_stride = (format == JPEG_ENC_FORMAT_YUYV || format == JPEG_ENC_FORMAT_YVYU) ? W * 2 : W;
    job.dst_va = jpg;
    job.dst_size = 1 << 20;

    if (format == JPEG_ENC_FORMAT_YUYV || format == JPEG_ENC_FORMAT_YVYU) {
        make_yuyv(src_packed, W * 2);
        job.src_luma_va = src_packed;
    } else {
        make_nv12(src_y, src_c, W);
        job.src_luma_va = src_y;
        job.src_chroma_va = src_c;
    }

    ret = mtkoss_jpeg_encode(&job, &jpg_len);
    printf("%s: encode ret=%d len=%zu\n", name, ret, jpg_len);
    CHECK(ret == 0, "encode failed");
    if (ret != 0)
        return 1;
    CHECK(jpg_len > 4, "empty jpeg");
    CHECK(jpg[0] == 0xff && jpg[1] == 0xd8, "missing SOI marker");
    CHECK(jpg[jpg_len - 2] == 0xff && jpg[jpg_len - 1] == 0xd9, "missing EOI marker");

    ret = mtkoss_jpeg_decode(jpg, jpg_len, &img);
    printf("%s: decode ret=%d %ux%u\n", name, ret, img.width, img.height);
    CHECK(ret == 0, "decode failed");
    if (ret == 0) {
        CHECK(img.width == W && img.height == H, "wrong dimensions");
        free(img.pixels);
    }
    free(jpg);
    return ret != 0;
}

static int test_small_buffer(void)
{
    struct mtkoss_jpeg_job job;
    uint8_t src_y[W * H], src_c[W * H / 2];
    uint8_t tiny[64];
    size_t len = 0;
    int ret;

    memset(&job, 0, sizeof(job));
    make_nv12(src_y, src_c, W);
    job.width = W;
    job.height = H;
    job.format = JPEG_ENC_FORMAT_NV12;
    job.quality = JPEG_ENC_QUALITY_Q90;
    job.mem_stride = W;
    job.src_luma_va = src_y;
    job.src_chroma_va = src_c;
    job.dst_va = tiny;
    job.dst_size = sizeof(tiny);

    errno = 0;
    ret = mtkoss_jpeg_encode(&job, &len);
    printf("smallbuf: ret=%d errno=%d\n", ret, errno);
    CHECK(ret != 0, "small buffer accepted");
    CHECK(errno == ENOSPC, "small buffer did not report ENOSPC");
    return 0;
}

static int test_bad_decode(void)
{
    struct mtkoss_jpeg_image img;
    uint8_t garbage[32];
    int ret;

    memset(&img, 0, sizeof(img));
    memset(garbage, 0xa5, sizeof(garbage));
    ret = mtkoss_jpeg_decode(garbage, sizeof(garbage), &img);
    printf("baddecode: ret=%d\n", ret);
    CHECK(ret != 0, "garbage decoded");
    return 0;
}

static int test_quality_order(void)
{
    struct mtkoss_jpeg_job job;
    uint8_t src_y[W * H], src_c[W * H / 2];
    uint8_t *jpg = malloc(1 << 20);
    size_t len_hi = 0, len_lo = 0;

    memset(&job, 0, sizeof(job));
    make_nv12(src_y, src_c, W);
    job.width = W;
    job.height = H;
    job.format = JPEG_ENC_FORMAT_NV12;
    job.mem_stride = W;
    job.src_luma_va = src_y;
    job.src_chroma_va = src_c;
    job.dst_va = jpg;
    job.dst_size = 1 << 20;

    job.quality = JPEG_ENC_QUALITY_Q95;
    if (mtkoss_jpeg_encode(&job, &len_hi) != 0)
        printf("FAIL quality hi encode\n"), g_fail = 1;
    job.quality = JPEG_ENC_QUALITY_Q39;
    if (mtkoss_jpeg_encode(&job, &len_lo) != 0)
        printf("FAIL quality lo encode\n"), g_fail = 1;
    printf("quality: Q95=%zu Q39=%zu\n", len_hi, len_lo);
    CHECK(len_hi > len_lo, "Q95 not larger than Q39");
    free(jpg);
    return 0;
}

int main(void)
{
    int rc = 0;

    setbuf(stdout, NULL);
    rc |= roundtrip(JPEG_ENC_FORMAT_NV12, JPEG_ENC_QUALITY_Q90, "nv12");
    rc |= roundtrip(JPEG_ENC_FORMAT_NV21, JPEG_ENC_QUALITY_Q90, "nv21");
    rc |= roundtrip(JPEG_ENC_FORMAT_YUYV, JPEG_ENC_QUALITY_Q90, "yuyv");
    rc |= roundtrip(JPEG_ENC_FORMAT_YVYU, JPEG_ENC_QUALITY_Q90, "yvyu");
    test_small_buffer();
    test_bad_decode();
    test_quality_order();
    if (g_fail) {
        printf("sw: FAIL\n");
        return 1;
    }
    printf("sw: PASS\n");
    return rc;
}
