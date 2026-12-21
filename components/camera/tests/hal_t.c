// SPDX-License-Identifier: Apache-2.0
/*
 * Driver for the open camera HAL: loads camera.<platform>.so like the camera service does
 * (dlopen + HAL_MODULE_INFO_SYM), and drives it through the public HAL1 interface with a fake
 * preview window, a fake gralloc (hal_stub.c, preloaded) and fake callbacks.
 *
 *   hal_t <module.so> info      module facts and open error paths
 *   hal_t <module.so> params    parameter set/get round trips, including the refused ones
 *   hal_t <module.so> preview   start preview, collect frames, stop; prints what the window got
 *   hal_t <module.so> picture   preview + take_picture; prints the JPEG and its decoded pixels
 *
 * The emulated kernel (libcamemu.so, also preloaded) supplies the sensor and the ISP; with
 * EMU_FRAME_FILL set it writes a fixed RGGB pattern into every frame, which makes the expected
 * output hand-computable: the gray-world gains are 2.0/1.0/2.0 and every converted pixel is the
 * same grey (see tests/expected/hal_*.out).
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <hardware/camera.h>
#include <system/camera.h>
#include <system/graphics.h>

#include <mtkoss_jpeg.h>

#include "hal_fake.h"

#define WIN_BUFS 4

static struct {
    preview_stream_ops_t ops;
    int configured;
    int w, h, format;
    struct hal_fake_buf bufs[WIN_BUFS];
    int next;
    int dequeued, enqueued, cancelled;
} g_win;

static struct {
    int shutter_msgs;
    int focus_msgs;
    int data_msgs;
    uint8_t *jpeg;
    size_t jpeg_len;
    int get_memory_calls;
    volatile int done;
} g_cb;

/* ---- the fake preview window ----------------------------------------------------------------- */

static int win_set_buffers_geometry(preview_stream_ops_t *w, int width, int height, int format)
{
    (void)w;
    g_win.w = width;
    g_win.h = height;
    g_win.format = format;
    /* A stride with padding, so the converter's row handling is exercised: 16 bytes past the
     * aligned width. The chroma stride follows the open gralloc's YV12 rule. */
    for (int i = 0; i < WIN_BUFS; i++) {
        struct hal_fake_buf *fb = &g_win.bufs[i];
        uint32_t ystride = (uint32_t)((width + 15) & ~15) + 16;
        uint32_t cstride = ((ystride / 2) + 15) & ~15;
        uint32_t ysize = (uint32_t)height * ystride;
        uint32_t total = ysize + 2 * ((uint32_t)height / 2) * cstride;

        free(fb->base);
        memset(fb, 0, sizeof(*fb));
        fb->base = malloc(total);
        if (!fb->base)
            return -ENOMEM;
        fb->magic = HAL_FAKE_MAGIC;
        fb->width = (uint32_t)width;
        fb->height = (uint32_t)height;
        fb->ystride = ystride;
        fb->cstride = cstride;
        fb->base_size = total;
    }
    g_win.configured = 1;
    return 0;
}

static int win_dequeue_buffer(preview_stream_ops_t *w, buffer_handle_t **buffer, int *stride)
{
    struct hal_fake_buf *fb;

    (void)w;
    if (!g_win.configured)
        return -EINVAL;
    fb = &g_win.bufs[g_win.next % WIN_BUFS];
    g_win.next++;
    memset(fb->base, 0xaa, fb->base_size); /* padding marker: the converter must not touch it */
    fb->handle = (buffer_handle_t)fb;
    *buffer = &fb->handle;
    *stride = (int)fb->ystride;
    g_win.dequeued++;
    return 0;
}

static int win_enqueue_buffer(preview_stream_ops_t *w, buffer_handle_t *buffer)
{
    (void)w;
    (void)buffer;
    g_win.enqueued++;
    return 0;
}

static int win_cancel_buffer(preview_stream_ops_t *w, buffer_handle_t *buffer)
{
    (void)w;
    (void)buffer;
    g_win.cancelled++;
    return 0;
}

static int win_set_buffer_count(preview_stream_ops_t *w, int count)
{
    (void)w;
    (void)count;
    return 0;
}

static int win_set_timestamp(preview_stream_ops_t *w, int64_t ts)
{
    (void)w;
    (void)ts;
    return 0;
}

static void win_init(void)
{
    memset(&g_win, 0, sizeof(g_win));
    g_win.ops.set_buffers_geometry = win_set_buffers_geometry;
    g_win.ops.dequeue_buffer = win_dequeue_buffer;
    g_win.ops.enqueue_buffer = win_enqueue_buffer;
    g_win.ops.cancel_buffer = win_cancel_buffer;
    g_win.ops.set_buffer_count = win_set_buffer_count;
    g_win.ops.set_timestamp = win_set_timestamp;
}

/* ---- the fake callbacks ---------------------------------------------------------------------- */

static void cb_notify(int32_t msg_type, int32_t ext1, int32_t ext2, void *user)
{
    (void)ext1;
    (void)ext2;
    (void)user;
    if (msg_type & CAMERA_MSG_SHUTTER)
        g_cb.shutter_msgs++;
    if (msg_type & CAMERA_MSG_FOCUS)
        g_cb.focus_msgs++;
}

static void cb_data(int32_t msg_type, const camera_memory_t *data, unsigned int index,
                    camera_frame_metadata_t *metadata, void *user)
{
    (void)index;
    (void)metadata;
    (void)user;
    if (!(msg_type & CAMERA_MSG_COMPRESSED_IMAGE) || !data || !data->data)
        return;
    g_cb.data_msgs++;
    free(g_cb.jpeg);
    g_cb.jpeg = malloc(data->size);
    if (g_cb.jpeg) {
        memcpy(g_cb.jpeg, data->data, data->size);
        g_cb.jpeg_len = data->size;
    }
    g_cb.done = 1;
}

static void cb_release(camera_memory_t *mem)
{
    if (mem) {
        free(mem->data);
        free(mem);
    }
}

static camera_memory_t *cb_get_memory(int fd, size_t buf_size, unsigned int num_bufs, void *user)
{
    camera_memory_t *mem;

    (void)fd;
    (void)user;
    g_cb.get_memory_calls++;
    mem = calloc(1, sizeof(*mem));
    if (!mem)
        return NULL;
    mem->data = calloc(num_bufs, buf_size);
    if (!mem->data) {
        free(mem);
        return NULL;
    }
    mem->size = buf_size * num_bufs;
    mem->release = cb_release;
    return mem;
}

/* ---- helpers ---------------------------------------------------------------------------------- */

static camera_module_t *load_module(const char *path, void **handle)
{
    void *h = dlopen(path, RTLD_NOW);
    camera_module_t *mod;

    if (!h) {
        printf("dlopen ret=-1 error=%s\n", dlerror());
        return NULL;
    }
    mod = (camera_module_t *)dlsym(h, HAL_MODULE_INFO_SYM_AS_STR);
    if (!mod) {
        printf("dlsym ret=-1\n");
        dlclose(h);
        return NULL;
    }
    *handle = h;
    return mod;
}

static camera_device_t *open_dev(camera_module_t *mod)
{
    hw_device_t *dev = NULL;
    int ret = mod->common.methods->open(&mod->common, "0", &dev);

    printf("open ret=%d\n", ret);
    if (ret != 0 || !dev)
        return NULL;
    return (camera_device_t *)dev;
}

/* Waits until *flag reaches target (frames are slow under qemu: the converter runs in software
 * on an emulated CPU), up to timeout_ms. */
static void wait_until(volatile int *flag, int target, int timeout_ms)
{
    int waited = 0;

    while (*flag < target && waited < timeout_ms) {
        usleep(10000);
        waited += 10;
    }
}

/* ---- scenarios -------------------------------------------------------------------------------- */

static int scenario_info(camera_module_t *mod)
{
    struct camera_info ci;
    hw_device_t *dev = NULL;
    int ret;

    printf("cameras=%d\n", mod->get_number_of_cameras());
    ret = mod->get_camera_info(0, &ci);
    printf("info0 ret=%d facing=%d orient=%d version=0x%x\n", ret, ci.facing, ci.orientation,
           ci.device_version);
    ret = mod->get_camera_info(1, &ci);
    printf("info1 ret=%d\n", ret);
    ret = mod->open_legacy(&mod->common, "0", 0x300u, &dev);
    printf("openlegacy3 ret=%d\n", ret);
    ret = mod->common.methods->open(&mod->common, "1", &dev);
    printf("open1 ret=%d\n", ret);
    dev = NULL;
    ret = mod->common.methods->open(&mod->common, "0", &dev);
    printf("open0 ret=%d\n", ret);
    if (ret == 0 && dev) {
        printf("devversion=0x%x\n", dev->version);
        dev->close(dev);
        printf("closed=1\n");
    }
    return 0;
}

static int scenario_params(camera_module_t *mod)
{
    camera_device_t *cd = open_dev(mod);
    char *p;
    int ret;

    if (!cd)
        return 1;
    p = cd->ops->get_parameters(cd);
    printf("defaults=%s\n", p ? p : "(null)");
    cd->ops->put_parameters(cd, p);
    ret = cd->ops->set_parameters(cd, "preview-size=160x120;jpeg-quality=80;foo=bar;");
    printf("set1 ret=%d\n", ret);
    p = cd->ops->get_parameters(cd);
    printf("after=%s\n", p ? p : "(null)");
    cd->ops->put_parameters(cd, p);
    ret = cd->ops->set_parameters(cd, "preview-size=241x320;");
    printf("odd ret=%d\n", ret);
    ret = cd->ops->set_parameters(cd, "picture-size=320x240;");
    printf("picsize ret=%d\n", ret);
    ret = cd->ops->set_parameters(cd, "preview-format=nv21;");
    printf("fmt ret=%d\n", ret);
    ret = cd->ops->set_parameters(cd, "jpeg-quality=0;");
    printf("quality ret=%d\n", ret);
    cd->common.close(&cd->common);
    printf("closed=1\n");
    return 0;
}

/* Checks one delivered buffer: every active pixel must be the expected grey, and the padding
 * must still carry the 0xaa marker (the converter must not write past the active region). */
static int check_buf(struct hal_fake_buf *fb, int expect, const char *what)
{
    int bad = 0, pad_bad = 0;

    for (uint32_t y = 0; y < fb->height; y++) {
        for (uint32_t x = 0; x < fb->width; x++) {
            if (fb->base[(size_t)y * fb->ystride + x] != expect)
                bad++;
        }
        for (uint32_t x = fb->width; x < fb->ystride; x++) {
            if (fb->base[(size_t)y * fb->ystride + x] != 0xaa)
                pad_bad++;
        }
    }
    for (uint32_t y = 0; y < fb->height / 2; y++) {
        uint8_t *vrow = fb->base + (size_t)fb->height * fb->ystride + (size_t)y * fb->cstride;
        uint8_t *urow = vrow + (size_t)(fb->height / 2) * fb->cstride;

        for (uint32_t x = 0; x < fb->width / 2; x++) {
            if (vrow[x] != expect || urow[x] != expect)
                bad++;
        }
    }
    printf("%s bad=%d pad_bad=%d\n", what, bad, pad_bad);
    return bad == 0 && pad_bad == 0 ? 0 : 1;
}

static int scenario_preview(camera_module_t *mod)
{
    camera_device_t *cd = open_dev(mod);
    int ret, rc = 0;

    if (!cd)
        return 1;
    win_init();
    cd->ops->set_callbacks(cd, cb_notify, cb_data, NULL, cb_get_memory, NULL);
    cd->ops->set_preview_window(cd, &g_win.ops);
    ret = cd->ops->start_preview(cd);
    printf("start ret=%d\n", ret);
    if (ret != 0) {
        cd->common.close(&cd->common);
        return 1;
    }
    wait_until(&g_win.enqueued, 3, 60000);
    printf("frames_ok=%d\n", g_win.enqueued >= 3 ? 1 : 0);
    printf("geometry=%dx%d fmt=0x%x\n", g_win.w, g_win.h, g_win.format);
    cd->ops->stop_preview(cd);
    printf("stopped=1 enqueued=%d cancelled=%d\n", g_win.enqueued >= 3 ? 1 : 0, g_win.cancelled);
    if (g_win.enqueued > 0)
        rc |= check_buf(&g_win.bufs[0], 128, "yuv");
    cd->ops->release(cd);
    cd->common.close(&cd->common);
    printf("closed=1\n");
    return rc;
}

/* ---- an independent EXIF check ---------------------------------------------------------------- */
/* Parses the delivered JPEG's EXIF APP1 the way a decoder would - big-endian segment lengths,
 * little-endian TIFF - and reports the pixel dimensions it finds. This is deliberately a second
 * implementation: it cross-checks the HAL's inserter (src/hal_exif.c) instead of sharing its
 * code. Prints "exif=1 px=<w> py=<h>" or "exif=0". */
static uint16_t exif_u16le(const uint8_t *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

static uint32_t exif_u32le(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void check_exif(const uint8_t *jpg, size_t len)
{
    size_t off = 2; /* skip SOI */

    while (off + 4 <= len && jpg[off] == 0xff) {
        uint8_t m = jpg[off + 1];
        size_t seglen;
        const uint8_t *tiff, *ifd;
        uint16_t count, i;
        uint32_t exif_ifd = 0, px = 0, py = 0;

        if (m == 0xda || m == 0xd8 || m == 0x01 || (m >= 0xd0 && m <= 0xd7))
            break;
        seglen = ((size_t)jpg[off + 2] << 8) | jpg[off + 3];
        if (seglen < 2 || off + 2 + seglen > len)
            break;
        if (m != 0xe1 || seglen < 8 || memcmp(jpg + off + 4, "Exif\0\0", 6) != 0) {
            off += 2 + seglen;
            continue;
        }
        tiff = jpg + off + 10;
        if (seglen < 8 + 8 || tiff[0] != 'I' || tiff[1] != 'I' || exif_u16le(tiff + 2) != 0x2a)
            break;
        ifd = tiff + exif_u32le(tiff + 4);
        count = exif_u16le(ifd);
        for (i = 0; i < count; i++) {
            const uint8_t *e = ifd + 2 + i * 12;

            if (exif_u16le(e) == 0x8769)
                exif_ifd = exif_u32le(e + 8);
        }
        if (!exif_ifd)
            break;
        ifd = tiff + exif_ifd;
        count = exif_u16le(ifd);
        for (i = 0; i < count; i++) {
            const uint8_t *e = ifd + 2 + i * 12;
            uint16_t tag = exif_u16le(e);

            if (tag == 0xa002)
                px = exif_u32le(e + 8);
            else if (tag == 0xa003)
                py = exif_u32le(e + 8);
        }
        printf("exif=1 px=%u py=%u\n", px, py);
        return;
    }
    printf("exif=0\n");
}

static int scenario_picture(camera_module_t *mod)
{
    camera_device_t *cd = open_dev(mod);
    int ret, rc = 0;
    struct mtkoss_jpeg_image img;

    if (!cd)
        return 1;
    win_init();
    memset(&g_cb, 0, sizeof(g_cb));
    cd->ops->set_callbacks(cd, cb_notify, cb_data, NULL, cb_get_memory, NULL);
    cd->ops->enable_msg_type(cd, CAMERA_MSG_COMPRESSED_IMAGE | CAMERA_MSG_SHUTTER);
    cd->ops->set_preview_window(cd, &g_win.ops);
    ret = cd->ops->start_preview(cd);
    printf("start ret=%d\n", ret);
    if (ret != 0) {
        cd->common.close(&cd->common);
        return 1;
    }
    wait_until(&g_win.enqueued, 1, 60000);
    ret = cd->ops->take_picture(cd);
    printf("take ret=%d\n", ret);
    wait_until(&g_cb.done, 1, 60000);
    cd->ops->stop_preview(cd);
    printf("pic_ok=%d shutter=%d data=%d getmem=%d\n", g_cb.done, g_cb.shutter_msgs,
           g_cb.data_msgs, g_cb.get_memory_calls);
    if (g_cb.jpeg && g_cb.jpeg_len > 4) {
        printf("jpeg_size=%zu soi=0x%02x%02x eoi=0x%02x%02x\n", g_cb.jpeg_len,
               g_cb.jpeg[0], g_cb.jpeg[1], g_cb.jpeg[g_cb.jpeg_len - 2],
               g_cb.jpeg[g_cb.jpeg_len - 1]);
        check_exif(g_cb.jpeg, g_cb.jpeg_len);
        memset(&img, 0, sizeof(img));
        if (mtkoss_jpeg_decode(g_cb.jpeg, g_cb.jpeg_len, &img) == 0 && img.pixels) {
            int rmin = 255, rmax = 0, gmin = 255, gmax = 0, bmin = 255, bmax = 0;

            for (uint32_t i = 0; i < img.width * img.height; i++) {
                int r = img.pixels[i * 3], g = img.pixels[i * 3 + 1], b = img.pixels[i * 3 + 2];

                if (r < rmin) rmin = r; if (r > rmax) rmax = r;
                if (g < gmin) gmin = g; if (g > gmax) gmax = g;
                if (b < bmin) bmin = b; if (b > bmax) bmax = b;
            }
            printf("decoded=%ux%u r=%d..%d g=%d..%d b=%d..%d\n", img.width, img.height,
                   rmin, rmax, gmin, gmax, bmin, bmax);
            free(img.pixels);
        } else {
            printf("decoded=failed\n");
            rc = 1;
        }
    } else {
        printf("jpeg=none\n");
        rc = 1;
    }
    cd->ops->release(cd);
    cd->common.close(&cd->common);
    printf("closed=1\n");
    free(g_cb.jpeg);
    return rc;
}

int main(int argc, char **argv)
{
    void *handle = NULL;
    camera_module_t *mod;
    int rc;

    setbuf(stdout, NULL);
    if (argc != 3) {
        printf("usage: hal_t <module.so> <info|params|preview|picture>\n");
        return 2;
    }
    mod = load_module(argv[1], &handle);
    if (!mod)
        return 1;
    if (strcmp(argv[2], "info") == 0)
        rc = scenario_info(mod);
    else if (strcmp(argv[2], "params") == 0)
        rc = scenario_params(mod);
    else if (strcmp(argv[2], "preview") == 0)
        rc = scenario_preview(mod);
    else if (strcmp(argv[2], "picture") == 0)
        rc = scenario_picture(mod);
    else {
        printf("unknown scenario %s\n", argv[2]);
        rc = 2;
    }
    dlclose(handle);
    return rc;
}
