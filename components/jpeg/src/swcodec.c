// SPDX-License-Identifier: Apache-2.0
/* Software JPEG codec through the platform libjpeg (libjpeg-turbo in the Android 11 tree).
 * Internal to libmtkoss_jpeg; see jpeg.h for the public interface.
 *
 * The encode path converts the source format to RGB24 and lets libjpeg do the colour transform and
 * downsampling; the decode path asks libjpeg for RGB24 directly. Both use hand-written memory
 * source/destination managers instead of jpeg_mem_src/jpeg_mem_dest so the same code links against
 * any libjpeg-turbo the image carries. */
#include "swcodec.h"

#include <errno.h>
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>

#include <jpeglib.h>

/* ---- error handling: longjmp back instead of the default exit() ------------------------------ */

struct swjpeg_err {
    struct jpeg_error_mgr pub;
    jmp_buf jump;
};

static void swjpeg_error_exit(j_common_ptr cinfo)
{
    struct swjpeg_err *err = (struct swjpeg_err *)cinfo->err;

    longjmp(err->jump, 1);
}

/* ---- memory destination manager --------------------------------------------------------------- */

struct mem_dest {
    struct jpeg_destination_mgr pub;
    uint8_t *buf;
    size_t size;
    size_t used;
    int overflow;
};

static void mem_init_destination(j_compress_ptr cinfo)
{
    struct mem_dest *dest = (struct mem_dest *)cinfo->dest;

    dest->pub.next_output_byte = dest->buf;
    dest->pub.free_in_buffer = dest->size;
    dest->used = 0;
    dest->overflow = 0;
}

static boolean mem_empty_output_buffer(j_compress_ptr cinfo)
{
    struct mem_dest *dest = (struct mem_dest *)cinfo->dest;
    static uint8_t dummy;

    /* No growing: the caller's buffer is fixed. Record the overflow and feed the compressor a
     * scratch byte so it can finish; the caller checks dest->overflow and discards the result. */
    dest->overflow = 1;
    dest->pub.next_output_byte = &dummy;
    dest->pub.free_in_buffer = 1;
    return TRUE;
}

static void mem_term_destination(j_compress_ptr cinfo)
{
    struct mem_dest *dest = (struct mem_dest *)cinfo->dest;

    dest->used = dest->size - dest->pub.free_in_buffer;
}

static void mem_dest_mgr(j_compress_ptr cinfo, struct mem_dest *dest, uint8_t *buf, size_t size)
{
    dest->pub.init_destination = mem_init_destination;
    dest->pub.empty_output_buffer = mem_empty_output_buffer;
    dest->pub.term_destination = mem_term_destination;
    dest->buf = buf;
    dest->size = size;
    cinfo->dest = &dest->pub;
}

/* ---- memory source manager -------------------------------------------------------------------- */

struct mem_src {
    struct jpeg_source_mgr pub;
    const uint8_t *buf;
    size_t size;
};

static void mem_init_source(j_decompress_ptr cinfo)
{
    struct mem_src *src = (struct mem_src *)cinfo->src;

    src->pub.next_input_byte = src->buf;
    src->pub.bytes_in_buffer = src->size;
}

static boolean mem_fill_input_buffer(j_decompress_ptr cinfo)
{
    struct mem_src *src = (struct mem_src *)cinfo->src;

    /* No more data: insert a fake EOI so the decoder can finish, as the ijg example does. */
    static const uint8_t eoi[2] = { 0xff, 0xd9 };

    src->pub.next_input_byte = eoi;
    src->pub.bytes_in_buffer = 2;
    return TRUE;
}

static void mem_skip_input_data(j_decompress_ptr cinfo, long num_bytes)
{
    struct mem_src *src = (struct mem_src *)cinfo->src;

    if (num_bytes <= 0)
        return;
    if ((size_t)num_bytes > src->pub.bytes_in_buffer) {
        src->pub.next_input_byte += src->pub.bytes_in_buffer;
        src->pub.bytes_in_buffer = 0;
        return;
    }
    src->pub.next_input_byte += num_bytes;
    src->pub.bytes_in_buffer -= (size_t)num_bytes;
}

static void mem_term_source(j_decompress_ptr cinfo)
{
    (void)cinfo;
}

static void mem_src_mgr(j_decompress_ptr cinfo, struct mem_src *src, const uint8_t *buf,
                        size_t size)
{
    src->pub.init_source = mem_init_source;
    src->pub.fill_input_buffer = mem_fill_input_buffer;
    src->pub.skip_input_data = mem_skip_input_data;
    src->pub.resync_to_restart = jpeg_resync_to_restart;
    src->pub.term_source = mem_term_source;
    src->buf = buf;
    src->size = size;
    cinfo->src = &src->pub;
}

/* ---- format conversion to RGB24 ----------------------------------------------------------------- */

#define CLAMP8(v) ((v) < 0 ? 0 : (v) > 255 ? 255 : (v))

static int16_t clamp8(int v)
{
    return (int16_t)CLAMP8(v);
}

/* Converts one frame of the job's format to packed RGB24. Returns 0 or -1 (EINVAL). */
static int to_rgb24(const struct mtkoss_jpeg_job *job, uint8_t *rgb)
{
    uint32_t w = job->width, h = job->height;
    uint32_t stride = job->mem_stride ? job->mem_stride : w;
    const uint8_t *y = job->src_luma_va;
    const uint8_t *c = job->src_chroma_va;

    if (!y)
        return -1;

    switch (job->format) {
    case JPEG_ENC_FORMAT_NV12:
    case JPEG_ENC_FORMAT_NV21: {
        int swap = job->format == JPEG_ENC_FORMAT_NV21;

        if (!c)
            return -1;
        for (uint32_t row = 0; row < h; row++) {
            const uint8_t *yrow = y + (size_t)row * stride;
            const uint8_t *crow = c + (size_t)(row / 2) * stride;
            uint8_t *out = rgb + (size_t)row * w * 3;

            for (uint32_t col = 0; col < w; col++) {
                int yy = yrow[col];
                int cb = crow[(col / 2) * 2 + (swap ? 1 : 0)] - 128;
                int cr = crow[(col / 2) * 2 + (swap ? 0 : 1)] - 128;
                int r = yy + ((91881 * cr) >> 16);
                int g = yy - ((22554 * cb + 46802 * cr) >> 16);
                int b = yy + ((116130 * cb) >> 16);

                out[col * 3 + 0] = (uint8_t)clamp8(r);
                out[col * 3 + 1] = (uint8_t)clamp8(g);
                out[col * 3 + 2] = (uint8_t)clamp8(b);
            }
        }
        return 0;
    }
    case JPEG_ENC_FORMAT_YUYV:
    case JPEG_ENC_FORMAT_YVYU: {
        int swap = job->format == JPEG_ENC_FORMAT_YVYU;

        for (uint32_t row = 0; row < h; row++) {
            const uint8_t *in = y + (size_t)row * stride;
            uint8_t *out = rgb + (size_t)row * w * 3;

            for (uint32_t col = 0; col + 1 < w; col += 2) {
                int y0 = in[col * 2 + 0];
                int u = in[col * 2 + 1] - 128;
                int y1 = in[col * 2 + 2];
                int v = in[col * 2 + 3] - 128;
                int cb = swap ? v : u;
                int cr = swap ? u : v;
                int r0 = y0 + ((91881 * cr) >> 16);
                int g0 = y0 - ((22554 * cb + 46802 * cr) >> 16);
                int b0 = y0 + ((116130 * cb) >> 16);
                int r1 = y1 + ((91881 * cr) >> 16);
                int g1 = y1 - ((22554 * cb + 46802 * cr) >> 16);
                int b1 = y1 + ((116130 * cb) >> 16);

                out[col * 3 + 0] = (uint8_t)clamp8(r0);
                out[col * 3 + 1] = (uint8_t)clamp8(g0);
                out[col * 3 + 2] = (uint8_t)clamp8(b0);
                out[(col + 1) * 3 + 0] = (uint8_t)clamp8(r1);
                out[(col + 1) * 3 + 1] = (uint8_t)clamp8(g1);
                out[(col + 1) * 3 + 2] = (uint8_t)clamp8(b1);
            }
        }
        return 0;
    }
    default:
        return -1;
    }
}

/* ---- public internal interface ------------------------------------------------------------------ */

int swjpeg_encode(const struct mtkoss_jpeg_job *job, int quality_scalar, size_t *out_len)
{
    struct jpeg_compress_struct cinfo;
    struct swjpeg_err jerr;
    struct mem_dest dest;
    uint8_t *rgb = NULL;
    int ret = -1;

    if (!job->src_luma_va || job->width == 0 || job->height == 0) {
        errno = EINVAL;
        return -1;
    }

    rgb = malloc((size_t)job->width * job->height * 3);
    if (!rgb) {
        errno = ENOMEM;
        return -1;
    }
    if (to_rgb24(job, rgb) != 0) {
        errno = EINVAL;
        goto out;
    }

    memset(&cinfo, 0, sizeof(cinfo));
    cinfo.err = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit = swjpeg_error_exit;
    if (setjmp(jerr.jump)) {
        /* libjpeg reported an error; cinfo may be partially initialised. */
        jpeg_destroy_compress(&cinfo);
        errno = EIO;
        goto out;
    }

    jpeg_create_compress(&cinfo);
    mem_dest_mgr(&cinfo, &dest, job->dst_va, job->dst_size);

    cinfo.image_width = job->width;
    cinfo.image_height = job->height;
    cinfo.input_components = 3;
    cinfo.in_color_space = JCS_RGB;

    jpeg_set_defaults(&cinfo);
    jpeg_set_quality(&cinfo, quality_scalar, TRUE /* baseline */);

    jpeg_start_compress(&cinfo, TRUE);
    while (cinfo.next_scanline < cinfo.image_height) {
        JSAMPROW row = rgb + (size_t)cinfo.next_scanline * job->width * 3;

        jpeg_write_scanlines(&cinfo, &row, 1);
    }
    jpeg_finish_compress(&cinfo);

    if (dest.overflow) {
        errno = ENOSPC;
        goto out_destroy;
    }
    *out_len = dest.used;
    ret = 0;

out_destroy:
    jpeg_destroy_compress(&cinfo);
out:
    free(rgb);
    return ret;
}

int swjpeg_decode(const uint8_t *jpg, size_t jpg_len, struct mtkoss_jpeg_image *out)
{
    struct jpeg_decompress_struct cinfo;
    struct swjpeg_err jerr;
    struct mem_src src;
    uint8_t *pixels = NULL;
    int ret = -1;

    memset(&cinfo, 0, sizeof(cinfo));
    cinfo.err = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit = swjpeg_error_exit;
    if (setjmp(jerr.jump)) {
        jpeg_destroy_decompress(&cinfo);
        free(pixels);
        errno = EIO;
        return -1;
    }

    jpeg_create_decompress(&cinfo);
    mem_src_mgr(&cinfo, &src, jpg, jpg_len);

    jpeg_read_header(&cinfo, TRUE);
    cinfo.out_color_space = JCS_RGB;
    jpeg_start_decompress(&cinfo);

    if (cinfo.output_components != 3) {
        errno = EINVAL;
        goto out_destroy;
    }

    pixels = malloc((size_t)cinfo.output_width * cinfo.output_height * 3);
    if (!pixels) {
        errno = ENOMEM;
        goto out_destroy;
    }
    while (cinfo.output_scanline < cinfo.output_height) {
        JSAMPROW row = pixels + (size_t)cinfo.output_scanline * cinfo.output_width * 3;

        jpeg_read_scanlines(&cinfo, &row, 1);
    }
    jpeg_finish_decompress(&cinfo);

    out->width = cinfo.output_width;
    out->height = cinfo.output_height;
    out->pixels = pixels;
    pixels = NULL;
    ret = 0;

out_destroy:
    jpeg_destroy_decompress(&cinfo);
    free(pixels);
    return ret;
}
