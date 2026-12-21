// SPDX-License-Identifier: Apache-2.0
/*
 * The open camera HAL: a legacy HAL1 module (camera.<platform>.so) on top of the open sensor
 * library, the pass-1 pipe, the open 3A and the open JPEG encoder.
 *
 * Why HAL1 and not a HAL3 provider: the device tree already loads the stock camera.mt6737t.so as a
 * HAL 1.0 module, and Android 11's camera provider still wraps HAL1 devices
 * (hardware/interfaces/camera/provider/2.4/default/LegacyCameraProviderImpl_2_4.cpp opens the
 * module with hw_get_module and open_legacy, and device/1.0/default/CameraDevice.cpp serves it as
 * android.hardware.camera.device@1.0). A replacement module drops into the same slot with no
 * metadata plumbing; a HAL3 device would need static metadata, request/result queues and a 3A
 * thread that this component does not have yet. NOTES.md records the trade-off.
 *
 * What it does:
 *   - one camera (the main sensor; the sub sensor is not wired into the open pipe yet);
 *   - preview: pass-1 frames converted in userspace (hal_convert.c) into the preview window,
 *     default 240x320 (the panel), YV12, with the open 3A running per frame;
 *   - still capture: one full-size frame converted to NV21 and encoded with libmtkoss_jpeg
 *     (hardware encoder when the caller can hand in physical addresses, software libjpeg
 *     otherwise), with a minimal EXIF APP1 inserted by the HAL (no location, no orientation -
 *     hal_exif.h says why), handed to the framework through the HAL1 get_memory/data callbacks;
 *   - DMA buffers from the device buffer source (ION + M4U, hal_bufsrc_ion.c, SPEC.md §14);
 *   - the ISP register program comes from a file (find_program below), produced on the phone with
 *     tools/phone-capture.sh + tools/dump2program.py; without it the pipe runs but the ISP modules
 *     are unconfigured (SPEC.md section 8).
 *
 * What it deliberately does not do: recording, auto focus, preview callbacks, and the sub
 * sensor.
 */
#define _GNU_SOURCE /* strdup, strtok_r */
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <hardware/camera.h>
#include <hardware/gralloc.h>
#include <system/camera.h>
#include <system/graphics.h>

#include <mtkoss_config.h>
#include <mtkoss_jpeg.h>

#include "hal_bufsrc.h"
#include "hal_convert.h"
#include "hal_exif.h"
#include "pipe.h"
#include "sensor.h"
#include "threea.h"

#define HAL_LOG(...) do { \
    fprintf(stderr, "camera-hal: "); \
    fprintf(stderr, __VA_ARGS__); \
    fputc('\n', stderr); \
} while (0)

/* The panel is 240x320; the sensor's mode is 640x480 (devices/ctyon-ct07/camera/camera.conf). */
#define CAM_HAL_PREVIEW_W 240u
#define CAM_HAL_PREVIEW_H 320u
#define CAM_HAL_STILL_W 640u
#define CAM_HAL_STILL_H 480u

/* AE target: mean sample value the open 3A drives the exposure towards, on the sensor's 10-bit
 * scale. A chosen constant, not a tuning value (SPEC.md section 12). */
#define CAM_HAL_AE_TARGET 512u

/* Camera orientation reported to the framework. The panel is portrait and the sensor landscape,
 * so 0 is almost certainly wrong for this phone; it is a placeholder until the owner confirms
 * what the stock HAL reports (NOTES.md). */
#define CAM_HAL_ORIENTATION 0

#define CAM_HAL_BUF_COUNT 3
#define CAM_HAL_FRAME_BYTES (CAM_HAL_STILL_W * CAM_HAL_STILL_H * 2u) /* RAW10, 2 bytes per pixel */

#define CAM_HAL_MAX_PARAMS 32

struct hal_param {
    char key[64];
    char value[128];
};

struct hal_dev {
    camera_device_t base; /* must be first */
    pthread_mutex_t lock;

    camera_notify_callback notify;
    camera_data_callback data_cb;
    camera_request_memory get_memory;
    void *user;
    int32_t msg_mask;

    preview_stream_ops_t *window;
    const gralloc_module_t *gralloc;

    uint32_t pv_w, pv_h;
    int jpeg_quality; /* 0-100 scale, mapped to a JPEG_ENC_QUALITY_* index at encode time */
    struct hal_param params[CAM_HAL_MAX_PARAMS];
    int nparams;

    struct mtkoss_config *cfg;
    uint32_t main_index, sub_index;
    int main_index_set, sub_index_set; /* given in the configuration */
    uint32_t grab_x, grab_y;

    struct cam_hal_bufsrc *bufsrc;
    struct cam_pipe_buffer bufs[CAM_HAL_BUF_COUNT];
    int bufs_allocated;
    struct cam_pipe *pipe;

    pthread_t thread;
    volatile int thread_running;
    int preview_on;
    volatile int capture_requested;

    struct cam_3a_ae ae;
    struct cam_3a_wb wb;
};

/* ---- parameters ----------------------------------------------------------------------------- */

static void param_set(struct hal_dev *d, const char *key, const char *value)
{
    for (int i = 0; i < d->nparams; i++) {
        if (strcmp(d->params[i].key, key) == 0) {
            snprintf(d->params[i].value, sizeof(d->params[i].value), "%s", value);
            return;
        }
    }
    if (d->nparams >= CAM_HAL_MAX_PARAMS)
        return;
    snprintf(d->params[d->nparams].key, sizeof(d->params[d->nparams].key), "%s", key);
    snprintf(d->params[d->nparams].value, sizeof(d->params[d->nparams].value), "%s", value);
    d->nparams++;
}

static int parse_size(const char *value, uint32_t *w, uint32_t *h)
{
    unsigned int pw, ph;

    if (sscanf(value, "%ux%u", &pw, &ph) != 2)
        return -1;
    *w = pw;
    *h = ph;
    return 0;
}

static int hal_set_parameters(struct camera_device *dev, const char *parms)
{
    struct hal_dev *d = (struct hal_dev *)dev;
    char *copy, *pair, *save = NULL;
    int ret = 0;

    if (!parms)
        return -EINVAL;
    pthread_mutex_lock(&d->lock);
    copy = strdup(parms);
    if (!copy) {
        pthread_mutex_unlock(&d->lock);
        return -ENOMEM;
    }
    for (pair = strtok_r(copy, ";", &save); pair; pair = strtok_r(NULL, ";", &save)) {
        char *eq = strchr(pair, '=');
        const char *key, *value;

        if (!eq)
            continue;
        *eq = '\0';
        key = pair;
        value = eq + 1;
        if (strcmp(key, "preview-size") == 0) {
            uint32_t w, h;

            if (parse_size(value, &w, &h) != 0 || (w & 1u) || (h & 1u) || w == 0 || h == 0 ||
                w > CAM_HAL_STILL_W || h > CAM_HAL_STILL_H) {
                ret = -EINVAL;
                break;
            }
            d->pv_w = w;
            d->pv_h = h;
        } else if (strcmp(key, "picture-size") == 0) {
            uint32_t w, h;

            /* The open pipe runs one sensor mode: the still size is the mode's size. */
            if (parse_size(value, &w, &h) != 0 || w != CAM_HAL_STILL_W || h != CAM_HAL_STILL_H) {
                ret = -EINVAL;
                break;
            }
        } else if (strcmp(key, "jpeg-quality") == 0) {
            int q = atoi(value);

            if (q < 1 || q > 100) {
                ret = -EINVAL;
                break;
            }
            d->jpeg_quality = q;
        } else if (strcmp(key, "preview-format") == 0) {
            if (strcmp(value, "yv12") != 0) {
                ret = -EINVAL;
                break;
            }
        }
        param_set(d, key, value);
    }
    free(copy);
    pthread_mutex_unlock(&d->lock);
    return ret;
}

static char *hal_get_parameters(struct camera_device *dev)
{
    struct hal_dev *d = (struct hal_dev *)dev;
    size_t cap = CAM_HAL_MAX_PARAMS * (sizeof(d->params[0].key) + sizeof(d->params[0].value) + 2);
    char *out, *p, *end;

    pthread_mutex_lock(&d->lock);
    out = malloc(cap);
    if (!out) {
        pthread_mutex_unlock(&d->lock);
        return NULL;
    }
    p = out;
    end = out + cap;
    for (int i = 0; i < d->nparams; i++)
        p += snprintf(p, (size_t)(end - p), "%s=%s;", d->params[i].key, d->params[i].value);
    pthread_mutex_unlock(&d->lock);
    return out;
}

static void hal_put_parameters(struct camera_device *dev, char *parms)
{
    (void)dev;
    free(parms);
}

/* ---- preview -------------------------------------------------------------------------------- */

/* Pixels per row of a pipe frame: image.stride is bytes per line as the DMA saw it, and RAW10
 * sits two bytes per pixel (SPEC.md §8.4). */
static uint32_t frame_stride_px(const struct cam_pipe_frame *f)
{
    return f->stride ? f->stride / 2 : f->width;
}

/* The register program file, in the order the HAL looks for it. The environment override is for
 * tests and bring-up; on the phone the owner pushes the captured program to the first path
 * (NOTES.md says exactly how). */
/* The table entry of the main sensor when the configuration does not give it: searched on the first
 * start and kept for the life of the process (the kernel's table does not change). */
static pthread_mutex_t g_find_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_found = -1; /* -1 not searched, 0 found, 1 not found */
static uint32_t g_found_index;

static uint32_t main_sensor_index(struct hal_dev *d)
{
    if (d->main_index_set)
        return d->main_index;
    pthread_mutex_lock(&g_find_lock);
    if (g_found < 0) {
        g_found = cam_sensor_find(CAMERA_SENSOR_SOCKET_MAIN, &g_found_index) == 0 ? 0 : 1;
        if (g_found == 0)
            HAL_LOG("main sensor: kernel sensor table entry %u", g_found_index);
        else
            HAL_LOG("main sensor: no table entry answered; trying entry 0");
    }
    pthread_mutex_unlock(&g_find_lock);
    return g_found == 0 ? g_found_index : 0;
}

static const char *find_program(void)
{
    static const char *paths[] = {
        "/vendor/etc/mtkoss/camera_program.txt",
        "/system/etc/mtkoss/camera_program.txt",
        "/data/misc/mtkoss/camera_program.txt",
    };
    const char *env = getenv("MTKOSS_CAMERA_PROGRAM");

    if (env && *env)
        return env;
    for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); i++)
        if (access(paths[i], R_OK) == 0)
            return paths[i];
    return NULL;
}

static int deliver_preview(struct hal_dev *d, const struct cam_pipe_frame *frame)
{
    preview_stream_ops_t *w = d->window;
    buffer_handle_t *buf = NULL; /* the window hands out a pointer to a stored handle */
    struct android_ycbcr ycbcr;
    struct cam_cnv_cfg cfg;
    int stride = 0;

    if (!w || !w->dequeue_buffer || !w->enqueue_buffer || !d->gralloc ||
        !d->gralloc->lock_ycbcr)
        return -1;
    if (w->dequeue_buffer(w, &buf, &stride) != 0 || !buf || !*buf)
        return -1;
    memset(&ycbcr, 0, sizeof(ycbcr));
    if (d->gralloc->lock_ycbcr(d->gralloc, *buf, GRALLOC_USAGE_SW_WRITE_RARELY, 0, 0,
                               (int)d->pv_w, (int)d->pv_h, &ycbcr) != 0) {
        if (w->cancel_buffer)
            w->cancel_buffer(w, buf);
        return -1;
    }
    cfg.src_w = frame->width;
    cfg.src_h = frame->height;
    cfg.src_stride_px = frame_stride_px(frame);
    cfg.wb_r = d->wb.r;
    cfg.wb_g = d->wb.g;
    cfg.wb_b = d->wb.b;
    cfg.dst_w = d->pv_w;
    cfg.dst_h = d->pv_h;
    cam_cnv_rggb_to_yuv420((const uint16_t *)frame->vaddr, &cfg,
                           ycbcr.y, (uint32_t)ycbcr.ystride,
                           ycbcr.cb, ycbcr.cr, (uint32_t)ycbcr.cstride,
                           (uint32_t)ycbcr.chroma_step);
    d->gralloc->unlock(d->gralloc, *buf);
    if (w->set_timestamp)
        w->set_timestamp(w, (int64_t)frame->timestamp_s * 1000000000ll +
                            (int64_t)frame->timestamp_us * 1000ll);
    w->enqueue_buffer(w, buf);
    return 0;
}

/* One still capture on the preview stream: full-size NV21, JPEG through libmtkoss_jpeg, a
 * minimal EXIF APP1, delivered with the HAL1 get_memory/data callbacks. Runs on the preview
 * thread. The conversion source and the JPEG destination come from the same DMA buffer source
 * as the preview ring, so the hardware encoder can be handed their MVAs; the software fallback
 * uses the CPU mappings. */
static void do_capture(struct hal_dev *d, const struct cam_pipe_frame *frame)
{
    uint32_t w = frame->width, h = frame->height;
    size_t nv21_size = (size_t)w * h * 3 / 2;
    size_t jpg_cap = (size_t)w * h * 3 + CAM_HAL_EXIF_APP1_BYTES;
    struct cam_pipe_buffer src, dst;
    int have_src = 0, have_dst = 0;
    size_t jpg_len = 0;
    struct cam_cnv_cfg cfg;
    struct mtkoss_jpeg_job job;
    camera_memory_t *mem = NULL;

    memset(&src, 0, sizeof(src));
    memset(&dst, 0, sizeof(dst));
    if (d->bufsrc->alloc(d->bufsrc, (uint32_t)nv21_size, 1, &src) != 0) {
        HAL_LOG("capture: source buffer allocation failed: %s", strerror(errno));
        goto out;
    }
    have_src = 1;
    if (d->bufsrc->alloc(d->bufsrc, (uint32_t)jpg_cap, 1, &dst) != 0) {
        HAL_LOG("capture: destination buffer allocation failed: %s", strerror(errno));
        goto out;
    }
    have_dst = 1;
    /* Clean+invalidate the destination before anything writes it: a recycled buffer can still
     * hold dirty CPU lines in the cache, and those would clobber what the hardware encoder DMAs
     * in (SPEC.md §14.2: FLUSH_BY_RANGE is dmac_flush_range, clean + invalidate). Harmless for
     * the software fallback, which writes through the CPU afterwards. */
    if (d->bufsrc->flush(d->bufsrc, &dst) != 0)
        HAL_LOG("capture: destination pre-flush failed: %s", strerror(errno));
    cfg.src_w = w;
    cfg.src_h = h;
    cfg.src_stride_px = frame_stride_px(frame);
    cfg.wb_r = d->wb.r;
    cfg.wb_g = d->wb.g;
    cfg.wb_b = d->wb.b;
    cfg.dst_w = w;
    cfg.dst_h = h;
    /* NV21: Y plane, then the interleaved VU plane; u points at the second byte of each pair. */
    if (cam_cnv_rggb_to_yuv420((const uint16_t *)frame->vaddr, &cfg,
                               (uint8_t *)src.vaddr, w,
                               (uint8_t *)src.vaddr + (size_t)w * h + 1,
                               (uint8_t *)src.vaddr + (size_t)w * h,
                               w, 2) != 0)
        goto out;
    /* The CPU just wrote the source; clean it before the hardware encoder reads it. The
     * software fallback re-reads through the CPU and sees the same data. */
    if (d->bufsrc->flush(d->bufsrc, &src) != 0)
        HAL_LOG("capture: source flush failed: %s", strerror(errno));
    memset(&job, 0, sizeof(job));
    job.width = w;
    job.height = h;
    job.format = JPEG_ENC_FORMAT_NV21;
    job.quality = (uint32_t)mtkoss_jpeg_quality_index(d->jpeg_quality);
    job.mem_stride = w;
    job.src_luma_va = (const uint8_t *)src.vaddr;
    job.src_chroma_va = (const uint8_t *)src.vaddr + (size_t)w * h;
    job.src_luma_pa = src.mva;
    job.src_chroma_pa = src.mva + (uint32_t)w * (uint32_t)h;
    job.dst_va = (uint8_t *)dst.vaddr;
    job.dst_size = jpg_cap;
    job.dst_pa = dst.mva;
    /* job.exif stays 0: what the hardware encoder would put in the header in EXIF mode is
     * unknown (components/jpeg/NOTES.md); the HAL inserts its own minimal APP1 below. */
    if (mtkoss_jpeg_encode(&job, &jpg_len) != 0) {
        HAL_LOG("capture: jpeg encode failed: %s", strerror(errno));
        goto out;
    }
    /* Clean+invalidate the destination before the CPU reads it. This is right for both encode
     * paths: hardware-written data is fetched from memory (stale lines dropped), and
     * software-written data is written back from the CPU's dirty lines and re-fetched
     * (ION_CACHE_INVALID_BY_RANGE alone would discard the software encoder's work). */
    if (d->bufsrc->flush(d->bufsrc, &dst) != 0)
        HAL_LOG("capture: destination flush failed: %s", strerror(errno));
    if (cam_hal_exif_insert((uint8_t *)dst.vaddr, jpg_len, jpg_cap, w, h, &jpg_len) != 0)
        HAL_LOG("capture: no EXIF inserted (%s); delivering the picture without it",
                strerror(errno));
    if ((d->msg_mask & CAMERA_MSG_SHUTTER) && d->notify)
        d->notify(CAMERA_MSG_SHUTTER, 0, 0, d->user);
    if ((d->msg_mask & CAMERA_MSG_COMPRESSED_IMAGE) && d->data_cb && d->get_memory) {
        mem = d->get_memory(-1, jpg_len, 1, d->user);
        if (mem && mem->data) {
            memcpy(mem->data, dst.vaddr, jpg_len);
            d->data_cb(CAMERA_MSG_COMPRESSED_IMAGE, mem, 0, NULL, d->user);
        } else {
            HAL_LOG("capture: get_memory failed, dropping the picture");
        }
    }

out:
    if (have_dst)
        d->bufsrc->release(d->bufsrc, &dst, 1);
    if (have_src)
        d->bufsrc->release(d->bufsrc, &src, 1);
}

static void *preview_thread(void *arg)
{
    struct hal_dev *d = arg;
    int sensor_fd = cam_pipe_sensor_fd(d->pipe);

    while (d->thread_running) {
        struct cam_pipe_frame frame;

        memset(&frame, 0, sizeof(frame));
        if (cam_pipe_wait_frame(d->pipe, &frame, 500) != 0)
            continue; /* timeout or error: re-check thread_running */
        /* Drop the CPU's stale copy of the ring buffer before reading what the ISP wrote; the
         * source syncs by ION handle (hal_bufsrc.h). Matched by MVA the way pipe.c matches its
         * ring. */
        for (int i = 0; i < CAM_HAL_BUF_COUNT; i++) {
            if (d->bufs[i].mva == frame.mva) {
                if (d->bufsrc->invalidate(d->bufsrc, &d->bufs[i]) != 0)
                    HAL_LOG("preview: cache invalidate failed: %s", strerror(errno));
                break;
            }
        }
        /* The open 3A, once per frame: white balance gains for the converter, exposure written
         * to the sensor through the same feature ioctls the stock path uses. */
        uint32_t stride_px = frame_stride_px(&frame);

        cam_3a_awb_gray_world((const uint16_t *)frame.vaddr, frame.width, frame.height,
                              stride_px, CAM_3A_CFA_RGGB, &d->wb);
        cam_3a_ae_mean_luma(&d->ae, (const uint16_t *)frame.vaddr, frame.width, frame.height,
                            stride_px, CAM_HAL_AE_TARGET, sensor_fd, CAMERA_SENSOR_SOCKET_MAIN);
        deliver_preview(d, &frame);
        if (d->capture_requested) {
            d->capture_requested = 0;
            do_capture(d, &frame);
        }
    }
    return NULL;
}

static int start_pipe_locked(struct hal_dev *d)
{
    struct cam_pipe_cfg cfg;
    const char *program = find_program();
    uint32_t width = CAM_HAL_STILL_W, height = CAM_HAL_STILL_H;

    if (d->cfg) {
        width = (uint32_t)mtkoss_config_int(d->cfg, "sensor_preview_width", (long)width);
        height = (uint32_t)mtkoss_config_int(d->cfg, "sensor_preview_height", (long)height);
    }
    if (d->bufsrc->alloc(d->bufsrc, (uint32_t)(width * height * 2), CAM_HAL_BUF_COUNT, d->bufs) != 0) {
        HAL_LOG("start: buffer allocation failed");
        return -1;
    }
    d->bufs_allocated = 1;
    memset(&cfg, 0, sizeof(cfg));
    cfg.socket = CAMERA_SENSOR_SOCKET_MAIN;
    cfg.drv_index[0] = (CAMERA_SENSOR_SOCKET_MAIN << 16) | main_sensor_index(d);
    /* The pipe drives the main camera only; the second slot is filled only when the configuration
     * names the sub sensor's entry, so a table with a single entry still opens. */
    cfg.drv_index[1] = d->sub_index_set ? (CAMERA_SENSOR_SOCKET_SUB << 16) | d->sub_index
                                        : CAMERA_SENSOR_SOCKET_NONE;
    cfg.width = width;
    cfg.height = height;
    cfg.grab_x = d->grab_x;
    cfg.grab_y = d->grab_y;
    cfg.bytes_per_line = width * 2;
    cfg.scenario = CAMERA_SENSOR_SCENARIO_PREVIEW;
    cfg.buffers = d->bufs;
    cfg.buffer_count = CAM_HAL_BUF_COUNT;
    cfg.tuning_path = program;
    if (program)
        HAL_LOG("start: ISP register program %s", program);
    else
        HAL_LOG("start: no ISP register program found; the pipe will run unconfigured (SPEC.md §8)");
    d->pipe = cam_pipe_open(&cfg);
    if (!d->pipe) {
        HAL_LOG("start: cam_pipe_open failed: %s", strerror(errno));
        return -1;
    }
    if (cam_3a_ae_init(&d->ae, cam_pipe_sensor_fd(d->pipe), CAMERA_SENSOR_SOCKET_MAIN) != 0) {
        HAL_LOG("start: 3A init failed");
        cam_pipe_close(d->pipe);
        d->pipe = NULL;
        return -1;
    }
    d->wb.r = d->wb.g = d->wb.b = 1.0f;
    if (cam_pipe_start(d->pipe) != 0) {
        HAL_LOG("start: cam_pipe_start failed: %s", strerror(errno));
        cam_pipe_close(d->pipe);
        d->pipe = NULL;
        return -1;
    }
    return 0;
}

static void stop_pipe_locked(struct hal_dev *d)
{
    if (d->pipe) {
        cam_pipe_stop(d->pipe);
        cam_pipe_close(d->pipe);
        d->pipe = NULL;
    }
    if (d->bufs_allocated) {
        d->bufsrc->release(d->bufsrc, d->bufs, CAM_HAL_BUF_COUNT);
        d->bufs_allocated = 0;
    }
}

static int hal_start_preview(struct camera_device *dev)
{
    struct hal_dev *d = (struct hal_dev *)dev;
    int ret = 0;

    pthread_mutex_lock(&d->lock);
    if (d->preview_on)
        goto out;
    if (!d->window) {
        ret = -EINVAL;
        goto out;
    }
    if (!d->gralloc) {
        const hw_module_t *mod = NULL;

        if (hw_get_module(GRALLOC_HARDWARE_MODULE_ID, &mod) != 0 || !mod) {
            HAL_LOG("start: no gralloc module");
            ret = -ENODEV;
            goto out;
        }
        d->gralloc = (const gralloc_module_t *)mod;
    }
    if (d->window->set_buffers_geometry &&
        d->window->set_buffers_geometry(d->window, (int)d->pv_w, (int)d->pv_h,
                                        HAL_PIXEL_FORMAT_YV12) != 0) {
        HAL_LOG("start: set_buffers_geometry failed");
        ret = -EINVAL;
        goto out;
    }
    if (d->window->set_buffer_count)
        d->window->set_buffer_count(d->window, CAM_HAL_BUF_COUNT + 1);
    if (start_pipe_locked(d) != 0) {
        stop_pipe_locked(d);
        ret = -ENODEV;
        goto out;
    }
    d->thread_running = 1;
    d->capture_requested = 0;
    if (pthread_create(&d->thread, NULL, preview_thread, d) != 0) {
        HAL_LOG("start: pthread_create failed");
        d->thread_running = 0;
        stop_pipe_locked(d);
        ret = -ENODEV;
        goto out;
    }
    d->preview_on = 1;

out:
    pthread_mutex_unlock(&d->lock);
    return ret;
}

static void hal_stop_preview(struct camera_device *dev)
{
    struct hal_dev *d = (struct hal_dev *)dev;

    pthread_mutex_lock(&d->lock);
    if (!d->preview_on) {
        pthread_mutex_unlock(&d->lock);
        return;
    }
    d->thread_running = 0;
    pthread_mutex_unlock(&d->lock);
    pthread_join(d->thread, NULL);
    pthread_mutex_lock(&d->lock);
    stop_pipe_locked(d);
    d->preview_on = 0;
    pthread_mutex_unlock(&d->lock);
}

static int hal_preview_enabled(struct camera_device *dev)
{
    struct hal_dev *d = (struct hal_dev *)dev;
    int on;

    pthread_mutex_lock(&d->lock);
    on = d->preview_on;
    pthread_mutex_unlock(&d->lock);
    return on;
}

static int hal_set_preview_window(struct camera_device *dev, preview_stream_ops_t *window)
{
    struct hal_dev *d = (struct hal_dev *)dev;

    pthread_mutex_lock(&d->lock);
    d->window = window;
    pthread_mutex_unlock(&d->lock);
    return 0;
}

/* ---- capture, and the operations this HAL does not implement --------------------------------- */

static int hal_take_picture(struct camera_device *dev)
{
    struct hal_dev *d = (struct hal_dev *)dev;
    int ret = 0;

    pthread_mutex_lock(&d->lock);
    /* Capture runs on the preview stream: the framework's flow starts preview before
     * takePicture, and the open pipe has exactly one mode. */
    if (!d->preview_on)
        ret = -EINVAL;
    else
        d->capture_requested = 1;
    pthread_mutex_unlock(&d->lock);
    return ret;
}

static int hal_cancel_picture(struct camera_device *dev)
{
    struct hal_dev *d = (struct hal_dev *)dev;

    pthread_mutex_lock(&d->lock);
    d->capture_requested = 0;
    pthread_mutex_unlock(&d->lock);
    return 0;
}

static void hal_set_callbacks(struct camera_device *dev, camera_notify_callback notify,
                              camera_data_callback data_cb,
                              camera_data_timestamp_callback data_cb_timestamp,
                              camera_request_memory get_memory, void *user)
{
    struct hal_dev *d = (struct hal_dev *)dev;

    (void)data_cb_timestamp;
    pthread_mutex_lock(&d->lock);
    d->notify = notify;
    d->data_cb = data_cb;
    d->get_memory = get_memory;
    d->user = user;
    pthread_mutex_unlock(&d->lock);
}

static void hal_enable_msg_type(struct camera_device *dev, int32_t msg_type)
{
    struct hal_dev *d = (struct hal_dev *)dev;

    pthread_mutex_lock(&d->lock);
    d->msg_mask |= msg_type;
    pthread_mutex_unlock(&d->lock);
}

static void hal_disable_msg_type(struct camera_device *dev, int32_t msg_type)
{
    struct hal_dev *d = (struct hal_dev *)dev;

    pthread_mutex_lock(&d->lock);
    d->msg_mask &= ~msg_type;
    pthread_mutex_unlock(&d->lock);
}

static int hal_msg_type_enabled(struct camera_device *dev, int32_t msg_type)
{
    struct hal_dev *d = (struct hal_dev *)dev;
    int on;

    pthread_mutex_lock(&d->lock);
    on = (d->msg_mask & msg_type) == msg_type;
    pthread_mutex_unlock(&d->lock);
    return on;
}

static int hal_store_meta_data(struct camera_device *dev, int enable)
{
    (void)dev;
    /* No metadata mode: the video path is not implemented at all this round. */
    return enable ? -EINVAL : 0;
}

static int hal_unsupported(struct camera_device *dev)
{
    (void)dev;
    return -EINVAL;
}

static void hal_noop_void(struct camera_device *dev)
{
    (void)dev;
}

static int hal_zero(struct camera_device *dev)
{
    (void)dev;
    return 0;
}

static void hal_release_recording_frame(struct camera_device *dev, const void *opaque)
{
    (void)dev;
    (void)opaque;
}

static int hal_send_command(struct camera_device *dev, int32_t cmd, int32_t arg1, int32_t arg2)
{
    (void)dev;
    (void)cmd;
    (void)arg1;
    (void)arg2;
    return 0;
}

static void hal_release(struct camera_device *dev)
{
    hal_stop_preview(dev);
}

static int hal_dump(struct camera_device *dev, int fd)
{
    (void)dev;
    (void)fd;
    return 0;
}

static int hal_close_dev(hw_device_t *dev)
{
    struct hal_dev *d = (struct hal_dev *)dev;

    hal_stop_preview(&d->base);
    if (d->cfg)
        mtkoss_config_free(d->cfg);
    if (d->bufsrc)
        d->bufsrc->destroy(d->bufsrc);
    pthread_mutex_destroy(&d->lock);
    free(d);
    return 0;
}

static camera_device_ops_t g_ops = {
    .set_preview_window = hal_set_preview_window,
    .set_callbacks = hal_set_callbacks,
    .enable_msg_type = hal_enable_msg_type,
    .disable_msg_type = hal_disable_msg_type,
    .msg_type_enabled = hal_msg_type_enabled,
    .start_preview = hal_start_preview,
    .stop_preview = hal_stop_preview,
    .preview_enabled = hal_preview_enabled,
    .store_meta_data_in_buffers = hal_store_meta_data,
    .start_recording = hal_unsupported,
    .stop_recording = hal_noop_void,
    .recording_enabled = hal_zero,
    .release_recording_frame = hal_release_recording_frame,
    .auto_focus = hal_unsupported,
    .cancel_auto_focus = hal_zero,
    .take_picture = hal_take_picture,
    .cancel_picture = hal_cancel_picture,
    .set_parameters = hal_set_parameters,
    .get_parameters = hal_get_parameters,
    .put_parameters = hal_put_parameters,
    .send_command = hal_send_command,
    .release = hal_release,
    .dump = hal_dump,
};

/* ---- the module ------------------------------------------------------------------------------ */

static int hal_open(const hw_module_t *module, const char *id, hw_device_t **device)
{
    struct hal_dev *d;

    if (!id || strcmp(id, "0") != 0 || !device)
        return -EINVAL;
    d = calloc(1, sizeof(*d));
    if (!d)
        return -ENOMEM;
    pthread_mutex_init(&d->lock, NULL);
    d->pv_w = CAM_HAL_PREVIEW_W;
    d->pv_h = CAM_HAL_PREVIEW_H;
    d->jpeg_quality = 90;
    d->grab_x = 4; /* the sensor's active window starts 4 pixels into its frame (SPEC.md §7) */
    d->grab_y = 4;
    d->bufsrc = cam_hal_bufsrc_ion();
    if (!d->bufsrc) {
        free(d);
        return -ENOMEM;
    }
    /* Per-phone values: /vendor/etc/mtkoss/camera.conf, with the platform defaults as fallback
     * (common/config). */
    d->cfg = mtkoss_config_load("camera");
    /* The sensor table entries are optional: without them the main sensor is searched for. */
    d->main_index_set = d->cfg && mtkoss_config_str(d->cfg, "main_sensor_index", NULL) != NULL;
    d->sub_index_set = d->cfg && mtkoss_config_str(d->cfg, "sub_sensor_index", NULL) != NULL;
    d->main_index = d->main_index_set ? (uint32_t)mtkoss_config_int(d->cfg, "main_sensor_index", 0) : 0;
    d->sub_index = d->sub_index_set ? (uint32_t)mtkoss_config_int(d->cfg, "sub_sensor_index", 1) : 1;
    if (d->cfg) {
        d->grab_x = (uint32_t)mtkoss_config_int(d->cfg, "grab_x", (long)d->grab_x);
        d->grab_y = (uint32_t)mtkoss_config_int(d->cfg, "grab_y", (long)d->grab_y);
    }
    param_set(d, "preview-size", "240x320");
    param_set(d, "picture-size", "640x480");
    param_set(d, "jpeg-quality", "90");
    param_set(d, "preview-format", "yv12");

    d->base.common.tag = HARDWARE_DEVICE_TAG;
    d->base.common.version = CAMERA_DEVICE_API_VERSION_1_0;
    d->base.common.module = (hw_module_t *)module;
    d->base.common.close = hal_close_dev;
    d->base.ops = &g_ops;
    d->base.priv = d;
    *device = &d->base.common;
    return 0;
}

static int hal_open_legacy(const hw_module_t *module, const char *id, uint32_t hal_version,
                           hw_device_t **device)
{
    if (hal_version != CAMERA_DEVICE_API_VERSION_1_0)
        return -EINVAL;
    return hal_open(module, id, device);
}

static int hal_get_number_of_cameras(void)
{
    return 1; /* the main sensor only; the sub sensor is not in the open pipe yet */
}

static int hal_get_camera_info(int camera_id, struct camera_info *info)
{
    if (camera_id != 0 || !info)
        return -EINVAL;
    memset(info, 0, sizeof(*info));
    info->facing = CAMERA_FACING_BACK;
    info->orientation = CAM_HAL_ORIENTATION;
    info->device_version = CAMERA_DEVICE_API_VERSION_1_0;
    info->static_camera_characteristics = NULL;
    info->resource_cost = 0;
    info->conflicting_devices = NULL;
    info->conflicting_devices_length = 0;
    return 0;
}

static int hal_set_module_callbacks(const camera_module_callbacks_t *callbacks)
{
    /* No external cameras and no flash, so the module never raises status or torch events. */
    (void)callbacks;
    return 0;
}

static hw_module_methods_t g_module_methods = {
    .open = hal_open,
};

struct camera_module HAL_MODULE_INFO_SYM = {
    .common = {
        .tag = HARDWARE_MODULE_TAG,
        .module_api_version = CAMERA_MODULE_API_VERSION_1_0,
        .hal_api_version = HARDWARE_HAL_API_VERSION,
        .id = CAMERA_HARDWARE_MODULE_ID,
        .name = "mtk-oss open camera",
        .author = "mtk-oss",
        .methods = &g_module_methods,
    },
    .get_number_of_cameras = hal_get_number_of_cameras,
    .get_camera_info = hal_get_camera_info,
    .set_callbacks = hal_set_module_callbacks,
    .get_vendor_tag_ops = NULL, /* module API 1.0: the framework may not call this */
    .open_legacy = hal_open_legacy,
};
