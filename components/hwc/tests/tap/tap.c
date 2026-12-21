// SPDX-License-Identifier: Apache-2.0
/*
 * LD_PRELOAD shim that turns the process into the phone's display kernel for
 * the composer tests: /dev/mtk_disp_mgr, /dev/ion, /dev/sw_sync, /dev/binder,
 * /dev/graphics/fb0, properties and the gralloc_extra_* entry points.  Every
 * ioctl is logged in a normalised form so the stock blob and the replacement
 * can be compared, and every answer that models the driver instead of reading
 * it is tagged "model:".
 *
 * Log file: $HWC_TAP_LOG (default hwc.tap.log), truncated at start.
 */

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>

#include "test_abi.h"

/* The test world's panel, chip and gralloc values come from hwc.conf through
 * the same run-time configuration the component reads. */
static struct hwc_config g_tap_cfg;
static int g_tap_cfg_loaded;

static const struct hwc_config* tap_cfg(void) {
    if (!g_tap_cfg_loaded) {
        hwc_config_load(&g_tap_cfg);
        g_tap_cfg_loaded = 1;
    }
    return &g_tap_cfg;
}

/* ---------------------------------------------------------------- logging */

static FILE* g_log;
static pthread_mutex_t g_log_lock = PTHREAD_MUTEX_INITIALIZER;

static void tap_log_open(void) {
    const char* p = getenv("HWC_TAP_LOG");

    if (g_log) return;
    if (!p) p = "hwc.tap.log";
    g_log = fopen(p, "w");
    if (!g_log) return;
    setvbuf(g_log, NULL, _IOLBF, 0);
    fprintf(g_log, "# hwctap log\n");
}

#define LOG(...)                           \
    do {                                   \
        pthread_mutex_lock(&g_log_lock);   \
        tap_log_open();                    \
        if (g_log) {                       \
            fprintf(g_log, __VA_ARGS__);   \
            fflush(g_log);                 \
        }                                  \
        pthread_mutex_unlock(&g_log_lock); \
    } while (0)

/* -------------------------------------------------------------- fd registry */

enum dev_kind {
    DEV_NONE = 0,
    DEV_DISP_MGR,
    DEV_ION,
    DEV_SYNC,
    DEV_CMDQ,
    DEV_BINDER,
    DEV_FB,
    DEV_M4U,
    DEV_GED
};

struct tap_fd {
    int fd;
    int kind;
    char path[64];
};

static struct tap_fd g_fds[64];

static void tap_fd_add(int fd, int kind, const char* path) {
    unsigned i;

    if (fd < 0) return;
    for (i = 0; i < sizeof(g_fds) / sizeof(g_fds[0]); i++) {
        if (g_fds[i].kind == DEV_NONE) {
            g_fds[i].fd = fd;
            g_fds[i].kind = kind;
            snprintf(g_fds[i].path, sizeof(g_fds[i].path), "%s", path);
            return;
        }
    }
}

static int tap_fd_kind(int fd, const char** path) {
    unsigned i;

    for (i = 0; i < sizeof(g_fds) / sizeof(g_fds[0]); i++) {
        if (g_fds[i].kind != DEV_NONE && g_fds[i].fd == fd) {
            if (path) *path = g_fds[i].path;
            return g_fds[i].kind;
        }
    }
    if (path) *path = "?";
    return DEV_NONE;
}

static void tap_fd_del(int fd) {
    unsigned i;

    for (i = 0; i < sizeof(g_fds) / sizeof(g_fds[0]); i++)
        if (g_fds[i].kind != DEV_NONE && g_fds[i].fd == fd) g_fds[i].kind = DEV_NONE;
}

static int tmp_fd(size_t len) {
    const char* dir = getenv("HWC_TAP_TMP");
    char path[96];
    int fd;

    if (!dir) dir = "/tmp";
    snprintf(path, sizeof(path), "%s/hwctap.XXXXXX", dir);
    fd = mkstemp(path);
    if (fd < 0) return -1;
    unlink(path);
    if (len && ftruncate(fd, (off_t)len) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

/* ---------------------------------------------------------------- ion model */

/* One ion buffer.  It owns every descriptor that refers to it: the one
 * ION_IOC_ALLOC created, and each dup that MAP/SHARE handed out.  The handle
 * the gralloc stores is the *duplicate*, not the allocator's own descriptor
 * (ion.c: ion_share_dma_buf_fd() -> get_unused_fd_flags() + fd_install()), so
 * anything that identifies an ion buffer by comparing it against one saved fd
 * fails on a real handle. */
struct ion_alloc {
    int handle;
    int fds[4];
    size_t len;
    /* MTK ION_CMD_MULTIMEDIA's SET/GET_SF_BUF_INFO record, 16 words.  On the
     * phone this is where gralloc_extra's sf_info lives; the stock gralloc
     * writes it through ion_custom_ioctl and gralloc_extra reads it back, so
     * keeping it on the allocation keeps that round-trip intact. */
    unsigned int sf_info[ION_MM_SF_BUF_INFO_LEN];
    /* ION_CMD_SYSTEM GET_PHYS: the MVA the display driver would program. */
    unsigned int mva;
};

static struct ion_alloc g_ion[64];
static int g_ion_next = 1;

static struct ion_alloc* ion_by_handle(int h) {
    unsigned i;

    for (i = 0; i < sizeof(g_ion) / sizeof(g_ion[0]); i++)
        if (g_ion[i].handle == h && h > 0) return &g_ion[i];
    return NULL;
}

/* a descriptor the allocation owns outright, for a new dup to come from */
static int ion_own_fd(struct ion_alloc* ia) {
    unsigned j;

    for (j = 0; j < sizeof(ia->fds) / sizeof(ia->fds[0]); j++)
        if (ia->fds[j] >= 0) return ia->fds[j];
    return -1;
}

static struct ion_alloc* ion_by_fd(int fd) {
    unsigned i, j;

    if (fd < 0) return NULL;
    for (i = 0; i < sizeof(g_ion) / sizeof(g_ion[0]); i++) {
        if (g_ion[i].handle <= 0) continue;
        for (j = 0; j < sizeof(g_ion[i].fds) / sizeof(g_ion[i].fds[0]); j++)
            if (g_ion[i].fds[j] == fd) return &g_ion[i];
    }
    return NULL;
}

static int ion_track_fd(struct ion_alloc* ia, int fd) {
    unsigned j;

    for (j = 0; j < sizeof(ia->fds) / sizeof(ia->fds[0]); j++)
        if (ia->fds[j] == fd) return 0;
    for (j = 0; j < sizeof(ia->fds) / sizeof(ia->fds[0]); j++)
        if (ia->fds[j] < 0) {
            ia->fds[j] = fd;
            return 0;
        }
    return -1;
}

static int ion_alloc_new(size_t len) {
    unsigned i, k;
    int fd = tmp_fd(len ? len : 4096);
    int h;

    if (fd < 0) return -1;
    for (i = 0; i < sizeof(g_ion) / sizeof(g_ion[0]); i++) {
        if (g_ion[i].handle == 0) {
            memset(&g_ion[i], 0, sizeof(g_ion[i]));
            for (k = 0; k < sizeof(g_ion[i].fds) / sizeof(g_ion[i].fds[0]); k++)
                g_ion[i].fds[k] = -1;
            h = g_ion_next++;
            g_ion[i].handle = h;
            g_ion[i].len = len;
            ion_track_fd(&g_ion[i], fd);
            /* a deterministic MVA per handle, inside the multimedia range the
             * driver would see; only the value 0 matters as "no address" */
            g_ion[i].mva = 0x44000000u + (unsigned)h * 0x100000u;
            return h;
        }
    }
    close(fd);
    return -1;
}

/* ------------------------------------------------------- sync/sw_sync model */

#define MAX_TIMELINES 32

struct timeline {
    int used;
    char name[40];
    int value;
};

static struct timeline g_tl[MAX_TIMELINES];

static int tl_new(const char* name) {
    int i;

    for (i = 0; i < MAX_TIMELINES; i++) {
        if (!g_tl[i].used) {
            g_tl[i].used = 1;
            snprintf(g_tl[i].name, sizeof(g_tl[i].name), "%s", name);
            g_tl[i].value = 0;
            return i;
        }
    }
    return -1;
}

struct tap_fence {
    int fd;
    int id; /* identity, so that a closed fence is still recognised after the
             * descriptor number has been handed to something else */
    int open;
    int tl;
    int value;
};

static struct tap_fence g_fences[256];
static int g_fence_next_id = 1;

static void fence_add(int fd, int tl, int value) {
    unsigned i;

    if (fd < 0) return;
    for (i = 0; i < sizeof(g_fences) / sizeof(g_fences[0]); i++) {
        if (g_fences[i].fd <= 0) {
            g_fences[i].fd = fd;
            g_fences[i].id = g_fence_next_id++;
            g_fences[i].open = 1;
            g_fences[i].tl = tl;
            g_fences[i].value = value;
            return;
        }
    }
}

static struct tap_fence* fence_by_fd(int fd) {
    unsigned i;

    for (i = 0; i < sizeof(g_fences) / sizeof(g_fences[0]); i++)
        if (g_fences[i].fd == fd && fd > 0) return &g_fences[i];
    return NULL;
}

static int g_fence_created;
static int g_fence_closed;

static void fence_del(int fd) {
    struct tap_fence* f = fence_by_fd(fd);

    if (f) {
        f->fd = -1;
        f->open = 0;
        g_fence_closed++;
    }
}

/*
 * Descriptor numbers get reused: after the composer closes an acquire fence,
 * the next file it opens can get the same number, and a test that only looks
 * at the number cannot tell "closed" from "still open".  So a test asks for the
 * identity of the fence while it still holds it, and afterwards asks whether
 * that fence is open.  (Whether a descriptor was leaked is a separate question,
 * answered by /proc/self/fd.)
 */
int hwctap_fence_id(int fd) {
    struct tap_fence* f = fence_by_fd(fd);

    return f ? f->id : 0;
}

int hwctap_fence_is_open(int id) {
    unsigned i;

    if (id <= 0) return 0;
    for (i = 0; i < sizeof(g_fences) / sizeof(g_fences[0]); i++)
        if (g_fences[i].id == id) return g_fences[i].open;
    return 0;
}

static int fence_signalled(const struct tap_fence* f) {
    if (!f) return 1;
    if (f->tl < 0 || f->tl >= MAX_TIMELINES) return 1;
    return g_tl[f->tl].value >= f->value;
}

/* "<timeline>@<value>" - no fd numbers, so two runs compare */
static const char* fence_tag(int fd, char* buf, size_t n) {
    const struct tap_fence* f = fence_by_fd(fd);

    if (f && f->tl >= 0 && f->tl < MAX_TIMELINES)
        snprintf(buf, n, "%s@%d", g_tl[f->tl].name, f->value);
    else if (fd < 0)
        snprintf(buf, n, "%d", fd);
    else
        snprintf(buf, n, "untracked");
    return buf;
}

static int fence_new(int tl, int value) {
    int fd = tmp_fd(0);

    if (fd < 0) return -1;
    fence_add(fd, tl, value);
    g_fence_created++;
    return fd;
}

/* -------------------------------------------------------- display sessions */

#define MAX_SESS 4

struct tap_session {
    int used;
    unsigned int id;
    int type, dev, mode;
    int tl[8];
    int submit_idx[8];   /* next_buff_idx of the frame being assembled */
    int onscreen_idx[8]; /* next_buff_idx of the frame being scanned out */
    int counter[8];
    /*
     * What the OVL would still be scanning out.  The kernel keeps one
     * OVL_CONFIG_STRUCT per layer in the path config and only rewrites the
     * layers a SET_INPUT_BUFFER names (primary_display.c:6700-6760,
     * _config_ovl_input), so a layer that is not named stays enabled with its
     * last buffer.  This array is that state, and it is logged after every
     * frame so that a stale layer is visible in the trace.
     */
    int layer_on[8];  /* 1 = OVL layer enabled */
    int layer_idx[8]; /* buff_idx last configured on it */
    unsigned int ltgt_x[8], ltgt_y[8], ltgt_w[8], ltgt_h[8];
    int lflat[8]; /* 1 = opaque: no alpha, full plane alpha */
};

static struct tap_session g_sess[MAX_SESS];

/*
 * Is the display asleep?  On the phone this is pgc->state == DISP_SLEPT, set by
 * FBIOBLANK(FB_BLANK_POWERDOWN) -> mtkfb_blank_suspend ->
 * primary_display_suspend (mtkfb.c:2024-2041, 2920-2948) and cleared by
 * FBIOBLANK(FB_BLANK_UNBLANK) -> mtkfb_blank_resume -> primary_display_resume
 * (mtkfb.c:2957-2984).  It matters to the HWC in two places: the vsync wait
 * returns at once without counting a vsync (primary_display.c:5526-5532) and a
 * trigger is dropped without configuring anything and without releasing a
 * single fence (primary_display.c:6209-6211).
 */
static int g_primary_asleep;

/*
 * Is some thread inside WAIT_FOR_VSYNC right now?  The tap sets this around the
 * sleep that models the driver's wait so that close() can say so: closing
 * /dev/mtk_disp_mgr while another thread is blocked in that ioctl is what the
 * composer's own close() must not do (the descriptor number is free to be
 * reused the moment the close returns, and the blocked call still holds it).
 */
static volatile int g_wait_in_flight;

/*
 * pgc->session_id: the session the driver believes the primary display belongs
 * to.  It gates the present-fence release: the thread that advances the present
 * timeline at every vertical sync returns early while it is 0, "if session not
 * created, do not release present fence" (primary_display.c:4799-4805) - and
 * the present fence a composer gets from GET_PRESENT_FENCE is the retire fence
 * it hands SurfaceFlinger.  The kernel writes the field at exactly two places,
 * both at the end of primary_display_switch_mode() (primary_display.c:7188 and
 * :7268), i.e. only when a client sends DISP_IOCTL_SET_SESSION_MODE
 * (mtk_disp_mgr.c:1916-1939).  Creating a session does not set it
 * (mtk_disp_mgr.c:380-446), and neither does a trigger.
 */
static unsigned int g_pgc_session_id;

/*
 * gPresentFenceIndex: the present index the last trigger carried
 * (primary_display_update_present_fence(), primary_display.c:6192-6196, called
 * from mtk_disp_mgr.c:527-531 for every trigger whose present_fence_idx is not
 * -1).  The present timeline is not advanced by the trigger itself; it is
 * advanced to this index at the next interface vsync (primary_display.c:
 * 4816-4822).  One value for the whole driver, like the kernel's.
 */
static unsigned int g_present_fence_idx;

/* get_current_time_us(), primary_display.c:1586-1592: CLOCK_REALTIME
 * microseconds with the seconds masked to 12 bits.  This is what the driver
 * puts in disp_session_vsync_config.vsync_ts, and it is not a timestamp that
 * can be handed to SurfaceFlinger.  The kernel computes it in an unsigned long,
 * which on 32-bit ARM is 32 bits wide, so the value it stores wraps: that wrap
 * is part of the answer a composer has to cope with. */
static unsigned long long tap_vsync_ts(void) {
    struct timeval t;

    gettimeofday(&t, NULL);
    return (unsigned long long)(unsigned int)((t.tv_sec & 0xFFF) * 1000000 + t.tv_usec);
}

/* Timeline ids for one OVL cascade, from
 * mt6735/videox/mt6735/disp_drv_platform.h:122-147:
 *   PRIMARY_DISPLAY_SESSION_LAYER_COUNT = 4
 *   DISP_SESSION_OUTPUT_TIMELINE_ID = 4, then PRESENT = 5, IFACE = 6. */
#define TL_OUTPUT HWC_DISP_SESSION_OUTPUT_TIMELINE_ID
#define TL_PRESENT HWC_DISP_SESSION_PRESENT_TIMELINE_ID

static struct tap_session* sess_by_id(unsigned int id) {
    int i;

    for (i = 0; i < MAX_SESS; i++)
        if (g_sess[i].used && g_sess[i].id == id) return &g_sess[i];
    return NULL;
}

static struct tap_session* sess_new(unsigned int id, int type, int dev) {
    char name[40];
    int i, t;

    for (i = 0; i < MAX_SESS; i++) {
        if (!g_sess[i].used) {
            memset(&g_sess[i], 0, sizeof(g_sess[i]));
            g_sess[i].used = 1;
            g_sess[i].id = id;
            g_sess[i].type = type;
            g_sess[i].dev = dev;
            /* mtkfb_fence.c:172-186 names each session timeline; present and
             * output timelines are ordinary slots of the same array */
            for (t = 0; t < 8; t++) {
                snprintf(name, sizeof(name), "%s%d-%d",
                         type == DISP_SESSION_PRIMARY ? "P"
                                                      : type == DISP_SESSION_EXTERNAL ? "E" : "M",
                         dev, t);
                g_sess[i].tl[t] = tl_new(name);
            }
            return &g_sess[i];
        }
    }
    return NULL;
}

/* ------------------------------------------------------------ the disp side */

static const char* disp_ioctl_name(unsigned int cmd) {
    switch (cmd) {
        case DISP_IOCTL_CREATE_SESSION:
            return "CREATE_SESSION";
        case DISP_IOCTL_DESTROY_SESSION:
            return "DESTROY_SESSION";
        case DISP_IOCTL_TRIGGER_SESSION:
            return "TRIGGER_SESSION";
        case DISP_IOCTL_PREPARE_INPUT_BUFFER:
            return "PREPARE_INPUT_BUFFER";
        case DISP_IOCTL_PREPARE_OUTPUT_BUFFER:
            return "PREPARE_OUTPUT_BUFFER";
        case DISP_IOCTL_SET_INPUT_BUFFER:
            return "SET_INPUT_BUFFER";
        case DISP_IOCTL_SET_OUTPUT_BUFFER:
            return "SET_OUTPUT_BUFFER";
        case DISP_IOCTL_GET_SESSION_INFO:
            return "GET_SESSION_INFO";
        case DISP_IOCTL_SET_SESSION_MODE:
            return "SET_SESSION_MODE";
        case DISP_IOCTL_GET_SESSION_MODE:
            return "GET_SESSION_MODE";
        case DISP_IOCTL_SET_SESSION_TYPE:
            return "SET_SESSION_TYPE";
        case DISP_IOCTL_GET_SESSION_TYPE:
            return "GET_SESSION_TYPE";
        case DISP_IOCTL_WAIT_FOR_VSYNC:
            return "WAIT_FOR_VSYNC";
        case DISP_IOCTL_SET_MAX_LAYER_NUM:
            return "SET_MAX_LAYER_NUM";
        case DISP_IOCTL_SET_VSYNC_FPS:
            return "SET_VSYNC_FPS";
        case DISP_IOCTL_GET_PRESENT_FENCE:
            return "GET_PRESENT_FENCE";
        case DISP_IOCTL_GET_IS_DRIVER_SUSPEND:
            return "GET_IS_DRIVER_SUSPEND";
        case DISP_IOCTL_GET_DISPLAY_CAPS:
            return "GET_DISPLAY_CAPS";
        case DISP_IOCTL_INSERT_SESSION_BUFFERS:
            return "INSERT_SESSION_BUFFERS";
        default:
            return NULL;
    }
}

static const char* disp_fmt_name(int f) {
    switch (f) {
        case DISP_FORMAT_RGB565:
            return "RGB565";
        case DISP_FORMAT_RGB888:
            return "RGB888";
        case DISP_FORMAT_BGR888:
            return "BGR888";
        case DISP_FORMAT_ARGB8888:
            return "ARGB8888";
        case DISP_FORMAT_ABGR8888:
            return "ABGR8888";
        case DISP_FORMAT_RGBA8888:
            return "RGBA8888";
        case DISP_FORMAT_BGRA8888:
            return "BGRA8888";
        case DISP_FORMAT_YUV422:
            return "YUV422";
        case DISP_FORMAT_XRGB8888:
            return "XRGB8888";
        case DISP_FORMAT_XBGR8888:
            return "XBGR8888";
        case DISP_FORMAT_RGBX8888:
            return "RGBX8888";
        case DISP_FORMAT_BGRX8888:
            return "BGRX8888";
        case DISP_FORMAT_UYVY:
            return "UYVY";
        case DISP_FORMAT_YUV420_P:
            return "YUV420_P";
        case DISP_FORMAT_YV12:
            return "YV12";
        default:
            return "UNKNOWN";
    }
}

static void log_input_cfg(const disp_input_config* c, int i) {
    LOG("    cfg[%d] id=%u en=%u src=%s pitch=%u src_xy=%u,%u src_wh=%u,%u "
        "tgt_xy=%u,%u tgt_wh=%u,%u rot=%d laytype=%d vrot=%d tdshp=%u "
        "next=%u ident=%d conn=%d sec=%d aen=%u sur_aen=%u alpha=%u src_a=%d "
        "dst_a=%d seq=%u yuv=%d\n",
        i, c->layer_id, c->layer_enable, disp_fmt_name((int)c->src_fmt), c->src_pitch,
        c->src_offset_x, c->src_offset_y, c->src_width, c->src_height, c->tgt_offset_x,
        c->tgt_offset_y, c->tgt_width, c->tgt_height, (int)c->layer_rotation, (int)c->layer_type,
        (int)c->video_rotation, c->isTdshp, c->next_buff_idx, c->identity, c->connected_type,
        (int)c->security, c->alpha_enable, c->sur_aen, c->alpha, (int)c->src_alpha,
        (int)c->dst_alpha, c->frm_sequence, (int)c->yuv_range);
}

/*
 * How many OVL layers the driver reports.  Four is the hardware
 * (OVL_LAYER_NUM in dispsys/mt6735/ddp_ovl.h:12), and the driver reports three
 * while the DAL assert layer owns layer 3 (primary_display.c:7405-7418:
 * is_DAL_Enabled() && max_layer == OVL_LAYER_NUM -> maxLayerNum - 1).
 * HWC_TAP_MAXLAYER=3 models the assert-layer case.
 */
static int tap_max_layer(void) {
    static int v = -1;

    if (v < 0) {
        const char* e = getenv("HWC_TAP_MAXLAYER");

        v = e ? atoi(e) : HWC_OVL_LAYER_NUM;
        if (v < 1 || v > HWC_OVL_LAYER_NUM) v = HWC_OVL_LAYER_NUM;
    }
    return v;
}

/*
 * What primary_display_get_info() puts in a disp_session_info for this panel.
 * Every field below is the kernel's own value, not a plausible one:
 *
 *   - the panel's LCM_PARAMS say type = LCM_TYPE_DSI
 *     in the panel driver, so displayType is DISP_IF_TYPE_DSI0 and, because the
 *     mode is a video mode, displayMode is DISP_IF_MODE_VIDEO
 *     (primary_display.c:7443-7457);
 *   - displayFormat is DISP_IF_FORMAT_RGB888 unconditionally
 *     (primary_display.c:7463);
 *   - physicalWidth/Height come from DISP_GetActiveWidth/Height, i.e. from
 *     lcm_params->physical_width, which lcm_get_params() never sets, so both are 0
 *     (primary_display.c:7468-7469, 7949-7974);
 *   - vsyncFPS is pgc->lcm_fps (primary_display.c:7472), which mtkfb passes as lcd_fps = 6000
 * (mtkfb.c:2497-2499): hundredths of a hertz, 60.00 Hz, the unit mtkfb itself uses in msleep(2 *
 * 100000 / lcd_fps) (mtkfb.c:2033);
 *   - isConnected is 1 always (primary_display.c:7473), not the LCM status;
 *   - session_id, updateFPS and is_updateFPS_stable stay 0 because the driver
 *     memsets the struct (primary_display.c:7402) and never writes them back.
 *
 * The session id is not echoed back: the caller's copy is zeroed.
 */
static int tap_phys_w(void) {
    static int w = -1;

    if (w < 0) {
        const char* e = getenv("HWC_TAP_PHYS");

        w = tap_cfg()->panel_mm_width;
        if (e) sscanf(e, "%dx%d", &w, &(int){0});
        if (w < 0 || w > 2000) w = tap_cfg()->panel_mm_width;
    }
    return w;
}

static int tap_phys_h(void) {
    static int h = -1;

    if (h < 0) {
        const char* e = getenv("HWC_TAP_PHYS");

        h = tap_cfg()->panel_mm_height;
        if (e) {
            int w = 0;

            sscanf(e, "%dx%d", &w, &h);
        }
        if (h < 0 || h > 2000) h = tap_cfg()->panel_mm_height;
    }
    return h;
}

static void fill_session_info(disp_session_info* info, const struct tap_session* s) {
    (void)s;
    info->session_id = 0;
    info->maxLayerNum = (unsigned)tap_max_layer();
    info->isHwVsyncAvailable = HWC_SESSION_HW_VSYNC;
    info->displayType = (DISP_IF_TYPE)tap_cfg()->panel_if_type;
    info->displayWidth = (unsigned)tap_cfg()->panel_width;
    info->displayHeight = (unsigned)tap_cfg()->panel_height;
    info->displayFormat = HWC_SESSION_DISPLAY_FORMAT;
    info->displayMode = (DISP_IF_MODE)tap_cfg()->panel_if_mode;
    info->vsyncFPS = (unsigned)tap_cfg()->panel_fps;
    /* 0x0 unless HWC_TAP_PHYS=34x46 says otherwise: the LCM driver leaves
     * physical_width/height at zero, and this tap does the same by default.  The
     * knob exists to check the unit the HWC reports them in (thousandths of an
     * inch, hwcomposer_defs.h:272-280), which the panel itself never exercises. */
    info->physicalWidth = (unsigned)tap_phys_w();
    info->physicalHeight = (unsigned)tap_phys_h();
    info->isConnected = 1;
    info->isHDCPSupported = 0;
    info->isOVLDisabled = 0;
    info->is3DSupport = 0;
    info->const_layer_num = 0;
    info->updateFPS = 0;
    info->is_updateFPS_stable = 0;
}

/*
 * Frame N-1's buffers are free once frame N has been triggered: the driver
 * releases the fence of the previous configuration from the frame-done path
 * (primary_display.c:4396-4398,
 * mtkfb_release_fence(session_id, layer, fence_idx - 1)).  Emulated
 * synchronously inside TRIGGER_SESSION.
 */
static void session_retire_onscreen(struct tap_session* s) {
    int t;

    for (t = 0; t < 4; t++) {
        if (s->onscreen_idx[t] > 0 && s->tl[t] >= 0 && g_tl[s->tl[t]].value < s->onscreen_idx[t]) {
            LOG("    model: retire %s to %d\n", g_tl[s->tl[t]].name, s->onscreen_idx[t]);
            g_tl[s->tl[t]].value = s->onscreen_idx[t];
        }
        s->onscreen_idx[t] = s->submit_idx[t];
        s->submit_idx[t] = 0;
    }
}

static unsigned int make_session(int type, int dev) {
    return MAKE_DISP_SESSION(type, dev);
}

/*
 * One interface vsync, as far as fences are concerned, i.e. what
 * _present_fence_release_worker_thread() does every time
 * dpmgr_wait_event(DISP_PATH_EVENT_IF_VSYNC) returns (primary_display.c:
 * 4790-4823):
 *
 *   - with pgc->session_id == 0 nothing is released at all (:4800-4805), so a
 *     present fence created by GET_PRESENT_FENCE stays unsignalled for ever;
 *   - otherwise the present timeline is advanced to gPresentFenceIndex (:4816),
 *     which signals every present fence up to that index.
 *
 * The kernel does this from its own thread, at the panel's vertical sync; the
 * harness asks for a vsync explicitly (hwctap_vsync_tick) or gets one from the
 * driver's wait (WAIT_FOR_VSYNC below), which is the same event.
 */
static void present_fence_at_vsync(void) {
    struct tap_session* s;

    if (g_pgc_session_id == 0) {
        if (g_present_fence_idx > 0)
            LOG("    model: vsync: present fence %u not released, pgc->session_id is 0 "
                "(primary_display.c:4800)\n",
                g_present_fence_idx);
        return;
    }
    s = sess_by_id(g_pgc_session_id);
    if (!s || s->tl[TL_PRESENT] < 0) return;
    if ((int)g_present_fence_idx > g_tl[s->tl[TL_PRESENT]].value) {
        LOG("    model: vsync: present %s to %u (primary_display.c:4816-4822)\n",
            g_tl[s->tl[TL_PRESENT]].name, g_present_fence_idx);
        g_tl[s->tl[TL_PRESENT]].value = (int)g_present_fence_idx;
    }
}

/* the harness's version of the panel's vertical sync */
void hwctap_vsync_tick(void) {
    present_fence_at_vsync();
}

static int handle_disp_ioctl(unsigned int cmd, void* arg) {
    struct tap_session* s;
    char b1[64];

    switch (cmd) {
        case DISP_IOCTL_CREATE_SESSION: {
            disp_session_config* c = arg;
            unsigned int id = make_session(c->type, c->device_id);

            LOG("    in type=%d dev=%u mode=%d session=0x%x user=%d pfi=%u dc=%d merge=%d "
                "tm=%d\n",
                c->type, c->device_id, c->mode, c->session_id, c->user, c->present_fence_idx,
                c->dc_type, c->need_merge, c->tigger_mode);
            s = sess_by_id(id);
            if (!s) {
                s = sess_new(id, c->type, c->device_id);
                if (!s) {
                    LOG("    ret=-1 (no free session slot)\n");
                    return -1;
                }
            }
            c->session_id = id;
            LOG("    ret=0 session_id=0x%x\n", c->session_id);
            return 0;
        }
        case DISP_IOCTL_DESTROY_SESSION: {
            disp_session_config* c = arg;

            LOG("    in session=0x%x\n", c->session_id);
            s = sess_by_id(c->session_id);
            if (!s) {
                LOG("    ret=-1 (unknown session)\n");
                return -1;
            }
            session_retire_onscreen(s);
            s->used = 0;
            LOG("    ret=0\n");
            return 0;
        }
        case DISP_IOCTL_SET_SESSION_MODE: {
            disp_session_config* c = arg;

            LOG("    in session=0x%x mode=%d user=%d\n", c->session_id, c->mode, c->user);
            s = sess_by_id(c->session_id);
            if (s) s->mode = c->mode;
            /* disp_mgr.c:1916-1927 set_session_mode() runs the request through
             * select_session_mode(); with one session it is the requested mode.
             * primary_display_switch_mode() then stores the session id at its
             * exit (primary_display.c:7188), which is what the present-fence
             * thread needs before it releases anything (:4800). */
            g_pgc_session_id = c->session_id;
            LOG("    model: pgc->session_id=0x%x, direct link=%d\n", g_pgc_session_id,
                (s ? s->mode : c->mode) == DISP_SESSION_DIRECT_LINK_MODE);
            LOG("    ret=0 mode=%d\n", s ? s->mode : c->mode);
            return 0;
        }
        case DISP_IOCTL_GET_SESSION_MODE:
        case DISP_IOCTL_SET_SESSION_TYPE:
        case DISP_IOCTL_GET_SESSION_TYPE:
        case DISP_IOCTL_SET_MAX_LAYER_NUM: {
            /*
             * This kernel's mtk_disp_mgr_ioctl() has no case for these four
             * (mtk_disp_mgr.c:2032-2094: GET_SESSION_MODE, SET_SESSION_TYPE,
             * GET_SESSION_TYPE and SET_MAX_LAYER_NUM are all missing), so they fall
             * into the default arm at :2097-2100, which only prints and leaves
             * ret = -1 (:2027).  ioctl() therefore fails with EPERM and the
             * argument is not touched.  A composer that "sets the max layer" this
             * way changes nothing on the phone.
             */
            LOG("    in %s -> ret=-1 (this kernel does not implement it)\n",
                disp_ioctl_name(cmd) ? disp_ioctl_name(cmd) : "?");
            errno = EPERM;
            return -1;
        }
        case DISP_IOCTL_GET_SESSION_INFO: {
            disp_session_info* i = arg;

            s = sess_by_id(i->session_id);
            fill_session_info(i, s);
            LOG("    in session=0x%x -> iftype=%d %ux%u fmt=%d fps=%u maxlayer=%u "
                "connected=%d constlayer=%u\n",
                i->session_id, i->displayType, i->displayWidth, i->displayHeight, i->displayFormat,
                i->vsyncFPS, i->maxLayerNum, i->isConnected, i->const_layer_num);
            LOG("    ret=0\n");
            return 0;
        }
        case DISP_IOCTL_GET_DISPLAY_CAPS: {
            disp_caps_info* i = arg;

            i->output_mode = 0; /* DISP_OUTPUT_CAP_DIRECT_LINK, disp_mgr.c:1755-1759 */
            i->output_pass = 0; /* DISP_OUTPUT_CAP_SINGLE_PASS, disp_drv_platform.h:188 */
            i->max_layer_num = (unsigned)tap_max_layer(); /* DISP_HW_MAX_LAYER, :172 */
            /* OVL_TIME_SHARING is defined for mt6735 (disp_drv_platform.h:62), so
             * _ioctl_get_display_caps() reports DISP_FEATURE_TIME_SHARING
             * (disp_session.h:340) - mtk_disp_mgr.c:1773-1775 */
            i->disp_feature = 1;
            /* the driver leaves these two as the caller passed them
             * (mtk_disp_mgr.c:1745-1779 never writes them) */
            LOG("    ret=0 max_layer_num=%u disp_feature=%u\n", i->max_layer_num, i->disp_feature);
            return 0;
        }
        case DISP_IOCTL_GET_IS_DRIVER_SUSPEND:
            *(unsigned int*)arg = 0;
            LOG("    ret=0 is_suspend=0\n");
            return 0;
        case DISP_IOCTL_SET_VSYNC_FPS:
            LOG("    in fps=%u\n", *(unsigned int*)arg);
            LOG("    ret=0\n");
            return 0;
        case DISP_IOCTL_PREPARE_INPUT_BUFFER:
        case DISP_IOCTL_PREPARE_OUTPUT_BUFFER: {
            disp_buffer_info* b = arg;
            int tl;

            s = sess_by_id(b->session_id);
            if (!s) {
                LOG("    in session=0x%x layer=%u -> ret=-1 (unknown session)\n", b->session_id,
                    b->layer_id);
                return -1;
            }
            tl = (cmd == DISP_IOCTL_PREPARE_INPUT_BUFFER) ? (int)b->layer_id : TL_OUTPUT;
            if (tl < 0 || tl >= 8) tl = 0;
            if (!b->layer_en) {
                b->index = 0;
                b->fence_fd = -1;
                LOG("    in session=0x%x layer=%u en=0 -> index=0 fence=-1\n", b->session_id,
                    b->layer_id);
                LOG("    ret=0\n");
                return 0;
            }
            {
                /*
                 * HWC_TAP_PREPARE_NULL=<layer>|all: model disp_sync_prepare_buf()
                 * returning NULL, which _ioctl_prepare_buffer() turns into an
                 * invalid fence and index 0 *with a successful return*
                 * (mtk_disp_mgr.c:697-716).  The frame counter does not advance
                 * either, exactly as in the kernel.  A composer that programs the
                 * layer anyway gets it disabled by set_primary_buffer(), because
                 * there is no mva for index 0 (mtk_disp_mgr.c:1394-1401) - with no
                 * error anywhere.
                 */
                const char* n = getenv("HWC_TAP_PREPARE_NULL");

                if (n && (!strcmp(n, "all") || (unsigned)atoi(n) == b->layer_id)) {
                    b->index = 0;
                    b->fence_fd = -1;
                    LOG("    in session=0x%x layer=%u model: prepare declined (no mva), "
                        "index=0 fence=-1\n",
                        b->session_id, b->layer_id);
                    LOG("    ret=0\n");
                    return 0;
                }
            }
            /* mtkfb_fence.c:1057-1120 disp_sync_prepare_buf(): a new fence at
             * ++fence_idx on the layer timeline, ion imported, buffer queued */
            b->index = (unsigned)++s->counter[tl];
            b->fence_fd = fence_new(s->tl[tl], (int)b->index);
            LOG("    in session=0x%x layer=%u en=%u ionfd=%d%s cache=%u -> index=%d fence=%s\n",
                b->session_id, b->layer_id, b->layer_en, b->ion_fd,
                ion_by_fd(b->ion_fd) ? "(ion)" : "(not-an-ion-fd)", b->cache_sync, b->index,
                fence_tag(b->fence_fd, b1, sizeof(b1)));
            LOG("    ret=0\n");
            return 0;
        }
        case DISP_IOCTL_GET_PRESENT_FENCE: {
            disp_present_fence* p = arg;

            s = sess_by_id(p->session_id);
            if (!s || s->type != DISP_SESSION_PRIMARY) {
                /* disp_mgr.c:597-620: non-primary gets an invalid fence */
                p->present_fence_fd = DISP_PRESENT_FENCE_FD_NONE;
                p->present_fence_index = 0;
                LOG("    in session=0x%x -> ret=0 index=0 fence=-1 (not primary)\n", p->session_id);
                return 0;
            }
            p->present_fence_index = (unsigned)++s->counter[TL_PRESENT];
            p->present_fence_fd =
                    (unsigned)fence_new(s->tl[TL_PRESENT], (int)p->present_fence_index);
            LOG("    in session=0x%x -> index=%u fence=%s\n", p->session_id, p->present_fence_index,
                fence_tag((int)p->present_fence_fd, b1, sizeof(b1)));
            LOG("    ret=0\n");
            return 0;
        }
        case DISP_IOCTL_SET_INPUT_BUFFER: {
            disp_session_input_config* c = arg;
            unsigned int i;

            LOG("    in session=0x%x setter=%d layers=%u\n", c->session_id, c->setter,
                c->config_layer_num);
            for (i = 0; i < c->config_layer_num && i < 8; i++) log_input_cfg(&c->config[i], (int)i);
            s = sess_by_id(c->session_id);
            if (!s) {
                LOG("    ret=-1 (unknown session)\n");
                return -1;
            }
            for (i = 0; i < c->config_layer_num && i < 8; i++) {
                const disp_input_config* l = &c->config[i];

                if (l->layer_id >= 8) continue;
                s->layer_on[l->layer_id] = l->layer_enable ? 1 : 0;
                if (l->layer_enable) {
                    s->submit_idx[l->layer_id] = (int)l->next_buff_idx;
                    s->layer_idx[l->layer_id] = (int)l->next_buff_idx;
                    s->ltgt_x[l->layer_id] = l->tgt_offset_x;
                    s->ltgt_y[l->layer_id] = l->tgt_offset_y;
                    s->ltgt_w[l->layer_id] = l->tgt_width;
                    s->ltgt_h[l->layer_id] = l->tgt_height;
                    s->lflat[l->layer_id] = (l->alpha_enable == 0 && l->alpha == 0xff) ? 1 : 0;
                }
            }
            {
                char on[128];
                int o = 0, t;

                on[0] = 0;
                for (t = 0; t < 8; t++)
                    if (s->layer_on[t] && o < (int)sizeof(on) - 24)
                        o += snprintf(on + o, sizeof(on) - (size_t)o, "%sL%d", o ? "," : "", t);
                LOG("    model: ovl layers enabled after this frame = %s\n", o ? on : "(none)");
                for (t = 0; t < 8; t++) {
                    if (s->layer_on[t])
                        LOG("    model: L%d idx=%d rect=%u,%u %ux%u %s\n", t, s->layer_idx[t],
                            s->ltgt_x[t], s->ltgt_y[t], s->ltgt_w[t], s->ltgt_h[t],
                            s->lflat[t] ? "opaque" : "alpha");
                }
                /* the OVL shows L0 at the bottom and L3 at the top
                 * (ddp_ovl.c: DISP_REG_OVL_L0_CON .. L3_CON, one register set per
                 * layer, L0 lowest) */
                {
                    int top = -1;

                    for (t = 0; t < 8; t++)
                        if (s->layer_on[t]) top = t;
                    for (t = 0; t < 8 && top >= 0; t++) {
                        if (t != top || !s->layer_on[t]) continue;
                        LOG("    model: top layer L%d is %s and covers %u,%u %ux%u\n", top,
                            s->lflat[top] ? "opaque" : "alpha", s->ltgt_x[top], s->ltgt_y[top],
                            s->ltgt_w[top], s->ltgt_h[top]);
                    }
                }
            }
            LOG("    ret=0\n");
            return 0;
        }
        case DISP_IOCTL_SET_OUTPUT_BUFFER: {
            disp_session_output_config* c = arg;

            LOG("    in session=0x%x fmt=%s %ux%u pitch=%u idx=%u\n", c->session_id,
                disp_fmt_name((int)c->config.fmt), c->config.width, c->config.height,
                c->config.pitch, c->config.buff_idx);
            LOG("    ret=0\n");
            return 0;
        }
        case DISP_IOCTL_TRIGGER_SESSION: {
            disp_session_config* c = arg;

            LOG("    in session=0x%x mode=%d pfi=%d dc=%d tm=%d\n", c->session_id, c->mode,
                (int)c->present_fence_idx, c->dc_type, c->tigger_mode);
            s = sess_by_id(c->session_id);
            if (!s) {
                LOG("    ret=-1 (unknown session)\n");
                return -1;
            }
            /*
             * A trigger while the display is asleep does nothing and returns 0:
             * primary_display_trigger() jumps to done before configuring anything
             * (primary_display.c:6209-6211), so no frame is shown, no layer fence
             * is released and the present fence of this frame, whose index was
             * already taken from the present timeline, is never signalled either.
             * The ioctl still answers 0, which is why a composer cannot tell from
             * the return value that its frame went nowhere.
             */
            if (g_primary_asleep) {
                LOG("    model: dropped, the primary display is asleep; no fence released, "
                    "no present signalled (primary_display.c:6209-6211)\n");
                LOG("    ret=0\n");
                return 0;
            }
            session_retire_onscreen(s);
            /*
             * mtk_disp_mgr.c:527-531: the index becomes gPresentFenceIndex
             * (primary_display.c:6194).  It is not signalled here: the present
             * timeline is advanced by the interface vsync, and only while
             * pgc->session_id is set (primary_display.c:4799-4822).
             */
            if (c->present_fence_idx != (unsigned)-1) {
                g_present_fence_idx = c->present_fence_idx;
                LOG("    model: present fence index %u queued, released at the next vsync\n",
                    g_present_fence_idx);
            }
            LOG("    ret=0\n");
            return 0;
        }
        case DISP_IOCTL_WAIT_FOR_VSYNC: {
            disp_session_vsync_config* v = arg;
            const char* slow = getenv("HWC_TAP_SLOWWAIT");

            g_wait_in_flight = 1;
            if (slow)
                usleep((useconds_t)atoi(slow) * 1000);
            else
                usleep(16666); /* one frame at 60 Hz, the rate mtkfb reports */
            g_wait_in_flight = 0;
            if (g_primary_asleep) {
                /*
                 * primary_display_wait_for_vsync(): with the path asleep the
                 * function returns 0 at once, without touching vsync_cnt or
                 * vsync_ts (primary_display.c:5526-5532).  So the caller's own
                 * counter comes back unchanged - which is how a user-space client
                 * tells "asleep" from "a vsync happened".
                 */
                LOG("    in session=0x%x model:asleep -> cnt=%u unchanged, ts unchanged\n",
                    v->session_id, v->vsync_cnt);
                LOG("    ret=0\n");
                return 0;
            }
            s = sess_by_id(v->session_id);
            (void)s;
            /* c->vsync_cnt++ and c->vsync_ts = get_current_time_us()
             * (primary_display.c:5549-5550): the count is the caller's value + 1,
             * not an absolute count, and the timestamp is a wrapped CLOCK_REALTIME
             * in microseconds.  lcm_fps is not written at all. */
            v->vsync_cnt = v->vsync_cnt + 1;
            v->vsync_ts = tap_vsync_ts();
            LOG("    in session=0x%x model:sleep 16ms -> cnt=%u ts=realtime-us\n", v->session_id,
                v->vsync_cnt);
            present_fence_at_vsync();
            LOG("    ret=0\n");
            return 0;
        }
        default:
            /* mtk_disp_mgr.c:2097-2100: an ioctl this kernel does not implement
             * falls to the default arm, which only prints and returns ret = -1
             * (:2027), i.e. EPERM to the caller.  Answering 0 here would tell a
             * composer that an unimplemented command worked. */
            LOG("    ret=-1 (this kernel does not implement this ioctl)\n");
            errno = EPERM;
            return -1;
    }
}

/* --------------------------------------------------------- gralloc_extra */

int gralloc_extra_query(void* handle, int attribute, void* out);
int gralloc_extra_perform(void* handle, int attribute, void* in);
int gralloc_extra_sf_set_status(void* handle, int mask, int value);

/*
 * gralloc_extra keeps a 64-byte "sf info" record per buffer (ge_sf_info_t,
 * Android 11 tree vendor/mediatek/libgralloc_extra/include/ui/gralloc_extra.h).
 * On the phone that record lives in the ion allocation and is reached through
 * ION_CMD_MULTIMEDIA's SET/GET_SF_BUF_INFO (16 words), which is why it is kept
 * on the ion allocation above and not in a table of its own: the stock gralloc
 * writes it through ion_custom_ioctl and gralloc_extra_* reads it back, and a
 * separate copy would let the two disagree.
 */
#define TAP_SF_INFO_BYTES 64
#define TAP_SF_INFO_MAGIC 0x53464745u /* "SFGE": a guess, only non-zero matters */

static int ph_get(const void* h, int off) {
    int v;

    if (!h || (unsigned long)h < 0x1000) {
        LOG("GE_GET bad handle %p off %d\n", h, off);
        return -1;
    }
    memcpy(&v, (const char*)h + off, sizeof(v));
    return v;
}

int gralloc_extra_query(void* handle, int attribute, void* out) {
    if (!handle || !out) return GE_NOT_SUPPORTED;
    LOG("GE_GET attr=%d handle=%p\n", attribute, handle);
    switch (attribute) {
        case GE_GET_ION_FD:
            *(int*)out = ph_get(handle, tap_cfg()->gralloc.off_fd);
            break;
        case GE_GET_WIDTH:
            *(int*)out = ph_get(handle, tap_cfg()->gralloc.off_width);
            break;
        case GE_GET_HEIGHT:
            *(int*)out = ph_get(handle, tap_cfg()->gralloc.off_height);
            break;
        case GE_GET_STRIDE:
            *(int*)out = ph_get(handle, tap_cfg()->gralloc.off_stride);
            break;
        case GE_GET_VERTICAL_STRIDE:
            *(int*)out = ph_get(handle, tap_cfg()->gralloc.off_vstride);
            break;
        case GE_GET_ALLOC_SIZE:
            *(int*)out = ph_get(handle, tap_cfg()->gralloc.off_size);
            break;
        case GE_GET_FORMAT:
            *(int*)out = ph_get(handle, tap_cfg()->gralloc.off_format);
            break;
        case GE_GET_USAGE:
            *(int*)out = ph_get(handle, tap_cfg()->gralloc.off_usage);
            break;
        case GE_GET_ION_HANDLE:
        case GE_GET_ION_CLIENT:
        case GE_GET_SECURE_HANDLE:
        case GE_GET_SECURE_HANDLE_HWC:
        case GE_GET_ORIENTATION:
        case GE_GET_SF_INFO: {
            struct ion_alloc* ia = ion_by_handle(ph_get(handle, tap_cfg()->gralloc.off_ion_handle));

            if (!ia) return GE_NOT_SUPPORTED;
            memcpy(out, ia->sf_info, TAP_SF_INFO_BYTES);
            return GE_OK;
        }
        case GE_GET_ROTATE_INFO:
        case GE_GET_GPU_COMPRESSION_INFO:
        case GE_GET_HDR_INFO:
            *(int*)out = 0;
            break;
        case GE_GET_FB_MVA:
            *(unsigned long*)out = 0;
            break;
        default:
            LOG("GE_GET attr=%d -> NOT_SUPPORTED\n", attribute);
            return GE_NOT_SUPPORTED;
    }
    LOG("GE_GET attr=%d -> %d\n", attribute, *(int*)out);
    return GE_OK;
}

int gralloc_extra_perform(void* handle, int attribute, void* in) {
    if (attribute == GE_PERFORM_SET_SF_INFO && in) {
        struct ion_alloc* ia = ion_by_handle(ph_get(handle, tap_cfg()->gralloc.off_ion_handle));

        if (!ia) return GE_NOT_SUPPORTED;
        memcpy(ia->sf_info, in, TAP_SF_INFO_BYTES);
        LOG("GE_PERFORM SET_SF_INFO status=0x%x status2=0x%x\n", (int)ia->sf_info[1],
            (int)ia->sf_info[2]);
        return GE_OK;
    }
    LOG("GE_PERFORM attr=%d in=%p\n", attribute, in);
    (void)handle;
    return GE_OK;
}

int gralloc_extra_sf_set_status(void* handle, int mask, int value) {
    LOG("GE_SF_SET_STATUS mask=0x%x value=0x%x\n", mask, value);
    (void)handle;
    return 0;
}

/* ------------------------------------------------------------ hw_get_module */

struct hw_module_methods_t;
typedef struct tap_hw_module {
    uint32_t tag;
    uint16_t module_api_version;
    uint16_t hal_api_version;
    const char* id;
    const char* name;
    const char* author;
    struct hw_module_methods_t* methods;
    void* dso;
    uint32_t reserved[32 - 7];
} tap_hw_module;

int hw_get_module(const char* id, const tap_hw_module** module);
int hw_get_module_by_class(const char* class_id, const char* inst, const tap_hw_module** module);

/*
 * hw_get_module("gralloc").  On the phone libhardware finds the platform's
 * gralloc module through the property area and returns the module of the
 * process; a blob that then calls the module's registerBuffer / lock gets the
 * allocator that made the handle.  Off device there is no property area, so
 * libhardware fails.  The tap answers from HWC_TAP_GRALLOC or HWC_GRALLOC,
 * which the harness sets to the stock module it allocated buffers from.
 */
static const char* tap_gralloc_path(void) {
    const char* p = getenv("HWC_TAP_GRALLOC");

    if (p && *p) return p;
    p = getenv("HWC_GRALLOC");
    return p ? p : "";
}

int hw_get_module(const char* id, const tap_hw_module** module) {
    static void* g_module;

    if (!module) return -EINVAL;
    *module = NULL;
    if (0 && id && !strcmp(id, "gralloc") && tap_gralloc_path()[0]) {
        if (!g_module) {
            void* h = dlopen(tap_gralloc_path(), RTLD_NOW);

            if (h) g_module = dlsym(h, "HMI");
        }
        if (g_module) {
            *module = (const tap_hw_module*)g_module;
            LOG("HW_GET_MODULE id=%s -> the loaded gralloc module\n", id);
            return 0;
        }
    }
    LOG("HW_GET_MODULE id=%s -> -ENOENT\n", id ? id : "(null)");
    return -ENOENT;
}

int hw_get_module_by_class(const char* class_id, const char* inst, const tap_hw_module** module);

int hw_get_module_by_class(const char* class_id, const char* inst, const tap_hw_module** module) {
    LOG("HW_GET_MODULE_BY_CLASS id=%s inst=%s -> -ENOENT\n", class_id ? class_id : "(null)",
        inst ? inst : "(null)");
    if (module) *module = NULL;
    return -ENOENT;
}

/* ------------------------------------------------------------- properties */

int property_get(const char* key, char* value, const char* default_value);
int property_set(const char* key, const char* value);
int __system_property_get(const char* key, char* value);

static int prop_lookup(const char* key, char* value) {
    const char* table = getenv("HWC_TAP_PROPS");
    size_t klen = strlen(key);

    while (table && *table) {
        const char* eq = strchr(table, '=');
        const char* end = strchr(table, ';');
        size_t vlen;

        if (!eq || (end && eq > end)) {
            table = end ? end + 1 : table + strlen(table);
            continue;
        }
        if ((size_t)(eq - table) == klen && !strncmp(table, key, klen)) {
            vlen = end ? (size_t)(end - eq - 1) : strlen(eq + 1);
            memcpy(value, eq + 1, vlen);
            value[vlen] = 0;
            LOG("PROP %s=%s\n", key, value);
            return (int)vlen;
        }
        table = end ? end + 1 : table + strlen(table);
    }
    return -1;
}

int property_get(const char* key, char* value, const char* default_value) {
    int n;

    if (!value) return 0;
    n = prop_lookup(key, value);
    if (n >= 0) return n;
    if (default_value) {
        strcpy(value, default_value);
        return (int)strlen(value);
    }
    value[0] = 0;
    return 0;
}

int __system_property_get(const char* key, char* value) {
    int n = prop_lookup(key, value);

    if (n >= 0) return n;
    if (value) value[0] = 0;
    return 0;
}

int property_set(const char* key, const char* value) {
    LOG("PROP_SET %s=%s\n", key, value ? value : "(null)");
    return 0;
}

/* --------------------------------------------------------- open/close/ioctl */

typedef int (*open_fn)(const char*, int, ...);
typedef int (*openat_fn)(int, const char*, int, ...);
typedef int (*ioctl_fn)(int, int, ...);
typedef int (*close_fn)(int);

static open_fn real_open;
static open_fn real_open64;
static openat_fn real_openat;
static ioctl_fn real_ioctl;
static close_fn real_close;

static void resolve(void) {
    if (!real_open) real_open = (open_fn)dlsym(RTLD_NEXT, "open");
    if (!real_open64) real_open64 = (open_fn)dlsym(RTLD_NEXT, "open64");
    if (!real_openat) real_openat = (openat_fn)dlsym(RTLD_NEXT, "openat");
    if (!real_ioctl) real_ioctl = (ioctl_fn)dlsym(RTLD_NEXT, "ioctl");
    if (!real_close) real_close = (close_fn)dlsym(RTLD_NEXT, "close");
}

static int path_kind(const char* path) {
    if (!path) return DEV_NONE;
    if (!strcmp(path, HWC_DISP_DEVICE)) return DEV_DISP_MGR;
    if (!strcmp(path, ION_DEVICE_PATH)) return DEV_ION;
    if (!strcmp(path, HWC_SW_SYNC_DEVICE)) return DEV_SYNC;
    /* libdpframework drives the display path through cmdq
     * (drivers/misc/mediatek/cmdq, /proc/mtk_cmdq is its entry);
     * /proc/m4u and /proc/ged are the M4U and GED drivers' entry points.
     * None of them is modelled - the tap answers their ioctls with 0 so that a
     * blob does not die in an error path, and logs them. */
    if (!strcmp(path, HWC_CMDQ_DEVICE)) return DEV_CMDQ;
    /* something in the blob's dependency graph brings up libbinder, which
     * aborts when /dev/binder is missing.  Only its version probe is
     * answered. */
    if (!strcmp(path, HWC_BINDER_DEVICE)) return DEV_BINDER;
    /* the framebuffer node the blank path goes through:
     * drivers/misc/mediatek/video/common/mtkfb.c:2024-2044 (fb_blank)
     * -> mtkfb_blank_suspend/resume -> primary_display_suspend/resume */
    if (!strcmp(path, HWC_FB_DEVICE)) return DEV_FB;
    return DEV_NONE;
}

/*
 * Device nodes the composer might use that this tap does not emulate.  Nothing
 * is answered for them: the real call decides, exactly as before, so watching a
 * path cannot change a blob's behaviour - it only makes the attempt visible.
 * Without this, a node the composer never opens and a node this shim never
 * looks at would produce the same log.
 */
static void probe_path(const char* path) {
    if (!path || strncmp(path, "/dev/", 5)) return;
    LOG("OPEN %s -> not emulated, the real call decides\n", path);
}

static int fake_open(const char* path, int kind) {
    int fd = tmp_fd(0);

    if (fd < 0) return -1;
    tap_fd_add(fd, kind, path);
    LOG("OPEN %s -> <dev%d>\n", path, kind);
    return fd;
}

static int fake_chip_open(void) {
    const char* code = tap_cfg()->chip_hw_code;
    int fd = tmp_fd(strlen(code));

    if (fd < 0) return -1;
    if (write(fd, code, strlen(code)) < 0) {
        real_close(fd);
        return -1;
    }
    lseek(fd, 0, SEEK_SET);
    LOG("OPEN %s -> <chip>\n", HWC_CHIP_HW_CODE_PATH);
    return fd;
}

int open(const char* path, int flags, ...) {
    va_list ap;
    mode_t mode = 0;
    int kind;

    resolve();
    va_start(ap, flags);
    if (flags & (O_CREAT | O_TMPFILE)) mode = (mode_t)va_arg(ap, int);
    va_end(ap);
    if (path && !strcmp(path, HWC_CHIP_HW_CODE_PATH)) return fake_chip_open();
    kind = path_kind(path);
    if (kind != DEV_NONE) return fake_open(path, kind);
    probe_path(path);
    {
        int fd = real_open(path, flags, mode);

        if (fd < 0 && path &&
            (!strncmp(path, "/dev", 4) || !strncmp(path, "/proc", 5) || !strncmp(path, "/sys", 4) ||
             !strncmp(path, "/d/", 3)))
            LOG("OPEN %s -> failed errno=%d (not emulated)\n", path, errno);
        return fd;
    }
}

int open64(const char* path, int flags, ...) {
    va_list ap;
    mode_t mode = 0;
    int kind;

    resolve();
    va_start(ap, flags);
    if (flags & (O_CREAT | O_TMPFILE)) mode = (mode_t)va_arg(ap, int);
    va_end(ap);
    if (path && !strcmp(path, HWC_CHIP_HW_CODE_PATH)) return fake_chip_open();
    kind = path_kind(path);
    if (kind != DEV_NONE) return fake_open(path, kind);
    probe_path(path);
    return real_open64(path, flags, mode);
}

int openat(int dirfd, const char* path, int flags, ...) {
    va_list ap;
    mode_t mode = 0;
    int kind;

    resolve();
    va_start(ap, flags);
    if (flags & (O_CREAT | O_TMPFILE)) mode = (mode_t)va_arg(ap, int);
    va_end(ap);
    if (path && !strcmp(path, HWC_CHIP_HW_CODE_PATH)) return fake_chip_open();
    kind = path_kind(path);
    if (kind != DEV_NONE) return fake_open(path, kind);
    probe_path(path);
    return real_openat(dirfd, path, flags, mode);
}

/* bionic's _FORTIFY_SOURCE sends a two-argument open() to __open_2() */
int __open_2(const char* path, int flags);
int __openat_2(int dirfd, const char* path, int flags);

int __open_2(const char* path, int flags) {
    return open(path, flags, 0);
}

int __openat_2(int dirfd, const char* path, int flags) {
    return openat(dirfd, path, flags, 0);
}

int close(int fd) {
    const char* path = "?";

    resolve();
    if (tap_fd_kind(fd, &path) == DEV_DISP_MGR && g_wait_in_flight)
        LOG("CLOSE %s (fd %d) while WAIT_FOR_VSYNC is in flight on it\n", path, fd);
    tap_fd_del(fd);
    fence_del(fd);
    return real_close(fd);
}

static int is_ion_fd(int fd) {
    return ion_by_fd(fd) != NULL;
}

static int handle_ion_ioctl(unsigned int cmd, void* arg) {
    LOG("ION cmd=0x%08x nr=%u dir=%d size=%u\n", cmd, _IOC_NR(cmd), (int)_IOC_DIR(cmd),
        (unsigned)_IOC_SIZE(cmd));
    switch (cmd) {
        case ION_IOC_ALLOC: {
            struct tap_ion_allocation_data* a = arg;
            int h;

            /* the kernel rejects a zero-length request
             * (drivers/staging/android/ion/ion.c, ion_ioctl) */
            if (a->len == 0) {
                LOG("ION_ALLOC len=0 rejected\n");
                a->handle = 0;
                return -1;
            }
            h = ion_alloc_new(a->len);
            a->handle = h;
            LOG("ION_ALLOC len=%u align=%u heap=0x%x flags=0x%x -> handle=%d\n", (unsigned)a->len,
                (unsigned)a->align, a->heap_id_mask, a->flags, h);
            return h < 0 ? -1 : 0;
        }
        case ION_IOC_FREE: {
            struct tap_ion_handle_data* a = arg;
            struct ion_alloc* ia = ion_by_handle(a->handle);
            unsigned j;

            LOG("ION_FREE handle=%d\n", a->handle);
            if (!ia) return -1;
            for (j = 0; j < sizeof(ia->fds) / sizeof(ia->fds[0]); j++)
                if (ia->fds[j] >= 0) real_close(ia->fds[j]);
            memset(ia, 0, sizeof(*ia));
            return 0;
        }
        case ION_IOC_MAP:
        case ION_IOC_SHARE: {
            struct tap_ion_fd_data* a = arg;
            struct ion_alloc* ia = ion_by_handle(a->handle);

            if (!ia) {
                LOG("ION_%s handle=%d -> -EINVAL\n", cmd == ION_IOC_MAP ? "MAP" : "SHARE",
                    a->handle);
                a->fd = -1;
                errno = EINVAL;
                return -1;
            }
            a->fd = dup(ion_own_fd(ia));
            ion_track_fd(ia, a->fd);
            LOG("ION_%s handle=%d -> <ionfd>\n", cmd == ION_IOC_MAP ? "MAP" : "SHARE", a->handle);
            return 0;
        }
        case ION_IOC_IMPORT: {
            struct tap_ion_fd_data* a = arg;
            struct ion_alloc* ia = ion_by_fd(a->fd);
            int h;

            if (ia) {
                a->handle = ia->handle;
                LOG("ION_IMPORT <ionfd> -> handle=%d\n", a->handle);
                return 0;
            }
            h = ion_alloc_new(0);
            ia = ion_by_handle(h);
            if (!ia) return -1;
            /* the caller's fd is the backing store for this import */
            ion_track_fd(ia, a->fd);
            a->handle = h;
            LOG("ION_IMPORT <ionfd> -> handle=%d (imported)\n", h);
            return 0;
        }
        case ION_IOC_SYNC: {
            struct tap_ion_fd_data* a = arg;

            LOG("ION_SYNC handle=%d\n", a->handle);
            return 0;
        }
        case ION_IOC_CUSTOM: {
            struct tap_ion_custom_data* a = arg;

            if (a->cmd == ION_CMD_MULTIMEDIA) {
                struct tap_ion_mm_data* m = (struct tap_ion_mm_data*)(uintptr_t)a->arg;
                struct ion_alloc* ia;

                if (!m) {
                    LOG("ION_CUSTOM MM bad arg\n");
                    return -1;
                }
                switch (m->mm_cmd) {
                    case ION_MM_SET_SF_BUF_INFO:
                        ia = ion_by_handle(m->sf_buf_info_param.handle);
                        LOG("ION_MM SET_SF_BUF_INFO handle=%d info=%08x %08x %08x %08x\n",
                            m->sf_buf_info_param.handle, m->sf_buf_info_param.info[0],
                            m->sf_buf_info_param.info[1], m->sf_buf_info_param.info[2],
                            m->sf_buf_info_param.info[3]);
                        if (!ia) return -1;
                        memcpy(ia->sf_info, m->sf_buf_info_param.info, sizeof(ia->sf_info));
                        return 0;
                    case ION_MM_GET_SF_BUF_INFO:
                        ia = ion_by_handle(m->sf_buf_info_param.handle);
                        LOG("ION_MM GET_SF_BUF_INFO handle=%d\n", m->sf_buf_info_param.handle);
                        if (!ia) return -1;
                        memcpy(m->sf_buf_info_param.info, ia->sf_info, sizeof(ia->sf_info));
                        return 0;
                    case ION_MM_CONFIG_BUFFER:
                        LOG("ION_MM CONFIG_BUFFER handle=%d module=%d sec=%u coh=%u\n",
                            m->config_buffer_param.handle, m->config_buffer_param.eModuleID,
                            m->config_buffer_param.security, m->config_buffer_param.coherent);
                        return ion_by_handle(m->config_buffer_param.handle) ? 0 : -1;
                    case ION_MM_SET_DEBUG_INFO:
                    case ION_MM_GET_DEBUG_INFO:
                        LOG("ION_MM %s handle=%d\n",
                            m->mm_cmd == ION_MM_SET_DEBUG_INFO ? "SET_DEBUG_INFO"
                                                               : "GET_DEBUG_INFO",
                            m->buf_debug_info_param.handle);
                        return ion_by_handle(m->buf_debug_info_param.handle) ? 0 : -1;
                    default:
                        LOG("ION_MM cmd=%d (not modelled)\n", m->mm_cmd);
                        return 0;
                }
            }
            if (a->cmd == ION_CMD_SYSTEM) {
                struct tap_ion_sys_data* s = (struct tap_ion_sys_data*)(uintptr_t)a->arg;
                struct ion_alloc* ia;

                if (!s) {
                    LOG("ION_CUSTOM SYS bad arg\n");
                    return -1;
                }
                ia = ion_by_handle(s->get_phys_param.handle);
                switch (s->sys_cmd) {
                    case ION_SYS_GET_PHYS:
                        if (!ia) return -1;
                        s->get_phys_param.phy_addr = ia->mva;
                        s->get_phys_param.len = (unsigned long)ia->len;
                        LOG("ION_SYS GET_PHYS handle=%d -> phy=0x%x len=%u\n",
                            s->get_phys_param.handle, s->get_phys_param.phy_addr,
                            s->get_phys_param.len);
                        return 0;
                    case ION_SYS_GET_CLIENT:
                        LOG("ION_SYS GET_CLIENT\n");
                        s->get_client_param = 0;
                        return 0;
                    default:
                        LOG("ION_SYS cmd=%d\n", s->sys_cmd);
                        return 0;
                }
            }
            LOG("ION_CUSTOM cmd=%u (not modelled)\n", a->cmd);
            return 0;
        }
        default:
            LOG("ION unknown cmd=0x%x\n", cmd);
            return 0;
    }
}

/*
 * The framebuffer node.  The only thing the display stack does with it is
 * FBIOBLANK (the blank path), plus the two information ioctls, answered from
 * the panel this device has.  The mode numbers are linux/fb.h's FB_BLANK_*.
 */
static int handle_fb_ioctl(unsigned int cmd, void* arg) {
    switch (cmd) {
        case FBIOBLANK: {
            unsigned long mode = (unsigned long)arg;

            /*
             * fb_blank() in fbmem rejects a mode above FB_BLANK_POWERDOWN (4) with
             * -EINVAL before the driver sees it, and mtkfb_blank()
             * (mtkfb.c:2024-2041) answers 0 for 0..4: UNBLANK/NORMAL resume,
             * VSYNC_SUSPEND/HSYNC_SUSPEND do nothing, POWERDOWN suspends.  Only
             * POWERDOWN makes the primary path asleep (DISP_SLEPT), which is what
             * WAIT_FOR_VSYNC and TRIGGER_SESSION then see.
             */
            if (mode > 4) {
                LOG("FBIOBLANK %lu -> -1 EINVAL (fbmem fb_blank, mode > FB_BLANK_POWERDOWN)\n",
                    mode);
                errno = EINVAL;
                return -1;
            }
            if (mode == 4)
                g_primary_asleep = 1;
            else if (mode == 0 || mode == 1)
                g_primary_asleep = 0;
            LOG("FBIOBLANK %lu -> 0 (display %s, state=%s)\n", mode, (mode == 4) ? "off" : "on",
                g_primary_asleep ? "asleep" : "alive");
            return 0;
        }
        case FBIOGET_VSCREENINFO: {
            struct hwc_fb_var_screeninfo* v = arg;

            if (!v) return -EFAULT;
            memset(v, 0, sizeof(*v));
            v->xres = v->xres_virtual = 240;
            v->yres = v->yres_virtual = 320;
            v->bits_per_pixel = 16;
            v->red.offset = 11;
            v->red.length = 5;
            v->green.offset = 5;
            v->green.length = 6;
            v->blue.offset = 0;
            v->blue.length = 5;
            v->width = 34;
            v->height = 46;
            LOG("FBIOGET_VSCREENINFO -> 240x320 16bpp\n");
            return 0;
        }
        case FBIOGET_FSCREENINFO: {
            struct hwc_fb_fix_screeninfo* f = arg;

            if (!f) return -EFAULT;
            memset(f, 0, sizeof(*f));
            strcpy(f->id, "mtkfb");
            f->smem_len = 240 * 320 * 2;
            f->line_length = 240 * 2;
            f->visual = 2;
            LOG("FBIOGET_FSCREENINFO id=mtkfb line_length=480\n");
            return 0;
        }
        default:
            LOG("FBIO ioctl 0x%x (not modelled)\n", cmd);
            return 0;
    }
}

/*
 * A minimal /dev/binder for the test, following
 * drivers/staging/android/uapi/binder.h.
 *
 * Two things make this necessary.  First, the blob's dependency graph brings
 * up libbinder, which calls exit() when /dev/binder cannot be opened.  Second,
 * on this kernel CONFIG_ANDROID_BINDER_IPC_32BIT is off (binder.h:100-105), so
 * binder_size_t and binder_uintptr_t are __u64 even in a 32-bit process and
 * struct binder_write_read is 48 bytes, not 24; BINDER_WRITE_READ is
 * 0xc0306201.
 *
 * Nothing here needs a service: every transaction is answered with
 * BR_TRANSACTION_COMPLETE plus BR_FAILED_REPLY, which is what a binder client
 * gets when the service is not running, so it takes its "not available" path.
 */
struct tap_binder_write_read {
    unsigned long long write_size;
    unsigned long long write_consumed;
    unsigned long long write_buffer;
    unsigned long long read_size;
    unsigned long long read_consumed;
    unsigned long long read_buffer;
};

#define BR_ERROR_ 0x80047200u
#define BR_DEAD_REPLY_ 0x00007205u
#define BR_TRANSACTION_COMPLETE_ 0x00007206u
#define BR_NOOP_ 0x0000720cu
#define BR_FAILED_REPLY_ 0x00007211u
#define BC_TRANSACTION_ 0x00u
#define BC_REPLY_ 0x01u

static unsigned int binder_align(unsigned int n) {
    return (n + 7u) & ~7u;
}

static void binder_describe(const unsigned char* parcel, unsigned int len, char* out,
                            unsigned int outlen) {
    /* A parcel starts with a 4-byte length followed by the interface name.
     * The name is copied byte by byte, escaped where it is not printable, so
     * that the log line stays single-line and repeats across runs: the parcel
     * is read out of the caller's memory and anything left unset here would be
     * uninitialised stack, which differs every run. */
    unsigned int i, o = 0;

    out[0] = 0;
    if (!parcel || len < 8) return;
    for (i = 4; i < len && i < 4 + 96; i++) {
        unsigned char c = parcel[i];

        if (c == 0) break;
        if (o + 5 > outlen) break;
        if (c >= 0x20 && c < 0x7f) {
            out[o++] = (char)c;
        } else {
            static const char hex[] = "0123456789abcdef";

            out[o++] = '\\';
            out[o++] = 'x';
            out[o++] = hex[c >> 4];
            out[o++] = hex[c & 0xfu];
        }
    }
    out[o] = 0;
}

static int handle_binder_ioctl(unsigned int cmd, void* arg) {
    static int pending;
    static int logged;

    switch (cmd) {
        case 0xc0046209:    /* BINDER_VERSION, binder.h:262 */
            *(int*)arg = 8; /* BINDER_CURRENT_PROTOCOL_VERSION, binder.h:240 */
            return 0;
        case 0xc0306201: { /* BINDER_WRITE_READ */
            struct tap_binder_write_read* wr = arg;
            const unsigned char* wbuf = (const unsigned char*)(uintptr_t)wr->write_buffer;
            unsigned char* rbuf = (unsigned char*)(uintptr_t)wr->read_buffer;
            unsigned int wsize = (unsigned int)wr->write_size;
            unsigned int rsize = (unsigned int)wr->read_size;
            unsigned int off = 0, out = 0, steps = 0;

            /*
             * Walk the write buffer of one BINDER_WRITE_READ.  Every step must
             * move `off` forward: a command word whose payload size is larger than
             * the buffer, or one that wraps the 32-bit offset, would otherwise
             * make this loop spin for ever inside the tap - which is how the stock
             * composer hung at open() until this check was added.  A buffer this
             * tap cannot parse stops the walk, it does not retry.
             */
            while (wbuf && off + 4 <= wsize && steps++ < 4096) {
                unsigned int code = *(const unsigned int*)(wbuf + off);
                unsigned int nr = code & 0xffu;
                unsigned long payload;

                if (((code >> 8) & 0xffu) != 'c') break;
                payload = binder_align(_IOC_SIZE(code));
                if (off + 4 + payload > wsize) break;
                if (nr == BC_TRANSACTION_ || nr == BC_REPLY_) {
                    const unsigned char* txn = wbuf + off + 4;
                    /*
                     * struct binder_transaction_data ends with {buffer, offsets}
                     * and everything before it is pointers and words.  The payload
                     * size in the command word is the *caller's* sizeof, so taking
                     * the last two words works for the 32-bit and the 64-bit
                     * binder_uintptr_t alike - assuming 48 hid the interface name
                     * behind "".
                     */
                    const unsigned char* parcel = (const unsigned char*)(uintptr_t)(
                            *(const unsigned long long*)(txn + (payload >= 24 ? payload - 16 : 8)));
                    char name[128];

                    binder_describe(parcel, 128, name, sizeof(name));
                    if (!logged) {
                        logged = 1;
                        LOG("BINDER first transaction: interface=\"%s\"\n", name);
                    } else {
                        LOG("BINDER transaction interface=\"%s\" -> FAILED_REPLY\n", name);
                    }
                    pending += 1;
                }
                off += 4 + (unsigned int)payload;
            }
            wr->write_consumed = wsize;
            /* a transaction is answered on the read that follows it, the way the
             * driver delivers a reply: BR_TRANSACTION_COMPLETE, then
             * BR_FAILED_REPLY because the service is not there */
            while (pending > 0 && rbuf && out + 8 <= rsize) {
                *(unsigned int*)(rbuf + out) = BR_TRANSACTION_COMPLETE_;
                out += 4;
                *(unsigned int*)(rbuf + out) = BR_FAILED_REPLY_;
                out += 4;
                pending -= 1;
            }
            wr->read_consumed = out;
            return 0;
        }
        case 0x40046205: /* BINDER_SET_MAX_THREADS */
        case 0x40046207: /* BINDER_SET_CONTEXT_MGR */
        case 0x40046208: /* BINDER_THREAD_EXIT */
            return 0;
        default:
            if (!logged) {
                logged = 1;
                LOG("BINDER ioctl 0x%x (ignored)\n", cmd);
            }
            return 0;
    }
}

static int handle_sync_ioctl(int fd, unsigned int cmd, void* arg) {
    char b1[64], b2[64];

    switch (cmd) {
        case SYNC_IOC_WAIT: {
            int to = *(int*)arg;
            struct tap_fence* f = fence_by_fd(fd);

            if (fence_signalled(f)) {
                LOG("SYNC_WAIT %s timeout=%d -> 0\n", fence_tag(fd, b1, sizeof(b1)), to);
                return 0;
            }
            LOG("SYNC_WAIT %s timeout=%d -> -1 ETIME\n", fence_tag(fd, b1, sizeof(b1)), to);
            errno = ETIME;
            return -1;
        }
        case SYNC_IOC_MERGE: {
            struct tap_sync_merge_data* a = arg;
            struct tap_fence *f1 = fence_by_fd(fd), *f2 = fence_by_fd(a->fd2);
            int tl = -1, v = 0;

            if (f1 && f1->tl >= 0) {
                tl = f1->tl;
                v = f1->value;
            }
            if (f2 && f2->tl >= 0) {
                if (tl < 0 || (g_tl[f2->tl].value > g_tl[tl].value) ||
                    (g_tl[f2->tl].value == g_tl[tl].value && f2->value > v)) {
                    tl = f2->tl;
                    v = f2->value;
                }
            }
            a->fence = fence_new(tl, v);
            LOG("SYNC_MERGE %s + %s name=%s -> %s\n", fence_tag(fd, b1, sizeof(b1)),
                fence_tag(a->fd2, b2, sizeof(b2)), a->name, fence_tag(a->fence, b1, sizeof(b1)));
            return 0;
        }
        case SYNC_IOC_FENCE_INFO: {
            struct tap_sync_fence_info_data* a = arg;
            struct tap_fence* f = fence_by_fd(fd);

            snprintf(a->name, sizeof(a->name), "%s", fence_tag(fd, b1, sizeof(b1)));
            a->status = fence_signalled(f) ? 1 : 0;
            a->len = sizeof(*a);
            LOG("SYNC_FENCE_INFO %s -> status=%d\n", a->name, a->status);
            return 0;
        }
        case SW_SYNC_IOC_CREATE_FENCE: {
            struct tap_sw_sync_create_fence_data* a = arg;
            struct tap_fence* f = fence_by_fd(fd);
            int tl = f && f->tl >= 0 ? f->tl : tl_new(a->name);

            a->fence = fence_new(tl, (int)a->value);
            LOG("SW_SYNC_CREATE_FENCE tl=%s value=%u name=%s -> %s\n",
                tl >= 0 ? g_tl[tl].name : "?", a->value, a->name,
                fence_tag(a->fence, b1, sizeof(b1)));
            return 0;
        }
        case SW_SYNC_IOC_INC: {
            unsigned int by = *(unsigned int*)arg;
            struct tap_fence* f = fence_by_fd(fd);

            if (f && f->tl >= 0) {
                g_tl[f->tl].value += (int)by;
                LOG("SW_SYNC_INC tl=%s by=%u -> %d\n", g_tl[f->tl].name, by, g_tl[f->tl].value);
            } else {
                LOG("SW_SYNC_INC untracked by=%u\n", by);
            }
            return 0;
        }
        default:
            LOG("SYNC unknown cmd=0x%x\n", cmd);
            return 0;
    }
}

/*
 * HWC_TAP_FAIL=<NAME>[,<NAME>...], each optionally "NAME:N": the named
 * /dev/mtk_disp_mgr ioctl answers -EIO, from its N-th call on or always, so
 * that every error path of the composer can be driven (tests/run_tests.sh
 * fail).  The names are the ones this tap logs (disp_ioctl_name()).  The call
 * counter is shared between names: one name per run is what the scenarios use.
 */
static int fail_ioctl(const char* name) {
    static char table[256];
    static int loaded;
    static int calls;
    const char* p;

    if (!loaded) {
        const char* e = getenv("HWC_TAP_FAIL");

        loaded = 1;
        if (e) snprintf(table, sizeof(table), "%s", e);
    }
    if (!table[0]) return 0;
    p = table;
    while (*p) {
        const char* end = strchr(p, ',');
        size_t len = end ? (size_t)(end - p) : strlen(p);
        const char* colon = memchr(p, ':', len);
        size_t name_len = colon ? (size_t)(colon - p) : len;

        if (name_len == strlen(name) && !strncmp(p, name, name_len)) {
            int from = 1;

            if (colon) from = atoi(colon + 1) > 0 ? atoi(colon + 1) : 1;
            calls++;
            return calls >= from;
        }
        p += len;
        if (*p == ',') p++;
    }
    return 0;
}

int ioctl(int fd, int req, ...) {
    va_list ap;
    void* arg;
    unsigned int cmd = (unsigned int)req;
    int kind;
    const char* name;

    resolve();
    va_start(ap, req);
    arg = va_arg(ap, void*);
    va_end(ap);

    kind = tap_fd_kind(fd, NULL);
    if (kind == DEV_NONE) {
        if (fence_by_fd(fd))
            kind = DEV_SYNC;
        else if (is_ion_fd(fd))
            kind = DEV_ION;
    }

    if (kind == DEV_BINDER) return handle_binder_ioctl(cmd, arg);
    if (kind == DEV_FB) return handle_fb_ioctl(cmd, arg);
    if (kind == DEV_CMDQ || kind == DEV_M4U || kind == DEV_GED) {
        /* not modelled: accepted and logged, so that a blob reaches its
         * display decisions instead of dying in its own error path */
        LOG("%s ioctl 0x%x size=%u -> 0 (not modelled)\n",
            kind == DEV_CMDQ ? "CMDQ" : kind == DEV_M4U ? "M4U" : "GED", cmd,
            (unsigned)_IOC_SIZE(cmd));
        return 0;
    }
    if (kind == DEV_ION) return handle_ion_ioctl(cmd, arg);
    if (kind == DEV_SYNC) return handle_sync_ioctl(fd, cmd, arg);
    if (kind != DEV_DISP_MGR) return real_ioctl(fd, req, arg);

    name = disp_ioctl_name(cmd);
    if (!name) {
        /* an ioctl number the driver does not know: the switch falls through to
         * its default arm and returns -1 (mtk_disp_mgr.c:2027, 2097-2100) */
        LOG("DISP unknown cmd=0x%08x dir=%d size=%u -> -1 EPERM\n", cmd, (int)_IOC_DIR(cmd),
            (unsigned)_IOC_SIZE(cmd));
        errno = EPERM;
        return -1;
    }
    LOG("DISP %s cmd=0x%08x\n", name, cmd);
    /*
     * Failure injection: HWC_TAP_FAIL names ioctls that answer -EIO, so that
     * every error path of the composer can be driven and its fence and
     * descriptor bookkeeping checked (tests/fail/).  The name is the one this
     * tap logs, comma separated, with an optional :N to fail only from the
     * N-th call on.
     */
    if (fail_ioctl(name)) {
        LOG("    injected failure -> -EIO\n");
        errno = EIO;
        return -1;
    }
    return handle_disp_ioctl(cmd, arg);
}

/*
 * Is this descriptor one of the ion allocations this tap handed out?  The
 * harness asks before it accepts a handle: with a tap that answers the
 * gralloc's ION_IOC_SHARE can land in the wrong branch and the handle can carry
 * descriptor 0 (stdin), which looks like a valid fd and is not an ion buffer.
 */
int hwctap_is_ion_fd(int fd) {
    return is_ion_fd(fd) ? 1 : 0;
}

/* the fence tag the log uses, for the harness to print */
int hwctap_fence_tag(int fd, char* buf, int n) {
    if (fd < 0) {
        snprintf(buf, (size_t)n, "%d", fd);
        return 0;
    }
    fence_tag(fd, buf, (size_t)n);
    return 1;
}

int hwctap_fence_signalled(int fd) {
    return fence_signalled(fence_by_fd(fd));
}

/*
 * What the fence bookkeeping looks like from the test's side.  A composer that
 * forgets to close a fence it created leaves a descriptor open, and a composer
 * that hands SurfaceFlinger a fence the driver will never signal leaves a
 * fence that is open and unsignalled for ever; both are visible here.
 */
void hwctap_fence_stats(int* created, int* open_unsignalled, int* open_signalled, int* closed) {
    unsigned i;

    *created = g_fence_created;
    *closed = g_fence_closed;
    *open_unsignalled = 0;
    *open_signalled = 0;
    for (i = 0; i < sizeof(g_fences) / sizeof(g_fences[0]); i++) {
        if (g_fences[i].fd <= 0) continue;
        if (fence_signalled(&g_fences[i]))
            (*open_signalled)++;
        else
            (*open_unsignalled)++;
    }
}

/* The timeline state of a fence, for a test that wants to name it: 1 if it is
 * signalled, 0 if not, -1 if this tap never saw the descriptor. */
int hwctap_fence_state(int fd) {
    struct tap_fence* f = fence_by_fd(fd);

    if (!f) return -1;
    return fence_signalled(f) ? 1 : 0;
}

/* ------------------------------------------------- the blob's own voice */

/*
 * android::BufferedTextOutput is how libbinder's TextOutput prints text into a
 * buffer.  The stock composer ends up here from its buffer-dump path (its
 * GraphicBufferUtil / MTK "dump tunnel", whose service is not there) and never
 * returns: it walks a length that this environment does not bound.  The print
 * is dropped, the same way the call-stack dumps are, and for the same reason -
 * it is the blob describing itself, not composing.  Applied to both sides; the
 * replacement does not call it.
 */
/*
 * libbinder's hex dump helpers (plain C names in this tree's libbinder:
 * stringForIndent / printTypeCode / printHexData).  The stock composer reaches
 * them from its binder debug print and walks a length this environment does not
 * bound, so it never leaves printHexData.  Dropped, like the text print above.
 */
void tap_print_hex_data(int indent, const void* data, unsigned int size) __asm__("printHexData");
void tap_print_hex_data(int indent, const void* data, unsigned int size) {
    static int calls;

    if (calls++ < 4) LOG("log printHexData(%u bytes) dropped\n", size);
    (void)indent;
    (void)data;
}

const char* tap_print_type_code(const void* pc, unsigned int flags,
                                void* out) __asm__("printTypeCode");
const char* tap_print_type_code(const void* pc, unsigned int flags, void* out) {
    (void)pc;
    (void)flags;
    (void)out;
    return "";
}

int tap_buffered_text_print(void* self, const char* str,
                            unsigned int len) __asm__("_ZN7android18BufferedTextOutput5printEPKcj");
int tap_buffered_text_print(void* self, const char* str, unsigned int len) {
    static int calls;

    if (calls++ < 4) LOG("log BufferedTextOutput::print(len=%u) dropped\n", len);
    (void)self;
    (void)str;
    return 0;
}

/*
 * Every error path in the stock blobs calls __android_log_print and then
 * android::CallStack (through MtkMali_DumpCallStack / the "dump call stack"
 * helper).  android::CallStack cannot unwind here - there is no debuggerd and
 * no real target process - and instead of printing a stack it either aborts
 * with std::length_error or, in this blob, spins for ever inside
 * BufferedTextOutput::print.  These entry points are stubbed for both sides:
 * log lines go to the tap log and stack dumps are dropped.  This is a harness
 * substitution, not a claim about the blobs.
 */
int __android_log_print(int prio, const char* tag, const char* fmt, ...);
int tap_disabled_log_print(int prio, const char* tag, const char* fmt, ...) {
    va_list ap;
    char msg[192];
    static int calls;

    msg[0] = 0;
    if (fmt) {
        va_start(ap, fmt);
        vsnprintf(msg, sizeof(msg), fmt, ap);
        va_end(ap);
    }
    if (calls++ > 200) {
        LOG("log: more than 200 lines, the rest is dropped\n");
        return 0;
    }
    LOG("log prio=%d tag=%s: %s\n", prio, tag ? tag : "(null)", msg);
    return 0;
}

int __android_log_vprint(int prio, const char* tag, const char* fmt, __builtin_va_list ap);
int __android_log_vprint(int prio, const char* tag, const char* fmt, __builtin_va_list ap) {
    char msg[192];

    msg[0] = 0;
    if (fmt) vsnprintf(msg, sizeof(msg), fmt, ap);
    LOG("log prio=%d tag=%s: %s\n", prio, tag ? tag : "(null)", msg);
    return 0;
}

/* android::CallStack::CallStack(const char*, int) and its destructor */
void tap_callstack_c1_disabled(void* self, const char* cls, int line);
void tap_callstack_c1_disabled(void* self, const char* cls, int line) {
    LOG("log callstack cls=%s line=%d (unwinding not possible here)\n", cls ? cls : "(null)", line);
    (void)self;
}

void tap_callstack_d1_disabled(void* self);
void tap_callstack_d1_disabled(void* self) {
    (void)self;
}

/* ------------------------------------------------------- missing in this tree */

/*
 * libvcodecdrv.so (pulled in through the blob's dependency graph) imports
 * __pthread_gettid, which this Android 9 system tree's libc does not export
 * any more.  On the phone this only shows up when something forces the whole
 * group to resolve; provide it so the harness can load the stock blob at all.
 * It is not part of the composer.
 */
#include <sys/syscall.h>
int __pthread_gettid(unsigned long t) {
    (void)t;
    return (int)syscall(__NR_gettid);
}
