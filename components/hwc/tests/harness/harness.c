// SPDX-License-Identifier: Apache-2.0
/*
 * hwc_harness: drive a hwcomposer HAL through the sequence HWC2On1Adapter
 * really makes: dlopen + HMI, registerProcs, query, configs/attributes,
 * per-frame prepare/set with three display slots, power mode and vsync.
 *
 * Buffers come from the phone's own gralloc through $HWC_GRALLOC, so the
 * handles are the ones the phone hands the composer.  verify_handle() checks
 * every field read by the composer against the device's gralloc layout and
 * stops the run on a mismatch.
 *
 * usage: hwc_harness <lib.so> <scenario>
 */

#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <pthread.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <ucontext.h>

#include <hardware/gralloc.h>
#include <hardware/hardware.h>
#include <hardware/hwcomposer.h>

#include "test_abi.h"

/* HAL pixel formats (hardware/gralloc.h) plus the MTK YUV ones */
#define FMT_RGBA_8888 1
#define FMT_RGBX_8888 2
#define FMT_RGB_888 3
#define FMT_RGB_565 4
#define FMT_BGRA_8888 5
#define FMT_YCbCr_420_SP 0x11 /* NV21 */
#define FMT_YV12 0x32315659

static const char* g_libname;
static FILE* g_out;
static struct hwc_config g_cfg;
static pthread_mutex_t g_out_lock = PTHREAD_MUTEX_INITIALIZER;

#define OUT(...)                           \
    do {                                   \
        pthread_mutex_lock(&g_out_lock);   \
        fprintf(g_out, __VA_ARGS__);       \
        fputc('\n', g_out);                \
        fflush(g_out);                     \
        pthread_mutex_unlock(&g_out_lock); \
    } while (0)

/* ------------------------------------------------------------ the allocator */

static alloc_device_t* g_ad;
static gralloc_module_t* g_gm;

static int gralloc_open_module(void) {
    const char* path = getenv("HWC_GRALLOC");
    void* dl;
    hw_module_t* m;
    hw_device_t* dev = NULL;
    int err;

    if (!path || !*path) {
        OUT("# HWC_GRALLOC is not set");
        return -1;
    }
    dl = dlopen(path, RTLD_NOW);
    if (!dl) {
        OUT("# gralloc dlopen %s failed: %s", path, dlerror());
        return -1;
    }
    m = (hw_module_t*)dlsym(dl, "HMI");
    if (!m) {
        OUT("# gralloc has no HMI");
        return -1;
    }
    err = m->methods->open(m, GRALLOC_HARDWARE_GPU0, &dev);
    if (err != 0 || !dev) {
        OUT("# gralloc open(gpu0) -> %d", err);
        return -1;
    }
    g_ad = (alloc_device_t*)dev;
    g_gm = (gralloc_module_t*)m;
    OUT("# gralloc: %s id=%s author=%s", path, m->id ? m->id : "-", m->author ? m->author : "-");
    return 0;
}

struct buf {
    buffer_handle_t h;
    int w, h_px, fmt, stride;
    int ion_fd; /* read out of the handle, -1 if the field is nonsense */
    int owns;   /* allocated here, freed at the end */
};

static int32_t ph_int(buffer_handle_t h, int off) {
    return hwc_gfx_int(h, off);
}

static int bpp_of(int fmt) {
    switch (fmt) {
        case FMT_RGB_565:
            return 2;
        case FMT_RGB_888:
            return 3;
        case FMT_YCbCr_420_SP:
        case FMT_YV12:
            return 1;
        default:
            return 4;
    }
}

/*
 * Every field a composer reads, checked against the device's gralloc layout.
 * A mismatch stops the run: the harness would otherwise feed the composer a
 * handle the phone does not produce.
 */
static int verify_handle(const struct buf* b, const char* what) {
    int32_t magic = ph_int(b->h, g_cfg.gralloc.off_magic);
    int32_t version = ph_int(b->h, 0);
    int32_t num_fds = ph_int(b->h, 4);
    int32_t num_ints = ph_int(b->h, 8);
    int32_t fmt = ph_int(b->h, g_cfg.gralloc.off_format);
    int32_t stride = ph_int(b->h, g_cfg.gralloc.off_stride);
    int32_t byte_stride = ph_int(b->h, g_cfg.gralloc.off_byte_stride);
    int32_t w = ph_int(b->h, g_cfg.gralloc.off_width);
    int32_t hgt = ph_int(b->h, g_cfg.gralloc.off_height);
    int32_t vstride = ph_int(b->h, g_cfg.gralloc.off_vstride);
    int32_t size = ph_int(b->h, g_cfg.gralloc.off_size);
    int32_t fd = ph_int(b->h, g_cfg.gralloc.off_fd);
    int32_t usage = ph_int(b->h, g_cfg.gralloc.off_usage);
    int ok = 1;

    if (magic != (int32_t)g_cfg.gralloc.magic_value) ok = 0;
    if (version != g_cfg.gralloc.handle_version) ok = 0;
    if (num_fds < 1) ok = 0;
    if (num_ints != g_cfg.gralloc.handle_num_ints) ok = 0;
    if (fmt != b->fmt) ok = 0;
    if (stride != b->stride) ok = 0;
    if (w != b->w || hgt != b->h_px) ok = 0;
    if (stride > 0 && byte_stride != stride * bpp_of(b->fmt)) ok = 0;
    if (size < byte_stride * vstride) ok = 0;
    /* the descriptor must be an ion allocation, not just a number: the the tap can
     * answer ION_IOC_SHARE in the wrong branch and every handle can carry
     * fd 0, which no amount of "fd >= 0" would have caught */
    if (fd < 0 || !hwctap_is_ion_fd(fd)) ok = 0;
    OUT("  %s handle: ok=%d magic=0x%x fmt=%d %dx%d stride=%d byte_stride=%d vstride=%d "
        "size=%d usage=0x%x ionfd=%s",
        what, ok, magic, fmt, w, hgt, stride, byte_stride, vstride, size, usage,
        fd < 0 ? "none" : (hwctap_is_ion_fd(fd) ? "<ion>" : "<not-an-ion-fd>"));
    if (!ok) {
        OUT("HANDLE LAYOUT MISMATCH in %s: the harness would be feeding the composer a handle "
            "the phone does not produce",
            what);
        exit(3);
    }
    return 0;
}

static int alloc_buf(struct buf* b, int fmt, int w, int h_px, int stride_wanted) {
    buffer_handle_t bh = NULL;
    int stride = -1;
    int err;

    memset(b, 0, sizeof(*b));
    if (!g_ad) {
        OUT("# no gralloc");
        exit(3);
    }
    err = g_ad->alloc(g_ad, w, h_px, fmt, GRALLOC_USAGE_HW_COMPOSER, &bh, &stride);
    if (err != 0 || !bh) {
        OUT("# alloc fmt=%d %dx%d failed (%d)", fmt, w, h_px, err);
        exit(3);
    }
    b->h = bh;
    b->w = w;
    b->h_px = h_px;
    b->fmt = fmt;
    b->stride = stride;
    b->ion_fd = ph_int(bh, g_cfg.gralloc.off_fd);
    b->owns = 1;
    (void)stride_wanted;
    return 0;
}

static void free_buf(struct buf* b) {
    if (b->owns && b->h && g_ad) g_ad->free(g_ad, b->h);
    b->h = NULL;
    b->owns = 0;
}

/* ------------------------------------------------------------------ scenes */

struct lspec {
    int fmt;
    int w, h, stride;
    float crop[4];
    int frame[4];
    uint32_t blending;
    uint8_t plane_alpha;
    uint32_t transform;
    uint32_t flags; /* HWC_SKIP_LAYER etc. */
    int no_handle;  /* layer without a buffer, e.g. a solid colour */
    int solid;      /* HWC_BACKGROUND: handle aliases backgroundColor */
};

struct scene {
    const char* name;
    struct lspec layer[4];
    int nlayer;
    int want_fbt; /* a framebuffer target layer at all */
    int fbt_fmt;
};

#define LAYER_OPAQUE_FULL                                                                         \
    {                                                                                             \
        FMT_RGBX_8888, HWC_DEFAULT_PANEL_WIDTH, HWC_DEFAULT_PANEL_HEIGHT, 0,                        \
                {0, 0, HWC_DEFAULT_PANEL_WIDTH, HWC_DEFAULT_PANEL_HEIGHT},                          \
                {0, 0, HWC_DEFAULT_PANEL_WIDTH, HWC_DEFAULT_PANEL_HEIGHT}, HWC_BLENDING_NONE, 0xff, \
                0, 0, 0, 0                                                                        \
    }
#define LAYER_PREMULT_W(H, A)                                                               \
    {                                                                                       \
        FMT_RGBA_8888, HWC_DEFAULT_PANEL_WIDTH, (H), 0, {0, 0, HWC_DEFAULT_PANEL_WIDTH, (H)}, \
                {0, 0, HWC_DEFAULT_PANEL_WIDTH, (H)}, HWC_BLENDING_PREMULT, (A), 0, 0, 0, 0  \
    }

static const struct scene g_scenes[] = {
        /* one full-screen opaque layer over the framebuffer target: the whole
         * point of having an overlay, and the shape of a launcher screen */
        {"wallpaper", {LAYER_OPAQUE_FULL}, 1, 1, FMT_RGBX_8888},

        /* a status bar and a window on top of the wallpaper */
        {"three",
         {LAYER_OPAQUE_FULL,
          LAYER_PREMULT_W(24, 0xff),
          {FMT_RGBA_8888,
           160,
           96,
           0,
           {0, 0, 160, 96},
           {40, 112, 200, 208},
           HWC_BLENDING_PREMULT,
           0xc0,
           0,
           0,
           0,
           0}},
         3,
         1,
         FMT_RGBX_8888},

        /* 565 on top: the panel is 565 behind SPI, so this is the cheapest layer */
        {"rgb565",
         {LAYER_OPAQUE_FULL,
          {FMT_RGB_565,
           96,
           64,
           0,
           {0, 0, 96, 64},
           {8, 8, 104, 72},
           HWC_BLENDING_NONE,
           0xff,
           0,
           0,
           0,
           0}},
         2,
         1,
         FMT_RGBX_8888},

        /* a video frame: YUV, which the overlay path is not asked to handle here */
        {"video",
         {{FMT_YCbCr_420_SP,
           HWC_DEFAULT_PANEL_WIDTH,
           HWC_DEFAULT_PANEL_HEIGHT,
           0,
           {0, 0, HWC_DEFAULT_PANEL_WIDTH, HWC_DEFAULT_PANEL_HEIGHT},
           {0, 0, HWC_DEFAULT_PANEL_WIDTH, HWC_DEFAULT_PANEL_HEIGHT},
           HWC_BLENDING_NONE,
           0xff,
           0,
           0,
           0,
           0},
          {FMT_YV12,
           176,
           144,
           0,
           {0, 0, 176, 144},
           {32, 88, 208, 232},
           HWC_BLENDING_NONE,
           0xff,
           0,
           0,
           0,
           0}},
         2,
         1,
         FMT_RGBX_8888},

        /* rotated: an overlay cannot take it */
        {"transform",
         {LAYER_OPAQUE_FULL,
          {FMT_RGBA_8888,
           100,
           100,
           0,
           {0, 0, 100, 100},
           {0, 0, 100, 100},
           HWC_BLENDING_PREMULT,
           0xff,
           HAL_TRANSFORM_ROT_90,
           0,
           0,
           0}},
         2,
         1,
         FMT_RGBX_8888},

        /* crop smaller than the display frame: scaling, which the OVL cannot do */
        {"scaled",
         {LAYER_OPAQUE_FULL,
          {FMT_RGBA_8888,
           64,
           64,
           0,
           {0, 0, 64, 64},
           {0, 0, 128, 128},
           HWC_BLENDING_PREMULT,
           0xff,
           0,
           0,
           0,
           0}},
         2,
         1,
         FMT_RGBX_8888},

        /* a fractional source crop: as of HWC 1.3 the shim sends floats */
        {"fractional",
         {LAYER_OPAQUE_FULL,
          {FMT_RGBA_8888,
           100,
           100,
           0,
           {0.5f, 0.5f, 99.5f, 99.5f},
           {10, 10, 109, 109},
           HWC_BLENDING_PREMULT,
           0xff,
           0,
           0,
           0,
           0}},
         2,
         1,
         FMT_RGBX_8888},

        /* a frame that leaves the panel on the right and the bottom */
        {"offscreen",
         {LAYER_OPAQUE_FULL,
          {FMT_RGBA_8888,
           100,
           100,
           0,
           {0, 0, 100, 100},
           {200, 280, 300, 380},
           HWC_BLENDING_PREMULT,
           0xff,
           0,
           0,
           0,
           0}},
         2,
         1,
         FMT_RGBX_8888},

        /* five layers: more than the four overlay inputs the driver reports */
        {"overflow",
         {LAYER_OPAQUE_FULL,
          LAYER_PREMULT_W(24, 0xff),
          {FMT_RGBA_8888,
           80,
           40,
           0,
           {0, 0, 80, 40},
           {10, 40, 90, 80},
           HWC_BLENDING_PREMULT,
           0xff,
           0,
           0,
           0,
           0},
          {FMT_RGBA_8888,
           80,
           40,
           0,
           {0, 0, 80, 40},
           {20, 60, 100, 100},
           HWC_BLENDING_PREMULT,
           0xff,
           0,
           0,
           0,
           0}},
         4,
         1,
         FMT_RGBX_8888},

        /* a solid-colour layer: HWC2 SolidColor, which the shim turns into
         * HWC_FRAMEBUFFER + HWC_SKIP_LAYER with no handle at all */
        {"solid",
         {LAYER_OPAQUE_FULL,
          {0,
           0,
           0,
           0,
           {0, 0, 0, 0},
           {0, 0, HWC_DEFAULT_PANEL_WIDTH, 24},
           HWC_BLENDING_NONE,
           0xff,
           0,
           HWC_SKIP_LAYER,
           1,
           1}},
         2,
         1,
         FMT_RGBX_8888},

        /* a layer with no handle and no skip flag: the HWC must not use it */
        {"nullhandle",
         {LAYER_OPAQUE_FULL,
          {0, 0, 0, 0, {0, 0, 0, 0}, {0, 0, 100, 100}, HWC_BLENDING_NONE, 0xff, 0, 0, 1, 0}},
         2,
         1,
         FMT_RGBX_8888},

        /* HWC_SKIP_LAYER with a perfectly good buffer */
        {"skip",
         {LAYER_OPAQUE_FULL,
          {FMT_RGBA_8888,
           100,
           100,
           0,
           {0, 0, 100, 100},
           {0, 0, 100, 100},
           HWC_BLENDING_PREMULT,
           0xff,
           0,
           HWC_SKIP_LAYER,
           0,
           0}},
         2,
         1,
         FMT_RGBX_8888},

        /* the alpha matrix: every blending mode, with and without plane alpha */
        {"alpha",
         {LAYER_OPAQUE_FULL,
          {FMT_RGBA_8888,
           40,
           40,
           0,
           {0, 0, 40, 40},
           {0, 0, 40, 40},
           HWC_BLENDING_NONE,
           0xff,
           0,
           0,
           0,
           0},
          {FMT_RGBA_8888,
           40,
           40,
           0,
           {0, 0, 40, 40},
           {40, 0, 80, 40},
           HWC_BLENDING_PREMULT,
           0xff,
           0,
           0,
           0,
           0},
          {FMT_RGBA_8888,
           40,
           40,
           0,
           {0, 0, 40, 40},
           {80, 0, 120, 40},
           HWC_BLENDING_COVERAGE,
           0x80,
           0,
           0,
           0,
           0}},
         4,
         1,
         FMT_RGBA_8888},

        /* the shape of a probe: known numbers in every handle field */
        {"layout",
         {{FMT_RGBX_8888,
           HWC_DEFAULT_PANEL_WIDTH,
           HWC_DEFAULT_PANEL_HEIGHT,
           0,
           {0, 0, HWC_DEFAULT_PANEL_WIDTH, HWC_DEFAULT_PANEL_HEIGHT},
           {0, 0, HWC_DEFAULT_PANEL_WIDTH, HWC_DEFAULT_PANEL_HEIGHT},
           HWC_BLENDING_NONE,
           0xff,
           0,
           0,
           0,
           0},
          {FMT_RGBA_8888,
           128,
           96,
           0,
           {4, 6, 124, 90},
           {4, 6, 124, 90},
           HWC_BLENDING_PREMULT,
           0x80,
           0,
           0,
           0,
           0}},
         2,
         1,
         FMT_RGBX_8888},
};

static const struct scene* scene_by_name(const char* n) {
    unsigned i;

    for (i = 0; i < sizeof(g_scenes) / sizeof(g_scenes[0]); i++)
        if (!strcmp(g_scenes[i].name, n)) return &g_scenes[i];
    return NULL;
}

/* ------------------------------------------------------------------ driver */

struct frame {
    const struct scene* scene;
    struct buf layer[4];
    struct buf fbt; /* the client target, if one is rendered */
    int own_fbt;
    struct buf out; /* contents->outbuf */
    int own_out;
    int acquire_fd[4]; /* what we handed over, to check it gets closed */
    int acquire_id[4]; /* the tap's identity for it: descriptor numbers
                        * get reused, so the number alone cannot say
                        * whether a fence was closed */
    int fbt_acquire_fd;
    int fbt_acquire_id;
    hwc_layer_1_t layers[5];
    hwc_display_contents_1_t* contents;
    hwc_display_contents_1_t* displays[HWC_NUM_DISPLAY_TYPES];
};

static hwc_composer_device_1_t* g_dev;
static const hwc_procs_t* g_procs;
static int g_vsync_cb, g_invalidate_cb, g_hotplug_cb;
static int64_t g_last_vsync_ts;
static int g_vsync_monotonic_ok = 1;

static void procs_invalidate(const hwc_procs_t* procs) {
    (void)procs;
    g_invalidate_cb++;
    OUT("CB invalidate");
}

static void procs_vsync(const hwc_procs_t* procs, int disp, int64_t ts) {
    struct timespec now;
    int64_t mono;

    (void)procs;
    g_vsync_cb++;
    clock_gettime(CLOCK_MONOTONIC, &now);
    mono = (int64_t)now.tv_sec * 1000000000LL + now.tv_nsec;
    /* SurfaceFlinger's vsync timestamp is CLOCK_MONOTONIC nanoseconds; a
     * wrapped or realtime value would put the timestamp far outside the
     * window between boot and now */
    if (ts <= 0 || ts > mono + 1000000000LL || ts < mono - 5000000000LL) g_vsync_monotonic_ok = 0;
    g_last_vsync_ts = ts;
    OUT("CB vsync disp=%d ts=%s", disp, g_vsync_monotonic_ok ? "monotonic" : "NOT-MONOTONIC");
}

static void procs_hotplug(const hwc_procs_t* procs, int disp, int connected) {
    (void)procs;
    g_hotplug_cb++;
    OUT("CB hotplug disp=%d connected=%d", disp, connected);
}

static const hwc_procs_t g_our_procs = {procs_invalidate, procs_vsync, procs_hotplug};

/* one acquire fence from the tap's sw_sync model, signalled unless asked not to */
static int make_fence(const char* name, int signalled) {
    int fd = open("/dev/sw_sync", O_RDWR);
    struct sw_sync_create_fence_data d;
    uint32_t inc = 1;

    if (fd < 0) return -1;
    memset(&d, 0, sizeof(d));
    snprintf(d.name, sizeof(d.name), "%s", name);
    if (ioctl(fd, SW_SYNC_IOC_CREATE_FENCE, &d) != 0) {
        close(fd);
        return -1;
    }
    if (signalled) ioctl(d.fence, SW_SYNC_IOC_INC, &inc);
    close(fd);
    return d.fence;
}

static void build_frame(struct frame* f, const struct scene* s) {
    int i;

    memset(f, 0, sizeof(*f));
    f->scene = s;
    f->contents = (hwc_display_contents_1_t*)calloc(
            1, sizeof(hwc_display_contents_1_t) + (s->nlayer + 1) * sizeof(hwc_layer_1_t));
    f->contents->flags = HWC_GEOMETRY_CHANGED;
    f->contents->retireFenceFd = -1;
    f->contents->outbuf = NULL;
    f->contents->outbufAcquireFenceFd = -1;
    f->contents->numHwLayers = (size_t)(s->nlayer + (s->want_fbt ? 1 : 0));

    for (i = 0; i < s->nlayer; i++) {
        const struct lspec* l = &s->layer[i];
        hwc_layer_1_t* ly = &f->contents->hwLayers[i];

        memset(ly, 0, sizeof(*ly));
        ly->compositionType = HWC_FRAMEBUFFER;
        ly->hints = 0;
        ly->flags = l->flags;
        ly->transform = l->transform;
        ly->blending = l->blending;
        /* the shim writes floats (HWC 1.3+) */
        ly->sourceCropf.left = l->crop[0];
        ly->sourceCropf.top = l->crop[1];
        ly->sourceCropf.right = l->crop[2];
        ly->sourceCropf.bottom = l->crop[3];
        ly->displayFrame.left = l->frame[0];
        ly->displayFrame.top = l->frame[1];
        ly->displayFrame.right = l->frame[2];
        ly->displayFrame.bottom = l->frame[3];
        ly->planeAlpha = l->plane_alpha;
        ly->acquireFenceFd = -1;
        ly->releaseFenceFd = -1;
        if (!l->no_handle) {
            char tag[32];

            alloc_buf(&f->layer[i], l->fmt, l->w, l->h, 0);
            ly->handle = f->layer[i].h;
            snprintf(tag, sizeof(tag), "layer%d", i);
            verify_handle(&f->layer[i], tag);
            f->acquire_fd[i] = make_fence(tag, 1);
            f->acquire_id[i] = hwctap_fence_id(f->acquire_fd[i]);
            ly->acquireFenceFd = f->acquire_fd[i];
        } else if (l->solid) {
            /* HWC_BACKGROUND shares storage with handle */
            ly->backgroundColor.r = 0;
            ly->backgroundColor.g = 0;
            ly->backgroundColor.b = 0;
            ly->backgroundColor.a = 0;
            f->acquire_fd[i] = -1;
        } else {
            f->acquire_fd[i] = -1;
        }
    }

    /* the framebuffer target: always last, always present, handle set by set() */
    if (s->want_fbt) {
        hwc_layer_1_t* ly = &f->contents->hwLayers[s->nlayer];

        memset(ly, 0, sizeof(*ly));
        ly->compositionType = HWC_FRAMEBUFFER_TARGET;
        ly->hints = 0;
        ly->flags = 0;
        ly->handle = NULL; /* prepareFramebufferTarget: no buffer yet */
        ly->transform = 0;
        ly->blending = HWC_BLENDING_PREMULT; /* 1881 */
        ly->sourceCropf.left = 0;
        ly->sourceCropf.top = 0;
        ly->sourceCropf.right = ((float)HWC_DEFAULT_PANEL_WIDTH);
        ly->sourceCropf.bottom = ((float)HWC_DEFAULT_PANEL_HEIGHT);
        ly->displayFrame.left = 0;
        ly->displayFrame.top = 0;
        ly->displayFrame.right = HWC_DEFAULT_PANEL_WIDTH;
        ly->displayFrame.bottom = HWC_DEFAULT_PANEL_HEIGHT;
        ly->planeAlpha = 255;
        ly->acquireFenceFd = -1;
        ly->releaseFenceFd = -1;
    }
}

/* free everything; the HAL no longer owns any of it after set() */
static void free_frame(struct frame* f) {
    int i;

    for (i = 0; i < f->scene->nlayer; i++) free_buf(&f->layer[i]);
    if (f->own_fbt) free_buf(&f->fbt);
    if (f->own_out) free_buf(&f->out);
    free(f->contents);
    memset(f, 0, sizeof(*f));
}

static const char* ctype_name(int t) {
    switch (t) {
        case HWC_FRAMEBUFFER:
            return "FB";
        case HWC_OVERLAY:
            return "OVL";
        case HWC_BACKGROUND:
            return "BG";
        case HWC_FRAMEBUFFER_TARGET:
            return "FBT";
        case HWC_SIDEBAND:
            return "SIDEBAND";
        case HWC_CURSOR_OVERLAY:
            return "CURSOR";
        default:
            return "?";
    }
}

static const char* hal_fmt_name(int f) {
    switch (f) {
        case 1:
            return "RGBA8888";
        case 2:
            return "RGBX8888";
        case 3:
            return "RGB888";
        case 4:
            return "RGB565";
        case 5:
            return "BGRA8888";
        case 0x11:
            return "YUV420SP";
        case 0x32315659:
            return "YV12";
        default:
            return "?";
    }
}

static const char* blend_name(int32_t b) {
    switch (b) {
        case HWC_BLENDING_NONE:
            return "none";
        case HWC_BLENDING_PREMULT:
            return "premult";
        case HWC_BLENDING_COVERAGE:
            return "coverage";
        default:
            return "?";
    }
}

static float fround(float v) {
    return (float)(int)(v < 0 ? v - 0.5f : v + 0.5f);
}

/*
 * The numbers the driver must receive for a layer the HAL put in an overlay
 * input, taken from the buffer the stock gralloc allocated - not from anything
 * the composer said.  findings.py pairs each of these lines with the cfg[]
 * record the kernel got.
 */
static void report_expected(const hwc_display_contents_1_t* c) {
    size_t i;

    for (i = 0; i < c->numHwLayers; i++) {
        const hwc_layer_1_t* l = &c->hwLayers[i];

        if (l->compositionType != HWC_OVERLAY || !l->handle) continue;
        OUT("  expect-overlay fmt=%s pitch=%d src_xy=%d,%d src_wh=%d,%d tgt_xy=%d,%d "
            "tgt_wh=%d,%d",
            hal_fmt_name(ph_int(l->handle, g_cfg.gralloc.off_format)),
            ph_int(l->handle, g_cfg.gralloc.off_stride), (int)l->sourceCropf.left,
            (int)l->sourceCropf.top, (int)(l->sourceCropf.right - l->sourceCropf.left),
            (int)(l->sourceCropf.bottom - l->sourceCropf.top), l->displayFrame.left,
            l->displayFrame.top, l->displayFrame.right - l->displayFrame.left,
            l->displayFrame.bottom - l->displayFrame.top);
    }
}

static void report_contents(const char* when, const hwc_display_contents_1_t* c) {
    size_t i;
    char tag[64];

    OUT("%s numHwLayers=%zu retireFence=%s outbuf=%s outbufAcq=%d", when, c->numHwLayers,
        hwctap_fence_tag(c->retireFenceFd, tag, sizeof(tag)) ? tag : "-",
        c->outbuf ? "set" : "null", c->outbufAcquireFenceFd);
    for (i = 0; i < c->numHwLayers; i++) {
        const hwc_layer_1_t* l = &c->hwLayers[i];

        OUT("  layer%zu %s hints=0x%x flags=0x%x blend=%s alpha=%u xform=%d handle=%s "
            "cropf=%.2f,%.2f,%.2f,%.2f frame=%d,%d,%d,%d acq=%d rel=%s",
            i, ctype_name((int)l->compositionType), l->hints, l->flags,
            blend_name((int32_t)l->blending), l->planeAlpha, l->transform,
            l->handle ? "set" : "null", l->sourceCropf.left, l->sourceCropf.top,
            l->sourceCropf.right, l->sourceCropf.bottom, l->displayFrame.left, l->displayFrame.top,
            l->displayFrame.right, l->displayFrame.bottom, l->acquireFenceFd,
            hwctap_fence_tag(l->releaseFenceFd, tag, sizeof(tag)) ? tag : "-");
    }
    (void)fround;
}

/* what the shim does after prepare: render a client target only if needed */
static void hand_over_client_target(struct frame* f) {
    hwc_layer_1_t* fbt;
    int need = 0;
    size_t i;

    if (!f->scene->want_fbt) return;
    fbt = &f->contents->hwLayers[f->scene->nlayer];
    for (i = 0; i + 1 < f->contents->numHwLayers; i++)
        if (f->contents->hwLayers[i].compositionType == HWC_FRAMEBUFFER) need = 1;
    if (!need) {
        /* every layer went to the device: SurfaceFlinger allocates no client
         * target and the shim passes a null handle (Display::set, 1296) */
        fbt->handle = NULL;
        fbt->acquireFenceFd = -1;
        f->contents->outbuf = NULL;
        OUT("  client target: not needed (no HWC_FRAMEBUFFER layer)");
        return;
    }
    alloc_buf(&f->fbt, f->scene->fbt_fmt, HWC_DEFAULT_PANEL_WIDTH, HWC_DEFAULT_PANEL_HEIGHT, 0);
    f->own_fbt = 1;
    verify_handle(&f->fbt, "client target");
    fbt->handle = f->fbt.h;
    f->fbt_acquire_fd = make_fence("ctarget", 1);
    f->fbt_acquire_id = hwctap_fence_id(f->fbt_acquire_fd);
    fbt->acquireFenceFd = f->fbt_acquire_fd;
    f->contents->outbuf = f->fbt.h;
    f->contents->outbufAcquireFenceFd = -1;
    OUT("  client target: allocated fmt=%d", f->scene->fbt_fmt);
}

/*
 * Did the HAL close the fences we handed it?  Asked by identity, not by
 * descriptor number: closing a fence frees the number, and the very next open()
 * in the same frame can take it, so "fcntl(fd) failed" is the only honest test
 * and it needs the identity (tests/tap/tap.c, hwctap_fence_id).
 */
static void check_handed_fences(struct frame* f) {
    size_t i;
    int leaked = 0;

    for (i = 0; i < (size_t)f->scene->nlayer; i++) {
        if (f->acquire_id[i] > 0 && hwctap_fence_is_open(f->acquire_id[i])) {
            OUT("  layer%zu acquire fence NOT closed by the HAL", i);
            leaked = 1;
        }
    }
    if (f->fbt_acquire_id > 0 && hwctap_fence_is_open(f->fbt_acquire_id)) {
        OUT("  client target acquire fence NOT closed by the HAL");
        leaked = 1;
    }
    OUT("  acquire fences closed by the HAL: %s", leaked ? "NO" : "yes");
}

/*
 * SurfaceFlinger takes the fences the HAL returns and closes them once the
 * frame is on screen; the harness has to do the same, or it leaks three or four
 * descriptors per frame and the runs that matter (1000 frames) fill the tap's
 * tables and then the composer's ioctls start failing for the harness's reason.
 * The tags are in the "after set" line above this, so nothing is lost.
 */
static void close_returned_fences(hwc_display_contents_1_t* c, int keep_retire) {
    size_t i;

    for (i = 0; i < c->numHwLayers; i++) {
        if (c->hwLayers[i].releaseFenceFd >= 0) {
            close(c->hwLayers[i].releaseFenceFd);
            c->hwLayers[i].releaseFenceFd = -1;
        }
    }
    if (!keep_retire && c->retireFenceFd >= 0) {
        close(c->retireFenceFd);
        c->retireFenceFd = -1;
    }
    if (c->outbufAcquireFenceFd >= 0) {
        close(c->outbufAcquireFenceFd);
        c->outbufAcquireFenceFd = -1;
    }
}

static int do_frame_ex(const struct scene* s, const char* id, int* retire_out) {
    struct frame f;
    int err;

    build_frame(&f, s);
    f.displays[HWC_DISPLAY_PRIMARY] = f.contents;
    f.displays[HWC_DISPLAY_EXTERNAL] = NULL;
    if (HWC_NUM_DISPLAY_TYPES > 2) f.displays[HWC_DISPLAY_VIRTUAL] = NULL;
    OUT("== frame %s scene=%s", id, s->name);
    err = g_dev->prepare(g_dev, HWC_NUM_DISPLAY_TYPES, f.displays);
    OUT("prepare -> %d", err);
    report_contents("after prepare", f.contents);
    if (err == 0) {
        hand_over_client_target(&f);
        err = g_dev->set(g_dev, HWC_NUM_DISPLAY_TYPES, f.displays);
        OUT("set -> %d", err);
        report_contents("after set", f.contents);
        report_expected(f.contents);
        check_handed_fences(&f);
        if (retire_out) *retire_out = f.contents->retireFenceFd;
        close_returned_fences(f.contents, retire_out != NULL);
    }
    free_frame(&f);
    return err;
}

static int do_frame(const struct scene* s, const char* id) {
    return do_frame_ex(s, id, NULL);
}

static int fd_count(void) {
    DIR* d = opendir("/proc/self/fd");
    struct dirent* e;
    int n = 0;

    if (!d) return -1;
    while ((e = readdir(d)) != NULL)
        if (e->d_name[0] != '.') n++;
    closedir(d);
    return n;
}

static void report_fds(const char* when) {
    int created, unsignalled, signalled, closed;

    hwctap_fence_stats(&created, &unsignalled, &signalled, &closed);
    OUT("fds %s: open=%d fences created=%d closed=%d open-signalled=%d open-unsignalled=%d", when,
        fd_count(), created, closed, signalled, unsignalled);
}

static void do_query(void) {
    static const struct {
        int what;
        const char* name;
    } q[] = {
            {HWC_DISPLAY_TYPES_SUPPORTED, "TYPES_SUPPORTED"},
            {HWC_BACKGROUND_LAYER_SUPPORTED, "BACKGROUND_LAYER_SUPPORTED"},
            {HWC_DISPLAY_WIDTH, "WIDTH"},
            {HWC_DISPLAY_HEIGHT, "HEIGHT"},
            {HWC_DISPLAY_VSYNC_PERIOD, "VSYNC_PERIOD"},
            {HWC_DISPLAY_COLOR_TRANSFORM, "COLOR_TRANSFORM"},
            {HWC_DISPLAY_DPI_X, "DPI_X"},
    };
    unsigned i;

    for (i = 0; i < sizeof(q) / sizeof(q[0]); i++) {
        int v = -12345;
        int err = g_dev->query(g_dev, q[i].what, &v);

        OUT("query %s -> err=%d value=%d", q[i].name, err, v);
    }
}

static void do_config(void) {
    static const uint32_t with_color[] = {HWC_DISPLAY_VSYNC_PERIOD, HWC_DISPLAY_WIDTH,
                                          HWC_DISPLAY_HEIGHT,       HWC_DISPLAY_DPI_X,
                                          HWC_DISPLAY_DPI_Y,        HWC_DISPLAY_COLOR_TRANSFORM,
                                          HWC_DISPLAY_NO_ATTRIBUTE};
    static const uint32_t without_color[] = {HWC_DISPLAY_VSYNC_PERIOD, HWC_DISPLAY_WIDTH,
                                             HWC_DISPLAY_HEIGHT,       HWC_DISPLAY_DPI_X,
                                             HWC_DISPLAY_DPI_Y,        HWC_DISPLAY_NO_ATTRIBUTE};
    uint32_t configs[8];
    size_t n = 8, i;

    memset(configs, 0, sizeof(configs));
    OUT("getDisplayConfigs -> err=%d n=%zu", g_dev->getDisplayConfigs(g_dev, 0, configs, &n), n);
    for (i = 0; i < n && i < 8; i++) {
        int32_t vals[7];
        int err;

        memset(vals, 0, sizeof(vals));
        err = g_dev->getDisplayAttributes(g_dev, 0, configs[i], with_color, vals);
        OUT("getDisplayAttributes cfg=%u (with colour) err=%d", configs[i], err);
        if (err != 0) {
            memset(vals, 0, sizeof(vals));
            err = g_dev->getDisplayAttributes(g_dev, 0, configs[i], without_color, vals);
            OUT("getDisplayAttributes cfg=%u (without colour) err=%d", configs[i], err);
        }
        OUT("  width=%d height=%d vsync=%d dpix=%d dpiy=%d colortransform=%d", vals[1], vals[2],
            vals[0], vals[3], vals[4], err == 0 ? vals[5] : -1);
    }
    if (g_dev->getActiveConfig) OUT("getActiveConfig -> %d", g_dev->getActiveConfig(g_dev, 0));
}

static void do_dump(void) {
    char buf[4096];

    if (!g_dev->dump) return;
    memset(buf, 0, sizeof(buf));
    g_dev->dump(g_dev, buf, (int)sizeof(buf) - 1);
    pthread_mutex_lock(&g_out_lock);
    fprintf(g_out, "dump:\n");
    fputs(buf, g_out);
    fputc('\n', g_out);
    fflush(g_out);
    pthread_mutex_unlock(&g_out_lock);
}

/* A HAL that faults should say where. */
static void fault_handler(int sig, siginfo_t* si, void* ctx) {
    ucontext_t* uc = (ucontext_t*)ctx;
    Dl_info info;

    memset(&info, 0, sizeof(info));
    dladdr((void*)(uintptr_t)uc->uc_mcontext.arm_pc, &info);
    OUT("FAULT sig=%d addr=%p pc=0x%08lx lr=0x%08lx in=%s+0x%lx", sig, si->si_addr,
        (unsigned long)uc->uc_mcontext.arm_pc, (unsigned long)uc->uc_mcontext.arm_lr,
        info.dli_fname ? info.dli_fname : "?",
        (unsigned long)((uintptr_t)uc->uc_mcontext.arm_pc - (uintptr_t)info.dli_fbase));
    fflush(g_out);
    signal(sig, SIG_DFL);
    raise(sig);
}

static pthread_t g_main_thread;
static unsigned g_watchdog_s;

static void* watchdog_thread(void* arg) {
    (void)arg;
    sleep(g_watchdog_s ? g_watchdog_s : 5);
    pthread_kill(g_main_thread, SIGALRM);
    return NULL;
}

static void print_frame(const char* what, uintptr_t pc) {
    Dl_info info;

    memset(&info, 0, sizeof(info));
    dladdr((void*)pc, &info);
    OUT("  %s %s+0x%lx", what, info.dli_fname ? info.dli_fname : "?",
        info.dli_fbase ? (unsigned long)(pc - (uintptr_t)info.dli_fbase) : (unsigned long)pc);
}

static void alarm_handler(int sig, siginfo_t* si, void* ctx) {
    ucontext_t* uc = (ucontext_t*)ctx;
    uintptr_t fp = (uintptr_t)uc->uc_mcontext.arm_fp;
    int i;

    (void)si;
    OUT("STUCK sig=%d", sig);
    print_frame("pc", (uintptr_t)uc->uc_mcontext.arm_pc);
    print_frame("lr", (uintptr_t)uc->uc_mcontext.arm_lr);
    /* the frame pointer chain, as far as it is sane */
    for (i = 0; i < 20 && fp > 0x1000; i++) {
        uintptr_t* frame = (uintptr_t*)fp;
        uintptr_t next = frame[0];
        uintptr_t ret = frame[1];

        if (ret < 0x1000 || next <= fp) break;
        print_frame("call", ret);
        fp = next;
    }
    fflush(g_out);
    _exit(3);
}

/* -------------------------------------------------------------------- main */

static int open_device(const char* id) {
    void* dl;
    hw_module_t* module;
    hw_device_t* device = NULL;
    int err;
    static const char *yes = "y", *no = "n";

    dl = dlopen(g_libname, RTLD_NOW);
    if (!dl) {
        OUT("dlopen failed: %s", dlerror());
        return -1;
    }
    module = (hw_module_t*)dlsym(dl, "HMI");
    if (!module) {
        OUT("no HMI symbol");
        return -1;
    }
    OUT("module tag=0x%08x api=%u.%u id=%s name=%s author=%s", module->tag,
        module->module_api_version >> 8, module->module_api_version & 0xff,
        module->id ? module->id : "-", module->name ? module->name : "-",
        module->author ? module->author : "-");
    if (!module->methods || !module->methods->open) {
        OUT("module has no methods->open");
        return -1;
    }
    err = module->methods->open(module, id, &device);
    OUT("open -> %d", err);
    if (err != 0 || !device) return -1;
    OUT("device tag=0x%08x version=0x%08x device_api=%u.%u", device->tag, device->version,
        (device->version >> 8) & 0xff, device->version & 0xff);
    g_dev = (hwc_composer_device_1_t*)device;
    OUT("procs prepare=%s set=%s eventControl=%s blank=%s setPowerMode=%s query=%s "
        "registerProcs=%s dump=%s getDisplayConfigs=%s getDisplayAttributes=%s "
        "getActiveConfig=%s setActiveConfig=%s setCursorPositionAsync=%s",
        g_dev->prepare ? yes : no, g_dev->set ? yes : no, g_dev->eventControl ? yes : no,
        g_dev->blank ? yes : no, g_dev->setPowerMode ? yes : no, g_dev->query ? yes : no,
        g_dev->registerProcs ? yes : no, g_dev->dump ? yes : no,
        g_dev->getDisplayConfigs ? yes : no, g_dev->getDisplayAttributes ? yes : no,
        g_dev->getActiveConfig ? yes : no, g_dev->setActiveConfig ? yes : no,
        g_dev->setCursorPositionAsync ? yes : no);
    return 0;
}

/*
 * Voluntary context switches of every thread of this process.  A thread that
 * usleep()s in a loop shows up here; one that waits on a condition variable
 * does not.  Used by the "vsyncidle" scenario to see whether the composer
 * polls when SurfaceFlinger has turned vsync off.  /proc/self/status is only
 * the leader thread, so the per-thread files are summed.
 */
static long ctxt_one(const char* path) {
    FILE* f = fopen(path, "r");
    char line[256];
    long n = 0;

    if (!f) return 0;
    while (fgets(line, sizeof(line), f))
        if (!strncmp(line, "voluntary_ctxt_switches:", 24)) {
            n = atol(line + 24);
            break;
        }
    fclose(f);
    return n;
}

static long ctxt_switches(void) {
    DIR* d = opendir("/proc/self/task");
    struct dirent* e;
    long total = 0;

    if (!d) return ctxt_one("/proc/self/status");
    while ((e = readdir(d)) != NULL) {
        char path[128];

        if (e->d_name[0] == '.') continue;
        snprintf(path, sizeof(path), "/proc/self/task/%s/status", e->d_name);
        total += ctxt_one(path);
    }
    closedir(d);
    return total;
}

static int run_scenario(const char* scenario) {
    if (!strcmp(scenario, "basic")) {
        do_query();
        do_config();
        do_frame(scene_by_name("wallpaper"), "1");
        do_frame(scene_by_name("wallpaper"), "2");
        do_frame(scene_by_name("three"), "3");
        do_frame(scene_by_name("three"), "4");
    } else if (!strcmp(scenario, "blank")) {
        do_frame(scene_by_name("wallpaper"), "1");
        OUT("setPowerMode OFF -> %d", g_dev->setPowerMode(g_dev, 0, HWC_POWER_MODE_OFF));
        OUT("setPowerMode OFF again -> %d", g_dev->setPowerMode(g_dev, 0, HWC_POWER_MODE_OFF));
        OUT("setPowerMode NORMAL -> %d", g_dev->setPowerMode(g_dev, 0, HWC_POWER_MODE_NORMAL));
        do_frame(scene_by_name("wallpaper"), "2");
    } else if (!strcmp(scenario, "vsync")) {
        OUT("eventControl VSYNC 1 -> %d", g_dev->eventControl(g_dev, 0, HWC_EVENT_VSYNC, 1));
        usleep(150000);
        OUT("eventControl VSYNC 0 -> %d", g_dev->eventControl(g_dev, 0, HWC_EVENT_VSYNC, 0));
        usleep(60000);
        do_frame(scene_by_name("wallpaper"), "1");
    } else if (!strcmp(scenario, "power")) {
        OUT("setPowerMode OFF -> %d", g_dev->setPowerMode(g_dev, 0, HWC_POWER_MODE_OFF));
        OUT("setPowerMode NORMAL -> %d", g_dev->setPowerMode(g_dev, 0, HWC_POWER_MODE_NORMAL));
        do_frame(scene_by_name("wallpaper"), "1");
    } else if (!strcmp(scenario, "dump")) {
        do_frame(scene_by_name("three"), "1");
        do_dump();
    } else if (!strcmp(scenario, "reduce")) {
        /* three layers, then one: the OVL keeps scanning out the two the
         * second frame does not mention unless they are disabled */
        do_frame(scene_by_name("three"), "1");
        do_frame(scene_by_name("wallpaper"), "2");
    } else if (!strcmp(scenario, "blankflight")) {
        /* SurfaceFlinger blanks and unblanks while frames are in flight */
        OUT("eventControl VSYNC 1 -> %d", g_dev->eventControl(g_dev, 0, HWC_EVENT_VSYNC, 1));
        do_frame(scene_by_name("three"), "1");
        OUT("setPowerMode OFF -> %d", g_dev->setPowerMode(g_dev, 0, HWC_POWER_MODE_OFF));
        OUT("setPowerMode DOZE -> %d", g_dev->setPowerMode(g_dev, 0, HWC_POWER_MODE_DOZE));
        OUT("setPowerMode NORMAL -> %d", g_dev->setPowerMode(g_dev, 0, HWC_POWER_MODE_NORMAL));
        do_frame(scene_by_name("three"), "2");
        OUT("eventControl VSYNC 0 -> %d", g_dev->eventControl(g_dev, 0, HWC_EVENT_VSYNC, 0));
    } else if (!strcmp(scenario, "frames1000")) {
        int i;

        for (i = 0; i < 1000; i++) {
            do_frame(scene_by_name("three"), i % 2 ? "a" : "b");
            if (i == 99 || i == 499) report_fds(i == 99 ? "after 100 frames" : "after 500 frames");
        }
        report_fds("after 1000 frames");
    } else if (!strcmp(scenario, "config")) {
        /* whose answers come from the tap's environment: scenario "config" is
         * run with HWC_TAP_PHYS=34x46 to check the DPI unit */
        do_query();
        do_config();
    } else if (!strcmp(scenario, "nopresent")) {
        /* one frame with the tap failing GET_PRESENT_FENCE
         * (HWC_TAP_FAIL=GET_PRESENT_FENCE): the trigger must carry -1 then */
        do_frame(scene_by_name("wallpaper"), "1");
    } else if (!strcmp(scenario, "preparenull")) {
        /* one frame with the tap declining to prepare layer 0
         * (HWC_TAP_PREPARE_NULL=0): index 0 means the kernel will disable the
         * layer, so the composer must not program it */
        do_frame(scene_by_name("wallpaper"), "1");
    } else if (!strcmp(scenario, "offframe")) {
        /*
         * A frame that arrives while the panel is off.  On the phone the
         * trigger is dropped (primary_display.c:6209-6211) and nothing is
         * released, so the frame is not displayed: the HWC must not hand
         * SurfaceFlinger release fences for it, or the buffers stay owned for
         * ever.  Then a frame after the unblank, which must be displayed.
         */
        OUT("setPowerMode OFF -> %d", g_dev->setPowerMode(g_dev, 0, HWC_POWER_MODE_OFF));
        do_frame(scene_by_name("three"), "off");
        OUT("setPowerMode NORMAL -> %d", g_dev->setPowerMode(g_dev, 0, HWC_POWER_MODE_NORMAL));
        do_frame(scene_by_name("three"), "on");
    } else if (!strcmp(scenario, "vsyncidle")) {
        /* vsync on for a while, then off: with vsync off the composer must
         * sleep, not poll the driver's wait.  The counter is the process's
         * voluntary context switches, which is what a usleep() loop in another
         * thread shows up as. */
        long before;
        int calls_before;

        OUT("eventControl VSYNC 1 -> %d", g_dev->eventControl(g_dev, 0, HWC_EVENT_VSYNC, 1));
        usleep(120000);
        calls_before = g_vsync_cb;
        OUT("eventControl VSYNC 0 -> %d", g_dev->eventControl(g_dev, 0, HWC_EVENT_VSYNC, 0));
        before = ctxt_switches();
        usleep(300000);
        OUT("vsync-idle: context switches in 300 ms with vsync off = %ld (from %ld to %ld), "
            "callbacks after the disable = %d",
            ctxt_switches() - before, before, ctxt_switches(), g_vsync_cb - calls_before);
    } else if (!strcmp(scenario, "closewait")) {
        /* close() while the vsync thread is inside WAIT_FOR_VSYNC: run with
         * HWC_TAP_SLOWWAIT to hold the wait open past the composer's join */
        OUT("eventControl VSYNC 1 -> %d", g_dev->eventControl(g_dev, 0, HWC_EVENT_VSYNC, 1));
        usleep(60000);
        do_frame(scene_by_name("wallpaper"), "1");
    } else if (!strncmp(scenario, "stall", 5)) {
        /* "stall" and "stall-nomode" (the same loop with the tap refusing
         * DISP_IOCTL_SET_SESSION_MODE, see tests/run.sh) */
        /*
         * SurfaceFlinger's frame loop, as far as fences are concerned.  Before
         * composing a frame it checks the previous frame's present (retire)
         * fence with a zero timeout (previousFramePending(),
         * SurfaceFlinger.cpp:1826-1836); if that fence has not signalled the
         * frame is counted as missed and not composed at all
         * (":1954-1959").  Frames keep arriving, so a fence that never signals
         * stops the display for ever - which is what happened on the phone.
         *
         * Each round is one panel frame: a vertical sync (the point at which
         * the kernel releases the present fence, primary_display.c:4790-4822),
         * then the decision, then the frame.  The middle of the run powers the
         * panel off and on: frames while it is off hand out no fences at all,
         * so nothing is pending afterwards and the first frame after the
         * unblank must present.
         */
        int i, presented = 0, missed = 0, prev = -1;
        const int frames = 8;

        for (i = 0; i < frames; i++) {
            int retire = -1;

            if (i == 4) {
                OUT("setPowerMode OFF -> %d", g_dev->setPowerMode(g_dev, 0, HWC_POWER_MODE_OFF));
            } else if (i == 5) {
                OUT("setPowerMode NORMAL -> %d", g_dev->setPowerMode(g_dev, 0, HWC_POWER_MODE_NORMAL));
            }
            hwctap_vsync_tick();
            if (prev >= 0 && !hwctap_fence_signalled(prev)) {
                /*
                 * Not composed, and the pending fence is *kept*: SurfaceFlinger
                 * holds the last present fence it was given and checks that same
                 * one again next vsync (mPreviousPresentFences,
                 * SurfaceFlinger.cpp:1818-1836), so a fence that never signals
                 * stops every later frame too - the phone's frozen panel.
                 */
                OUT("  sf: frame %d not composed: the previous retire fence has not "
                    "signalled", i);
                missed++;
                continue;
            }
            if (prev >= 0) {
                close(prev);
                prev = -1;
            }
            do_frame_ex(scene_by_name(i % 2 ? "three" : "wallpaper"), i % 2 ? "a" : "b", &retire);
            prev = retire;
            presented++;
        }
        if (prev >= 0) close(prev);
        OUT("present_loop: frames=%d presented=%d missed=%d", frames, presented, missed);
    } else if (!strcmp(scenario, "maxlayer")) {
        /* four layers with the driver reporting three: with HWC_TAP_MAXLAYER=3
         * the DAL assert layer holds the fourth input, so this frame cannot go
         * to the overlay at all and must fall back to the GPU.  Run it again
         * without the variable and the same frame is all overlay (scenario
         * "overflow"): the two together tell a composer that reads max_layer
         * from a composer that uses a constant. */
        do_frame(scene_by_name("overflow"), "1");
    } else {
        const struct scene* s = scene_by_name(scenario);

        if (!s) {
            OUT("unknown scenario %s", scenario);
            return 2;
        }
        do_frame(s, "1");
        do_frame(s, "2");
    }
    return 0;
}

int main(int argc, char** argv) {
    const char* scenario;
    int err;

    if (argc < 3) {
        fprintf(stderr, "usage: %s <lib.so> <scenario>\n", argv[0]);
        return 2;
    }
    g_libname = argv[1];
    scenario = argv[2];
    g_out = stdout;
    hwc_config_load(&g_cfg);
    setvbuf(stdout, NULL, _IOLBF, 0);
    g_main_thread = pthread_self();
    g_watchdog_s = getenv("HWC_WATCHDOG") ? (unsigned)atoi(getenv("HWC_WATCHDOG")) : 0;
    if (g_watchdog_s) pthread_create(&(pthread_t){0}, NULL, watchdog_thread, NULL);
    {
        struct sigaction sa;

        memset(&sa, 0, sizeof(sa));
        sa.sa_sigaction = fault_handler;
        sa.sa_flags = SA_SIGINFO;
        sigaction(SIGSEGV, &sa, NULL);
        sa.sa_sigaction = alarm_handler;
        sigaction(SIGALRM, &sa, NULL);
        sigemptyset(&sa.sa_mask);
        sigaction(SIGBUS, &sa, NULL);
        sigaction(SIGABRT, &sa, NULL);
    }

    OUT("# harness: %s", g_libname);
    report_fds("before open");
    if (open_device(HWC_HARDWARE_COMPOSER) != 0) {
        /* a composer that fails to open must have left nothing behind */
        report_fds("after the failed open");
        OUT("# end");
        return 1;
    }
    if (gralloc_open_module() != 0) return 3;

    /* the shim registers its procs in its constructor, before any other call */
    if (g_dev->registerProcs) {
        g_dev->registerProcs(g_dev, &g_our_procs);
        g_procs = &g_our_procs;
        OUT("registerProcs done");
    }

    /* the baseline for the descriptor check: everything the harness itself
     * opened (linker, gralloc) is already open, so growth from here on is the
     * composer's */
    report_fds("after setup");
    err = run_scenario(scenario);

    /* Reported even when the scenario failed: a frame the HAL refused must
     * still leave no fence unsignalled and no descriptor open, and that is
     * measured here rather than at the point of failure. */
    OUT("callbacks invalidate=%d vsync=%d hotplug=%d vsync-timestamp=%s", g_invalidate_cb,
        g_vsync_cb, g_hotplug_cb, g_vsync_monotonic_ok ? "monotonic" : "NOT-MONOTONIC");
    report_fds("at close");
    OUT("close -> %d", ((hw_device_t*)g_dev)->close((hw_device_t*)g_dev));
    report_fds("after close");
    OUT("# end");
    return err;
}
