// SPDX-License-Identifier: Apache-2.0
/*
 * LD_PRELOAD model of the two kernel drivers the camera path talks to: the imgsensor char devices
 * (/dev/kd_camera_hw, /dev/kd_camera_hw_bus2) and the ISP device (/dev/camera-isp).
 *
 * Every call is logged so two runs can be compared. The answers follow the kernel source; AUDIT.md
 * holds the line each one comes from. Values that are properties of the phone rather than of the
 * kernel (chip ids, line/frame length, pixel clock) are taken from the environment, so this file
 * contains no device data.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "camera_isp.h"
#include "camera_sensor.h"
#include <graphics_ion.h>
#include <media_m4u.h>

#define MAX_FDS 32

enum node { NODE_NONE, NODE_SENSOR, NODE_ISP, NODE_ION, NODE_M4U, NODE_ION_SHARE };

struct fakefd {
    int used;
    int node;
    int ref;
    int aux; /* NODE_ION_SHARE: index into g_ion, -1 otherwise */
};

static struct fakefd g_fd[MAX_FDS];
static int g_init;
static FILE *g_log;

/* Defined with the /dev/ion model further down; close() needs it for share fds. */
static void ion_share_fd_closed(int fd);

static int (*real_open)(const char *, int, ...);
static int (*real_openat)(int, const char *, int, ...);
static int (*real_close)(int);
static int (*real_ioctl)(int, int, ...);
static void *(*real_mmap)(void *, size_t, int, int, int, off_t);

/* Kernel state of kd_sensorlist.c: the two driver slots, the socket mask the caller selected, the
 * per-slot sensor state, and the reference counts of the ISP. */
static struct {
    int enabled[2];      /* g_bEnableDriver (kd_sensorlist.c:110) */
    uint32_t socket[2];  /* g_invokeSocketIdx */
    uint32_t index[2];   /* kdSensorList entry */
    uint32_t current;    /* g_CurrentSensorIdx (kd_sensorlist.c:224) */
    int powered;         /* rails on */
    int opened;          /* g_CamHWOpend */
    uint32_t chip_id[2];
    uint32_t line_length[2];
    uint32_t frame_length[2];
    uint32_t pclk[2];
    uint32_t mclk_on;
    uint32_t scenario[2];
    uint32_t shutter[2];
    uint32_t gain[2];
} S;

static int32_t g_isp_ref[CAMERA_ISP_REF_ID_P2_PIPE + 1];
static uint32_t g_isp_pid;
static uint32_t g_isp_wakelock;

/* The register window a client maps. It is ordinary memory here, so a client's stores land in it
 * and the model can read back what the client wrote - the same thing ISP_mmap hands out
 * (camera_isp_D1.c:11261), with none of the hardware behind it. */
static uint8_t *g_regs;
static uint32_t g_regs_len;
static uint8_t g_shadow[CAMERA_ISP_MMAP_REGS_SIZE];
static int g_shadow_valid;

/* ISP_READ_REGISTER does not go through the mapping: it reads ISP_ADDR_CAMINF + Addr, i.e. the
 * physical address ISP_ADDR + Addr, for Addr inside ISP_RANGE and nothing else
 * (camera_isp_D1.c:3386-3413, ISP_ADDR at :225). That aperture overlaps the mapping handed out for
 * 0x15000000, whose window offset 0x4000 is ISP_ADDR - IMGSYS_BASE (:227). So the model keeps one
 * array for the aperture and lets a store through the mapping be read back through the ioctl, which
 * is what the two aliases do on hardware. */
#define EMU_APERTURE_SIZE 0x10000u          /* ISP_RANGE, camera_isp_D1.c:135 */
#define EMU_APERTURE_BASE 0x15004000u       /* ISP_ADDR, :225 */
#define EMU_APERTURE_WINDOW_BIAS 0x4000u    /* ISP_ADDR - IMGSYS_BASE_ADDR, :121, :227 */
static uint32_t g_aperture[EMU_APERTURE_SIZE / 4];

/* What a register reads back as where nothing has been stored. The real ISP answers its own reset
 * value; here the pattern carries the offset, so a dump line taken from the wrong address is visible
 * instead of plausible. */
#define EMU_APERTURE_PATTERN 0xa5000000u

static uint32_t reg_rd(uint32_t offset)
{
    uint32_t v;

    if (offset + 4 > sizeof(g_shadow))
        return 0;
    if (g_regs != NULL && offset + 4 <= g_regs_len)
        memcpy(&v, g_regs + offset, sizeof(v));
    else
        memcpy(&v, g_shadow + offset, sizeof(v));
    return v;
}

static void reg_wr(uint32_t offset, uint32_t value)
{
    if (offset + 4 > sizeof(g_shadow))
        return;
    memcpy(g_shadow + offset, &value, sizeof(value));
    if (g_regs != NULL && offset + 4 <= g_regs_len)
        memcpy(g_regs + offset, &value, sizeof(value));
    /* The same store seen through the read-register aperture. */
    if (offset >= EMU_APERTURE_WINDOW_BIAS &&
        offset + 4 <= EMU_APERTURE_WINDOW_BIAS + EMU_APERTURE_SIZE)
        g_aperture[(offset - EMU_APERTURE_WINDOW_BIAS) / 4] = value;
}

/* The pass-1 ring, one per DMA port, as ISP_RT_BUF_STRUCT holds it (camera_isp_D1.h:594-599). */
#define EMU_RING 16 /* ISP_RT_BUF_SIZE, inc/camera_isp_D1.h:482 */

struct emu_rtbuf {
    uint32_t mem_id;
    uint32_t size;
    uint32_t vaddr;
    uint32_t paddr;
    int filled;
};

static struct {
    int active;
    struct emu_rtbuf buf[EMU_RING];
    int total;
    int empty;
    int read_idx;
} g_ring[CAMERA_ISP_DMA_MAX];

static uint32_t g_frames;

/* The DMA base-address register of each pass-1 port, which the *kernel* programs
 * (camera_isp_D1.c:4195-4214). Anything else in this table is a port this model does not run. */
static uint32_t base_reg_of(uint32_t dma)
{
    switch (dma) {
    case CAMERA_ISP_DMA_IMGO:
        return CAMERA_ISP_REG_IMGO_BASE;
    case CAMERA_ISP_DMA_RRZO:
        return CAMERA_ISP_REG_RRZO_BASE;
    case CAMERA_ISP_DMA_CAMSV_IMGO:
        return CAMERA_ISP_REG_IMGO_SV_BASE;
    default:
        return 0xFFFFFFFFu;
    }
}

static void logline(const char *fmt, ...)
{
    va_list ap;

    if (g_log == NULL)
        g_log = stderr;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
}

static uint32_t env_u32(const char *name, uint32_t fallback)
{
    const char *v = getenv(name);
    char *end = NULL;
    unsigned long parsed;

    if (v == NULL || *v == '\0')
        return fallback;
    parsed = strtoul(v, &end, 0);
    if (end == v)
        return fallback;
    return (uint32_t)parsed;
}

/* Simulates the DMA write of a completed frame. The real kernel never touches the caller's vaddr -
 * the ISP writes through the MVA - but a test that converts pixels needs to see some, so with
 * EMU_FRAME_FILL set the model writes a fixed pattern into the buffer the interrupt completed:
 * RGGB (the arrangement the sensor reports, SENSOR_OUTPUT_FORMAT_RAW_R) with R 0x100, G 0x200,
 * B 0x100 as u16 samples, EMU_FRAME_WIDTH pixels per row (default 640). The values are chosen so
 * the gray-world AWB gains are exactly 2.0/1.0/2.0 and the converted frame is uniform grey. */
static void emu_fill_frame(struct emu_rtbuf *b)
{
    uint32_t width = env_u32("EMU_FRAME_WIDTH", 640);
    uint16_t *px = (uint16_t *)(uintptr_t)b->vaddr;
    uint32_t n = b->size / 2;

    if (width == 0 || b->vaddr == 0)
        return;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t x = i % width, y = i / width;
        int c = ((y & 1u) == 0) ? ((x & 1u) == 0 ? 0 : 1) : ((x & 1u) == 0 ? 1 : 2);

        px[i] = (uint16_t)(c == 1 ? 0x200 : 0x100);
    }
    logline("ISP dma frame filled mva=0x%x pixels=%u", b->paddr, n);
}

static void emu_init(void)
{
    if (g_init)
        return;
    g_init = 1;
    g_log = stderr;
    real_open = (int (*)(const char *, int, ...))dlsym(RTLD_NEXT, "open");
    real_openat = (int (*)(int, const char *, int, ...))dlsym(RTLD_NEXT, "openat");
    real_close = (int (*)(int))dlsym(RTLD_NEXT, "close");
    real_ioctl = (int (*)(int, int, ...))dlsym(RTLD_NEXT, "ioctl");
    real_mmap = (void *(*)(void *, size_t, int, int, int, off_t))dlsym(RTLD_NEXT, "mmap");
    memset(&S, 0, sizeof(S));
    for (int i = 0; i < 2; i++) {
        S.chip_id[i] = env_u32(i == 0 ? "EMU_SENSOR_ID_MAIN" : "EMU_SENSOR_ID_SUB",
                               i == 0 ? 0x0a09u : 0x0a0bu);
        S.line_length[i] = env_u32("EMU_SENSOR_LINE", 806);
        S.frame_length[i] = env_u32("EMU_SENSOR_FRAME", 499);
        S.pclk[i] = env_u32("EMU_SENSOR_PCLK", 12000000);
    }
    for (uint32_t i = 0; i < EMU_APERTURE_SIZE / 4; i++)
        g_aperture[i] = EMU_APERTURE_PATTERN | (i * 4);
}

static struct fakefd *find_fd(int fd)
{
    for (int i = 0; i < MAX_FDS; i++)
        if (g_fd[i].used && g_fd[i].ref == fd)
            return &g_fd[i];
    return NULL;
}

static struct fakefd *alloc_fd(int node)
{
    for (int i = 0; i < MAX_FDS; i++) {
        if (!g_fd[i].used) {
            memset(&g_fd[i], 0, sizeof(g_fd[i]));
            g_fd[i].used = 1;
            g_fd[i].node = node;
            g_fd[i].ref = 200 + i;
            g_fd[i].aux = -1;
            return &g_fd[i];
        }
    }
    return NULL;
}

static int node_for(const char *path)
{
    if (path == NULL)
        return NODE_NONE;
    if (strcmp(path, CAMERA_SENSOR_NODE_MAIN) == 0 || strcmp(path, CAMERA_SENSOR_NODE_SUB2) == 0)
        return NODE_SENSOR;
    if (strcmp(path, CAMERA_ISP_DEV) == 0)
        return NODE_ISP;
    if (strcmp(path, ION_DEVICE_PATH) == 0)
        return NODE_ION;
    if (strcmp(path, MEDIA_M4U_DEVICE) == 0)
        return NODE_M4U;
    return NODE_NONE;
}

static int emu_open_at(int dirfd, const char *path, int flags, mode_t mode)
{
    int node = node_for(path);
    struct fakefd *f;

    emu_init();
    if (node == NODE_NONE) {
        /* A path that is not one of the modelled nodes goes to the real kernel, mode and all: the
         * tools write files through this path, and a dropped mode argument would create them with
         * whatever was on the stack. */
        if (flags & (O_CREAT | O_TMPFILE))
            return real_openat(dirfd, path, flags, mode);
        return dirfd == AT_FDCWD ? real_open(path, flags) : real_openat(dirfd, path, flags);
    }
    if (getenv("EMU_FAIL_SENSOR_OPEN") && node == NODE_SENSOR) {
        logline("open %s flags=%d -> -ENOENT", path, flags);
        errno = ENOENT;
        return -1;
    }
    if (getenv("EMU_FAIL_ISP_OPEN") && node == NODE_ISP) {
        logline("open %s flags=%d -> -ENOENT", path, flags);
        errno = ENOENT;
        return -1;
    }
    f = alloc_fd(node);
    if (f == NULL) {
        errno = EMFILE;
        return -1;
    }
    logline("open %s flags=%d -> fd=%d", path, flags, f->ref);
    return f->ref;
}

int open(const char *path, int flags, ...)
{
    mode_t mode = 0;
    va_list ap;

    if (flags & (O_CREAT | O_TMPFILE)) {
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    return emu_open_at(AT_FDCWD, path, flags, mode);
}

int openat(int dirfd, const char *path, int flags, ...)
{
    mode_t mode = 0;
    va_list ap;

    if (flags & (O_CREAT | O_TMPFILE)) {
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    return emu_open_at(dirfd, path, flags, mode);
}

/* Bionic's fortify wrapper for the two-argument open (libc/bionic/open.cpp). The stock
 * libion.so imports __open_2 rather than open, and libc.so binds the wrapper internally, so
 * without this interposition its /dev/ion open would reach the real kernel and fail. */
int __open_2(const char *path, int flags)
{
    return emu_open_at(AT_FDCWD, path, flags, 0);
}

/* What the client left in the mapped register window. The kernel's own registers must hold what the
 * model wrote (the DMA base address of the last frame), and nothing may have touched the frame
 * counter or the reset register; the rest is the client's. */
static void isp_dump_regs(void)
{
    static const struct {
        uint32_t offset;
        const char *name;
    } named[] = {
        { CAMERA_ISP_REG_TG_VF_CON, "TG_VF_CON" },
        { CAMERA_ISP_REG_TG_GRAB_W, "TG_GRAB_W" },
        { CAMERA_ISP_REG_TG_GRAB_H, "TG_GRAB_H" },
        { CAMERA_ISP_REG_IMGO_BASE, "IMGO_BASE" },
        { CAMERA_ISP_REG_IMGO_FBC, "IMGO_FBC" },
        { CAMERA_ISP_REG_CAM_SW_CTL, "CAM_SW_CTL" },
        { 0x4410u, "TG1_CTL" },
        { CAMERA_ISP_REG_EN1, "EN1" },
        { 0x4028u, "TG1_DATA" },
    };

    for (size_t i = 0; i < sizeof(named) / sizeof(named[0]); i++)
        logline("ISP regs %s=0x%08x", named[i].name, reg_rd(named[i].offset));
}

int close(int fd)
{
    struct fakefd *f;

    emu_init();
    f = find_fd(fd);
    if (f != NULL) {
        logline("close fd=%d node=%d", fd, f->node);
        if (f->node == NODE_ION_SHARE)
            ion_share_fd_closed(f->ref);
        f->used = 0;
        return 0;
    }
    return real_close(fd);
}

/* ---- imgsensor device ---------------------------------------------------- */

static int sensor_slot_for_socket(uint32_t socket)
{
    for (int i = 0; i < 2; i++)
        if (S.enabled[i] && S.socket[i] == socket)
            return i;
    return -1;
}

static int sensor_set_driver(const uint32_t idx[2])
{
    int err = 0;

    for (int i = 0; i < 2; i++) {
        uint32_t socket = (idx[i] >> 16) & 0xFFFF;
        uint32_t index = idx[i] & 0xFFFF;

        S.socket[i] = socket;
        S.index[i] = index;
        logline("SENSOR ioctl SET_DRIVER slot=%d socket=%u index=%u", i, socket, index);
        if (socket == CAMERA_SENSOR_SOCKET_NONE) {
            S.enabled[i] = 0;
            continue;
        }
        /* kdSetDriver rejects an index outside the table with -EIO and silently ignores nothing
         * (kd_sensorlist.c:1117-1127). */
        if (index > 1) {
            err = -EIO;
            continue;
        }
        S.enabled[i] = 1;
    }
    if (err != 0) {
        errno = -err;
        return -1;
    }
    return 0;
}

static void sensor_power(int on)
{
    /* kd_MultiSensorOpen walks the slots from the last one down (kd_sensorlist.c:717) and powers a
     * socket only when its bit is in g_CurrentSensorIdx (:719). */
    for (int i = 1; i >= 0; i--) {
        if (!S.enabled[i] || (S.current & S.socket[i]) == 0)
            continue;
        if (on) {
            logline("SENSOR power socket=%u mclk=%u on VCAMIO=1800000 VCAMA=2800000", S.socket[i],
                    S.mclk_on);
            S.powered = 1;
        } else {
            logline("SENSOR power socket=%u off", S.socket[i]);
            S.powered = 0;
        }
    }
    if (on)
        S.opened = 1;
}

static int sensor_feature(uint32_t socket, uint32_t feature, uint32_t para, uint32_t len_ptr)
{
    int slot = sensor_slot_for_socket(socket);
    uint8_t *buf = (uint8_t *)(uintptr_t)para;
    uint32_t *len = (uint32_t *)(uintptr_t)len_ptr;
    uint32_t len_in = len ? *len : 0;

    logline("SENSOR ioctl FEATURE socket=%u id=%u len_in=%u", socket, feature, len_in);
    if (slot < 0) {
        return (int)CAMERA_SENSOR_ERR_CONNECT;
    }
    switch (feature) {
    case CAMERA_SENSOR_FEATURE_CHECK_SENSOR_ID:
        if (len_in < sizeof(uint32_t)) {
            return (int)CAMERA_SENSOR_ERR_INVALID_PARA;
        }
        {
            /* Another sensor's driver does not find its chip on this socket's i2c address. */
            /* The table entry of the sensor mounted on each socket. Read here and not in emu_init:
             * the first intercepted open can come from libc's own start-up, before the
             * environment is visible to getenv. */
            uint32_t sock_slot = S.socket[slot] == CAMERA_SENSOR_SOCKET_SUB ? 1u : 0u;
            uint32_t mounted = sock_slot ? env_u32("EMU_MOUNTED_SUB", 1u)
                                         : env_u32("EMU_MOUNTED_MAIN", 0u);
            uint32_t id = S.index[slot] == mounted ? S.chip_id[sock_slot] : CAMERA_SENSOR_ID_NONE;

            memcpy(buf, &id, sizeof(uint32_t));
        }
        if (len)
            *len = sizeof(uint32_t);
        return 0;
    case CAMERA_SENSOR_FEATURE_GET_PERIOD: {
        uint16_t v[2];

        if (len_in < sizeof(v)) {
            return (int)CAMERA_SENSOR_ERR_INVALID_PARA;
        }
        v[0] = (uint16_t)S.line_length[slot];
        v[1] = (uint16_t)S.frame_length[slot];
        memcpy(buf, v, sizeof(v));
        if (len)
            *len = sizeof(v);
        return 0;
    }
    case CAMERA_SENSOR_FEATURE_GET_PIXEL_CLOCK:
        if (len_in < sizeof(uint32_t)) {
            return (int)CAMERA_SENSOR_ERR_INVALID_PARA;
        }
        memcpy(buf, &S.pclk[slot], sizeof(uint32_t));
        if (len)
            *len = sizeof(uint32_t);
        return 0;
    case CAMERA_SENSOR_FEATURE_SET_ESHUTTER:
        if (len_in < sizeof(uint32_t)) {
            return (int)CAMERA_SENSOR_ERR_INVALID_PARA;
        }
        memcpy(&S.shutter[slot], buf, sizeof(uint32_t));
        logline("SENSOR shutter socket=%u value=%u", socket, S.shutter[slot]);
        return 0;
    case CAMERA_SENSOR_FEATURE_SET_GAIN:
        if (len_in < sizeof(uint32_t)) {
            return (int)CAMERA_SENSOR_ERR_INVALID_PARA;
        }
        memcpy(&S.gain[slot], buf, sizeof(uint32_t));
        logline("SENSOR gain socket=%u value=%u", socket, S.gain[slot]);
        return 0;
    default:
        /* The driver copies the length back even when a feature is not implemented
         * (kd_sensorlist.c:2093) and returns its own code (:2097). */
        return (int)CAMERA_SENSOR_ERR_NOT_IMPLEMENTED;
    }
}

static int sensor_getinfo2(uint32_t socket, uint32_t info_ptr, uint32_t res_ptr)
{
    int slot = sensor_slot_for_socket(socket);

    /* kd_sensorlist.c:1604-1608 selects the slot; 1 is the main slot and everything else the
     * second one. */
    logline("SENSOR ioctl GETINFO2 socket=%u", socket);
    if (info_ptr == 0 || res_ptr == 0) {
        errno = EFAULT;
        return -1;
    }
    if (slot < 0) {
        return (int)CAMERA_SENSOR_ERR_CONNECT;
    }
    /* The 192-byte info block and the 108-byte resolution block are written by the sensor driver
     * from its mode tables (sp0a09mipi_Sensor.c:862-961); this model fills the fields the tests
     * read and leaves the rest zero, as the driver does (it never writes the resolution struct's
     * tail, see SPEC.md §3.5). */
    {
        uint8_t *info = (uint8_t *)(uintptr_t)info_ptr;
        uint8_t *res = (uint8_t *)(uintptr_t)res_ptr;
        uint32_t w = env_u32("EMU_SENSOR_WIDTH", 640);
        uint32_t h = env_u32("EMU_SENSOR_HEIGHT", 480);

        memset(info, 0, 192);
        memset(res, 0, 108);
        memcpy(res + 0, &((uint16_t){ (uint16_t)w }), 2);
        memcpy(res + 2, &((uint16_t){ (uint16_t)h }), 2);
        memcpy(res + 4, &((uint16_t){ (uint16_t)w }), 2);
        memcpy(res + 6, &((uint16_t){ (uint16_t)h }), 2);
        memcpy(res + 8, &((uint16_t){ (uint16_t)w }), 2);
        memcpy(res + 10, &((uint16_t){ (uint16_t)h }), 2);
    }
    return 0;
    return 0;
}

static int sensor_ioctl(struct fakefd *f, unsigned int cmd, unsigned long arg)
{
    (void)f;
    switch (cmd) {
    case CAMERA_SENSOR_IOCTL_SET_DRIVER: {
        uint32_t idx[2];

        if (arg == 0 || (void *)(uintptr_t)arg == NULL) {
            errno = EFAULT;
            return -1;
        }
        memcpy(idx, (void *)(uintptr_t)arg, sizeof(idx));
        return sensor_set_driver(idx);
    }
    case CAMERA_SENSOR_IOCTL_SET_CURRENT:
        if (arg == 0) {
            errno = EFAULT;
            return -1;
        }
        memcpy(&S.current, (void *)(uintptr_t)arg, sizeof(S.current));
        logline("SENSOR ioctl SET_CURRENT mask=%u", S.current);
        return 0;
    case CAMERA_SENSOR_IOCTL_SET_MCLK: {
        uint8_t mclk[8];

        if (arg == 0) {
            errno = EFAULT;
            return -1;
        }
        memcpy(mclk, (void *)(uintptr_t)arg, sizeof(mclk));
        S.mclk_on = mclk[0];
        logline("SENSOR ioctl SET_MCLK on=%u freq=%u", mclk[0], *(uint32_t *)(mclk + 4));
        return 0;
    }
    case CAMERA_SENSOR_IOCTL_OPEN:
        logline("SENSOR ioctl OPEN current=%u", S.current);
        if (S.current == 0) {
            /* Nothing selected: no rail, no I2C, and still a success
             * (kd_sensorlist.c:719 keeps the loop from doing anything). */
            return 0;
            return 0;
        }
        sensor_power(1);
        return 0;
    case CAMERA_SENSOR_IOCTL_CLOSE:
        logline("SENSOR ioctl CLOSE");
        sensor_power(0);
        S.opened = 0;
        return 0;
    case CAMERA_SENSOR_IOCTL_CHECK_ALIVE:
        logline("SENSOR ioctl CHECK_ALIVE");
        sensor_power(1);
        sensor_power(0);
        return 0;
    case CAMERA_SENSOR_IOCTL_FEATURE: {
        struct camera_sensor_feature feat;

        if (arg == 0) {
            errno = EFAULT;
            return -1;
        }
        memcpy(&feat, (void *)(uintptr_t)arg, sizeof(feat));
        return sensor_feature(feat.invoke_camera, feat.feature_id, feat.para, feat.para_len);
    }
    case CAMERA_SENSOR_IOCTL_CONTROL: {
        struct camera_sensor_control ctl;
        int slot;

        if (arg == 0) {
            errno = EFAULT;
            return -1;
        }
        memcpy(&ctl, (void *)(uintptr_t)arg, sizeof(ctl));
        logline("SENSOR ioctl CONTROL socket=%u scenario=%u", ctl.invoke_camera, ctl.scenario_id);
        if (ctl.image_window == 0 || ctl.sensor_config == 0) {
            errno = EFAULT;
            return -1;
        }
        slot = sensor_slot_for_socket(ctl.invoke_camera);
        if (slot < 0) {
            return (int)CAMERA_SENSOR_ERR_CONNECT;
        }
        if (ctl.scenario_id > CAMERA_SENSOR_SCENARIO_SLIM_VIDEO) {
            return (int)CAMERA_SENSOR_ERR_INVALID_SCENARIO;
        }
        S.scenario[slot] = ctl.scenario_id;
        return 0;
    }
    case CAMERA_SENSOR_IOCTL_GETINFO2: {
        struct camera_sensor_getinfo2 gi;

        if (arg == 0) {
            errno = EFAULT;
            return -1;
        }
        memcpy(&gi, (void *)(uintptr_t)arg, sizeof(gi));
        return sensor_getinfo2(gi.sensor_dev, gi.info, gi.resolution);
    }
    case CAMERA_SENSOR_IOCTL_SOCKET_POS: {
        uint32_t socket, pos;

        if (arg == 0) {
            errno = EFAULT;
            return -1;
        }
        memcpy(&socket, (void *)(uintptr_t)arg, sizeof(socket));
        /* Hard-coded mapping of kd_sensorlist.c:1150-1169. */
        if (socket == CAMERA_SENSOR_SOCKET_MAIN)
            pos = CAMERA_SENSOR_POS_RIGHT;
        else if (socket == CAMERA_SENSOR_SOCKET_MAIN2)
            pos = CAMERA_SENSOR_POS_LEFT;
        else
            pos = CAMERA_SENSOR_POS_NONE;
        memcpy((void *)(uintptr_t)arg, &pos, sizeof(pos));
        logline("SENSOR ioctl SOCKET_POS socket=%u pos=0x%x", socket, pos);
        return 0;
    }
    case CAMERA_SENSOR_IOCTL_GETRESOLUTION2:
        /* Handled only through GETINFO2 in this model; see SPEC.md §3. */
        errno = EINVAL;
        return -1;
    case 0xc06c690au:
        /* _IOWR('i',10,ACDK_SENSOR_RESOLUTION_INFO_STRUCT) has no case in either ioctl switch, so a
         * 32-bit caller never reaches the driver (kd_sensorlist.c:2841-2902). */
        errno = ENOTTY;
        return -1;
    default:
        logline("SENSOR ioctl cmd=0x%08x -> -EPERM", cmd);
        errno = EPERM;
        return -1;
    }
}

/* ---- ISP device --------------------------------------------------------- */

/* The pass-1 buffer ring as ISP_Buf_CTRL_FUNC and ISP_RTBC_ENQUE keep it: an enqueue of an address
 * already in the ring only marks that slot empty again (:4133-4160), a new one appends
 * (:4163-4177), and the base-address register is programmed when the ring holds exactly one empty
 * buffer (:4193-4214). Only an activated port accepts buffers (:5292-5306). */
static int isp_buf_enque(uint32_t dma, const struct camera_isp_rt_buf_info *info)
{
    uint32_t reg;
    int slot = -1;

    if (!g_ring[dma].active) {
        logline("ISP ioctl BUFFER_CTRL dma=%u -> -EFAULT (not activated)", dma);
        errno = EFAULT;
        return -1;
    }
    if (g_ring[dma].total >= EMU_RING) {
        logline("ISP ioctl BUFFER_CTRL dma=%u -> -EFAULT (ring full)", dma);
        errno = EFAULT;
        return -1;
    }
    for (int i = 0; i < g_ring[dma].total; i++) {
        if (g_ring[dma].buf[i].paddr == info->base_paddr) {
            slot = i;
            if (g_ring[dma].buf[i].filled) {
                g_ring[dma].buf[i].filled = 0;
                g_ring[dma].empty++;
            }
            break;
        }
    }
    if (slot < 0) {
        slot = g_ring[dma].total;
        g_ring[dma].buf[slot].mem_id = info->mem_id;
        g_ring[dma].buf[slot].size = info->size;
        g_ring[dma].buf[slot].vaddr = (uint32_t)info->base_vaddr;
        g_ring[dma].buf[slot].paddr = info->base_paddr;
        g_ring[dma].buf[slot].filled = 0;
        g_ring[dma].total++;
        g_ring[dma].empty++;
    }
    logline("ISP ioctl BUFFER_CTRL ENQUE dma=%u slot=%d mva=0x%x size=%u empty=%d", dma, slot,
            info->base_paddr, info->size, g_ring[dma].empty);

    /* The kernel programs the base address itself; this is the whole reason a client does not need
     * to know where the DMA address register lives. */
    if (g_ring[dma].empty == 1) {
        reg = base_reg_of(dma);
        if (reg != 0xFFFFFFFFu) {
            reg_wr(reg, info->base_paddr);
            logline("ISP regs DMA base=0x%x <- mva=0x%x", reg, info->base_paddr);
        }
    }
    return 0;
}

static int isp_buf_deque(uint32_t dma, uint32_t extend)
{
    struct camera_isp_deque_buf out;
    int slot;

    if (extend == 0) {
        logline("ISP ioctl BUFFER_CTRL DEQUE dma=%u -> -EFAULT (no answer buffer)", dma);
        errno = EFAULT;
        return -1;
    }
    memset(&out, 0, sizeof(out));
    if ((reg_rd(CAMERA_ISP_REG_TG_VF_CON) & CAMERA_ISP_TG_VF_EN) == 0) {
        /* With the viewfinder stopped the driver only hands out a buffer that is marked filled and
         * answers -EFAULT otherwise (camera_isp_D1.c:5619-5620, 5829-5849). */
        if (g_ring[dma].empty == g_ring[dma].total || g_ring[dma].total == 0) {
            logline("ISP ioctl BUFFER_CTRL DEQUE dma=%u -> -EFAULT (nothing filled)", dma);
            errno = EFAULT;
            return -1;
        }
        slot = (g_ring[dma].read_idx + g_ring[dma].total - 1) % g_ring[dma].total;
    } else {
        /* Streaming: the count is unconditional and the slot is taken in order, whether or not a
         * frame has finished (camera_isp_D1.c:5625-5632). */
        slot = g_ring[dma].read_idx;
        if (g_ring[dma].total > 0)
            g_ring[dma].read_idx = (g_ring[dma].read_idx + 1) % g_ring[dma].total;
    }
    out.count = 1; /* P1_DEQUE_CNT */
    out.sof_cnt = g_frames;
    out.img_cnt = g_frames;
    out.data[0].mem_id = g_ring[dma].buf[slot].mem_id;
    out.data[0].size = g_ring[dma].buf[slot].size;
    out.data[0].base_vaddr = g_ring[dma].buf[slot].vaddr;
    out.data[0].base_paddr = g_ring[dma].buf[slot].paddr;
    out.data[0].timestamp_s = 0;
    out.data[0].timestamp_us = g_frames * 33333u;
    out.data[0].image.w = env_u32("EMU_SENSOR_WIDTH", 640);
    out.data[0].image.h = env_u32("EMU_SENSOR_HEIGHT", 480);
    out.data[0].image.xsize = env_u32("EMU_SENSOR_XSIZE", 1280);
    out.data[0].image.stride = env_u32("EMU_SENSOR_XSIZE", 1280);
    memcpy((void *)(uintptr_t)extend, &out, sizeof(out));
    logline("ISP ioctl BUFFER_CTRL DEQUE dma=%u slot=%d mva=0x%x ts=%u.%06u", dma, slot,
            out.data[0].base_paddr, out.data[0].timestamp_s, out.data[0].timestamp_us);
    return 0;
}

static int isp_buf_ctrl(struct camera_isp_buffer_ctrl *bc)
{
    switch (bc->ctrl) {
    case CAMERA_ISP_BUF_DMA_EN: {
        uint8_t active[CAMERA_ISP_DMA_MAX];

        if (bc->extend == 0) {
            errno = EFAULT;
            return -1;
        }
        memcpy(active, (void *)(uintptr_t)bc->extend, sizeof(active));
        for (int i = 0; i < CAMERA_ISP_DMA_MAX; i++)
            g_ring[i].active = active[i];
        {
            char ports[64] = "";
            size_t used = 0;

            for (int i = 0; i < CAMERA_ISP_DMA_MAX; i++)
                if (active[i] && used < sizeof(ports) - 8)
                    used += (size_t)snprintf(ports + used, sizeof(ports) - used, "%s%d",
                                             used ? "," : "", i);
            logline("ISP ioctl BUFFER_CTRL DMA_EN active=%s", ports[0] ? ports : "-");
        }
        return 0;
    }
    case CAMERA_ISP_BUF_ENQUE: {
        struct camera_isp_rt_buf_info info;

        if (bc->data == 0) {
            errno = EFAULT;
            return -1;
        }
        memcpy(&info, (void *)(uintptr_t)bc->data, sizeof(info));
        return isp_buf_enque(bc->buf_id, &info);
    }
    case CAMERA_ISP_BUF_DEQUE:
        return isp_buf_deque(bc->buf_id, bc->extend);
    case CAMERA_ISP_BUF_IS_RDY:
    case CAMERA_ISP_BUF_GET_SIZE:
    case CAMERA_ISP_BUF_CLEAR:
    case CAMERA_ISP_BUF_CUR_STATUS:
        logline("ISP ioctl BUFFER_CTRL ctrl=%u dma=%u", bc->ctrl, bc->buf_id);
        return 0;
    default:
        /* The switch has no default arm: a value past ISP_RT_BUF_CTRL_MAX does nothing and the
         * call returns 0 (camera_isp_D1.c:6130-6133). */
        logline("ISP ioctl BUFFER_CTRL ctrl=%u dma=%u (ignored)", bc->ctrl, bc->buf_id);
        return 0;
    }
}

/* The one interrupt this model produces: pass-1 done, which the driver raises from the hardware
 * status register and every waiting user sees in its own status slot (camera_isp_D1.c:9213-9240,
 * 9641-9644). A frame only finishes while the viewfinder runs, and the wait answers -EFAULT on
 * timeout (:8118-8133). */
static int isp_wait_irq(unsigned long arg)
{
    struct camera_isp_wait_irq irq;
    int slot;

    if (arg == 0) {
        errno = EFAULT;
        return -1;
    }
    memcpy(&irq, (void *)(uintptr_t)arg, sizeof(irq));
    logline("ISP ioctl WAIT_IRQ clear=%d type=%u status=0x%x user=%d timeout=%u", irq.clear,
            irq.type, irq.status, irq.user_number, irq.timeout);
    if (irq.user_number == 0) {
        /* Zero routes the ioctl to the v3 argument, which needs a user key and a different
         * structure; this model does not pretend to run it (:9961-9988). */
        logline("ISP ioctl WAIT_IRQ v3 path -> -ENOSYS");
        errno = ENOSYS;
        return -1;
    }
    if ((reg_rd(CAMERA_ISP_REG_TG_VF_CON) & CAMERA_ISP_TG_VF_EN) == 0) {
        logline("ISP ioctl WAIT_IRQ -> -EFAULT (viewfinder stopped)");
        errno = EFAULT;
        return -1;
    }
    if ((irq.status & (CAMERA_ISP_IRQ_P1_PASS1_DONE | CAMERA_ISP_IRQ_P1_SOF1)) == 0) {
        logline("ISP ioctl WAIT_IRQ -> -EFAULT (bit never raised)");
        errno = EFAULT;
        return -1;
    }
    if (getenv("EMU_NO_IRQ") != NULL) {
        logline("ISP ioctl WAIT_IRQ -> -EFAULT (EMU_NO_IRQ)");
        errno = EFAULT;
        return -1;
    }
    if (irq.status & CAMERA_ISP_IRQ_P1_PASS1_DONE) {
        g_frames++;
        slot = g_ring[CAMERA_ISP_DMA_IMGO].read_idx;
        if (g_ring[CAMERA_ISP_DMA_IMGO].total > 0) {
            if (!g_ring[CAMERA_ISP_DMA_IMGO].buf[slot].filled) {
                g_ring[CAMERA_ISP_DMA_IMGO].buf[slot].filled = 1;
                g_ring[CAMERA_ISP_DMA_IMGO].empty--;
                if (getenv("EMU_FRAME_FILL") != NULL)
                    emu_fill_frame(&g_ring[CAMERA_ISP_DMA_IMGO].buf[slot]);
            }
            logline("ISP irq PASS1_DONE frame=%u mva=0x%x", g_frames,
                    g_ring[CAMERA_ISP_DMA_IMGO].buf[slot].paddr);
        } else {
            logline("ISP irq PASS1_DONE frame=%u mva=0x0", g_frames);
        }
    }
    return 0;
}

static int isp_ioctl(unsigned int cmd, unsigned long arg)
{
    switch (cmd) {
    case CAMERA_ISP_IOCTL_REF_CNT: {
        struct camera_isp_ref_cnt rc;

        if (arg == 0) {
            errno = EFAULT;
            return -1;
        }
        memcpy(&rc, (void *)(uintptr_t)arg, sizeof(rc));
        logline("ISP ioctl REF_CNT ctrl=%d id=%d", rc.ctrl, rc.id);
        /* An id outside the enum is -EFAULT (camera_isp_D1.c:4050-4052); an unknown ctrl is a
         * no-op that still reports the count (same switch's default arm at :4012-4018). */
        if (rc.id < 0 || rc.id > CAMERA_ISP_REF_ID_P2_PIPE) {
            errno = EFAULT;
            return -1;
        }
        if (rc.ctrl == CAMERA_ISP_REF_INC)
            g_isp_ref[rc.id]++;
        else if (rc.ctrl == CAMERA_ISP_REF_DEC && g_isp_ref[rc.id] > 0)
            g_isp_ref[rc.id]--;
        if (rc.value) {
            int32_t v = g_isp_ref[rc.id];
            memcpy((void *)(uintptr_t)rc.value, &v, sizeof(v));
        }
        return 0;
    }
    case CAMERA_ISP_IOCTL_SET_USER_PID:
        if (arg == 0) {
            errno = EFAULT;
            return -1;
        }
        memcpy(&g_isp_pid, (void *)(uintptr_t)arg, sizeof(g_isp_pid));
        logline("ISP ioctl SET_USER_PID pid=%u", g_isp_pid);
        return 0;
    case CAMERA_ISP_IOCTL_WAKELOCK:
        if (arg == 0) {
            errno = EFAULT;
            return -1;
        }
        memcpy(&g_isp_wakelock, (void *)(uintptr_t)arg, sizeof(g_isp_wakelock));
        logline("ISP ioctl WAKELOCK on=%u", g_isp_wakelock);
        return 0;
    case CAMERA_ISP_IOCTL_RESET_P1:
    case CAMERA_ISP_IOCTL_RESET_P2:
    case CAMERA_ISP_IOCTL_RESET_CAMSV:
    case CAMERA_ISP_IOCTL_RESET_CAMSV2:
    case CAMERA_ISP_IOCTL_RESET_BUF:
        logline("ISP ioctl RESET unit=%u", (cmd & 0xFF) - CAMERA_ISP_CMD_RESET_CAM_P1);
        return 0;
    case CAMERA_ISP_IOCTL_WRITE_REG:
    case CAMERA_ISP_IOCTL_READ_REG: {
        struct camera_isp_reg_io reg;
        struct {
            uint32_t addr;
            uint32_t val;
        } pair;

        if (arg == 0) {
            errno = EFAULT;
            return -1;
        }
        memcpy(&reg, (void *)(uintptr_t)arg, sizeof(reg));
        logline("ISP ioctl %sREG count=%u data=0x%x",
                cmd == CAMERA_ISP_IOCTL_WRITE_REG ? "WRITE_" : "READ_", reg.count, reg.data);
        /* The kernel kmalloc's the caller's count and writes that many pairs
         * (camera_isp_D1.c:3804-3875); a count of zero is a successful no-op, not an error. */
        if (reg.data == 0) {
            errno = EFAULT;
            return -1;
        }
        /* A read that fails. The real failure modes are a copy_to_user that hits a bad pointer and an
         * address outside ISP_RANGE, which this model answers with 0 instead (:3403-3409); a tool's
         * error path needs one that the ioctl itself refuses. */
        if (cmd == CAMERA_ISP_IOCTL_READ_REG && getenv("EMU_FAIL_READ_REG") != NULL) {
            logline("ISP ioctl READ_REG -> -EFAULT (EMU_FAIL_READ_REG)");
            errno = EFAULT;
            return -1;
        }
        for (uint32_t i = 0; i < reg.count; i++) {
            uint32_t where = reg.data + i * (uint32_t)sizeof(pair);

            memcpy(&pair, (void *)(uintptr_t)where, sizeof(pair));
            if (pair.addr + 4 > EMU_APERTURE_SIZE) {
                /* An address outside ISP_RANGE is logged and answered with 0, and the ioctl still
                 * succeeds (camera_isp_D1.c:3403-3409). */
                logline("ISP %sREG addr=0x%x outside ISP_RANGE",
                        cmd == CAMERA_ISP_IOCTL_WRITE_REG ? "WRITE_" : "READ_", pair.addr);
                pair.val = 0;
            } else if (cmd == CAMERA_ISP_IOCTL_WRITE_REG) {
                g_aperture[pair.addr / 4] = pair.val;
                continue;
            } else if (g_regs != NULL &&
                       pair.addr + EMU_APERTURE_WINDOW_BIAS + 4 <= g_regs_len &&
                       reg_rd(pair.addr + EMU_APERTURE_WINDOW_BIAS) != 0) {
                /* What the client stored through the mapped window is what the register holds. */
                pair.val = reg_rd(pair.addr + EMU_APERTURE_WINDOW_BIAS);
            } else {
                pair.val = g_aperture[pair.addr / 4];
            }
            memcpy((void *)(uintptr_t)(where + 4), &pair.val, sizeof(pair.val));
        }
        return 0;
    }
    case CAMERA_ISP_IOCTL_BUFFER_CTRL: {
        struct camera_isp_buffer_ctrl bc;

        if (arg == 0) {
            errno = EFAULT;
            return -1;
        }
        memcpy(&bc, (void *)(uintptr_t)arg, sizeof(bc));
        return isp_buf_ctrl(&bc);
    }
    case CAMERA_ISP_IOCTL_WAIT_IRQ:
        return isp_wait_irq(arg);
    case CAMERA_ISP_IOCTL_REGISTER_IRQ_KEY: {
        struct camera_isp_user_key key;

        if (arg == 0) {
            errno = EFAULT;
            return -1;
        }
        memcpy(&key, (void *)(uintptr_t)arg, sizeof(key));
        /* One key per name, and never zero: slot 0 is the driver's own (camera_isp_D1.c:7710). */
        key.user_key = 1;
        memcpy((void *)(uintptr_t)arg, &key, sizeof(key));
        logline("ISP ioctl REGISTER_IRQ_KEY key=1");
        return 0;
    }
    case CAMERA_ISP_IOCTL_ED_QUEBUF_CTRL:
        logline("ISP ioctl ED_QUEBUF");
        errno = EINVAL;
        return -1;
    default:
        logline("ISP ioctl cmd=0x%08x -> -ENOIOCTLCMD", cmd);
        errno = ENOTTY;
        return -1;
    }
}

/* ---- /dev/ion and /proc/m4u --------------------------------------------------------------------
 * The model behind the device buffer source (src/hal_bufsrc_ion.c) and the stock libcamdrv.so
 * differential drive. Every answer is checked against the kernel source in AUDIT.md; the
 * citation is repeated at each handler. One record per buffer: the handle with the reference
 * count ion_import/ion_free maintain (ion.c), the share fd, the config ION_MM_CONFIG_BUFFER
 * records (ion_mm_heap.c:764-801), and the MVA ION_SYS_GET_PHYS lazily allocates
 * (ion_mm_heap.c:340-366). Only the multimedia heap is modelled past allocation; the other
 * registered heaps (ion_drv.c:616-641: system_contig id 1, carveout id 2, multimedia id 10)
 * are accepted at ALLOC and refuse the multimedia commands the way the kernel does. */

#define EMU_ION_MAX_BUFS 16

struct emu_ion_buf {
    int used;
    int handle;
    int handle_refs;   /* references on the handle: ALLOC 1, each IMPORT +1, each FREE -1 */
    uint32_t len;
    uint32_t heap_mask;
    uint32_t flags;
    int share_fd;      /* fake fd ref of the open ION_IOC_SHARE, -1 when none or closed */
    int32_t module;    /* eModuleID, -1 until configured (ion_mm_heap.c:346-349) */
    uint32_t security;
    uint32_t coherent;
    uint32_t mva;      /* 0 until the first ION_SYS_GET_PHYS allocates it */
    void *mapping;     /* client VA from mmap on the share fd */
    size_t map_len;
};

static struct emu_ion_buf g_ion[EMU_ION_MAX_BUFS];
static int g_ion_next_handle = 1;
static uint32_t g_ion_next_mva = 0x60000000u;

static struct emu_ion_buf *ion_buf_by_handle(int handle)
{
    for (int i = 0; i < EMU_ION_MAX_BUFS; i++)
        if (g_ion[i].used && g_ion[i].handle == handle && g_ion[i].handle_refs > 0)
            return &g_ion[i];
    return NULL;
}

static struct emu_ion_buf *ion_buf_by_share_fd(int fd)
{
    for (int i = 0; i < EMU_ION_MAX_BUFS; i++)
        if (g_ion[i].used && g_ion[i].share_fd == fd)
            return &g_ion[i];
    return NULL;
}

/* The kernel frees the buffer when the last handle reference and the last dma_buf fd are gone,
 * and the MVA with it (ion_mm_heap.c:279-280). */
static void ion_buf_gc(struct emu_ion_buf *b)
{
    if (b->handle_refs == 0 && b->share_fd < 0 && b->mapping == NULL) {
        logline("ION buffer handle=%d freed, mva=0x%x released", b->handle, b->mva);
        memset(b, 0, sizeof(*b));
        b->share_fd = -1;
        b->module = -1;
    }
}

static void ion_share_fd_closed(int fd)
{
    struct emu_ion_buf *b = ion_buf_by_share_fd(fd);

    if (b) {
        logline("ION share fd=%d closed (handle=%d)", fd, b->handle);
        b->share_fd = -1;
        ion_buf_gc(b);
    }
}

static int ion_alloc_ioctl(unsigned long arg)
{
    struct ion_allocation_data *d = (struct ion_allocation_data *)(uintptr_t)arg;
    struct emu_ion_buf *b = NULL;

    /* ion.c ion_alloc: a zero length is -EINVAL, a mask no registered heap matches is -ENODEV
     * ("buffer is null"). The registered heap ids are 1, 2 and 10 (ion_drv.c:616-641). */
    if (d->len == 0) {
        logline("ION ioctl ALLOC len=0 -> -EINVAL");
        errno = EINVAL;
        return -1;
    }
    if (!(d->heap_id_mask & ((1u << 1) | (1u << 2) | ION_HEAP_MULTIMEDIA_MASK))) {
        logline("ION ioctl ALLOC len=%u heap=0x%x -> -ENODEV (no registered heap matches)",
                d->len, d->heap_id_mask);
        errno = ENODEV;
        return -1;
    }
    for (int i = 0; i < EMU_ION_MAX_BUFS; i++)
        if (!g_ion[i].used) {
            b = &g_ion[i];
            break;
        }
    if (!b) {
        logline("ION ioctl ALLOC len=%u -> -ENOMEM (model full)", d->len);
        errno = ENOMEM;
        return -1;
    }
    memset(b, 0, sizeof(*b));
    b->used = 1;
    b->handle = g_ion_next_handle++;
    b->handle_refs = 1;
    b->len = d->len;
    b->heap_mask = d->heap_id_mask;
    b->flags = d->flags;
    b->share_fd = -1;
    b->module = -1;
    d->handle = b->handle;
    logline("ION ioctl ALLOC len=%u align=%u heap=0x%x flags=0x%x -> handle=%d",
            d->len, d->align, d->heap_id_mask, d->flags, b->handle);
    return 0;
}

static int ion_free_ioctl(unsigned long arg)
{
    struct ion_handle_data *d = (struct ion_handle_data *)(uintptr_t)arg;
    struct emu_ion_buf *b = ion_buf_by_handle(d->handle);

    /* ion.c ion_ioctl ION_IOC_FREE: an unknown handle is -EINVAL. This is also the answer the
     * libion legacy probe gets for handle 0, which is how it tells this kernel from the legacy
     * ABI (ENOTTY). */
    if (!b) {
        logline("ION ioctl FREE handle=%d -> -EINVAL", d->handle);
        errno = EINVAL;
        return -1;
    }
    b->handle_refs--;
    logline("ION ioctl FREE handle=%d refs=%d", d->handle, b->handle_refs);
    ion_buf_gc(b);
    return 0;
}

static int ion_share_ioctl(unsigned long arg)
{
    struct ion_fd_data *d = (struct ion_fd_data *)(uintptr_t)arg;
    struct emu_ion_buf *b = ion_buf_by_handle(d->handle);
    struct fakefd *f;

    if (!b) {
        logline("ION ioctl SHARE handle=%d -> -EINVAL", d->handle);
        errno = EINVAL;
        return -1;
    }
    f = alloc_fd(NODE_ION_SHARE);
    if (!f) {
        errno = EMFILE;
        return -1;
    }
    f->aux = (int)(b - g_ion);
    b->share_fd = f->ref;
    d->fd = f->ref;
    logline("ION ioctl SHARE handle=%d -> fd=%d", d->handle, f->ref);
    return 0;
}

static int ion_import_ioctl(unsigned long arg)
{
    struct ion_fd_data *d = (struct ion_fd_data *)(uintptr_t)arg;
    struct emu_ion_buf *b = ion_buf_by_share_fd(d->fd);

    /* ion.c ion_import_dma_buf: if a handle exists for this buffer just take a reference to it;
     * otherwise mint a new one for the same dma_buf. */
    if (!b) {
        logline("ION ioctl IMPORT fd=%d -> -EINVAL (not a dma-buf)", d->fd);
        errno = EINVAL;
        return -1;
    }
    if (b->handle_refs == 0)
        b->handle = g_ion_next_handle++;
    b->handle_refs++;
    d->handle = b->handle;
    logline("ION ioctl IMPORT fd=%d -> handle=%d refs=%d", d->fd, b->handle, b->handle_refs);
    return 0;
}

static int ion_custom_mm(unsigned long arg)
{
    ion_mm_data_t *mm = (ion_mm_data_t *)(uintptr_t)arg;

    switch (mm->mm_cmd) {
    case ION_MM_CONFIG_BUFFER: {
        struct emu_ion_buf *b;
        int32_t handle = mm->config_buffer_param.handle;

        /* ion_mm_heap.c:755-828: handle 0 is -EFAULT, an unknown handle -EINVAL; while the MVA
         * does not exist the config is (re)recorded, once it exists a different
         * security/coherent is refused with -ION_ERROR_CONFIG_LOCKED, returned raw. */
        if (handle == 0) {
            logline("ION ioctl CUSTOM mm=CONFIG_BUFFER handle=0 -> -EFAULT");
            errno = EFAULT;
            return -1;
        }
        b = ion_buf_by_handle(handle);
        if (!b) {
            logline("ION ioctl CUSTOM mm=CONFIG_BUFFER handle=%d -> -EINVAL", handle);
            errno = EINVAL;
            return -1;
        }
        if (!(b->heap_mask & ION_HEAP_MULTIMEDIA_MASK)) {
            /* ion_mm_heap.c:820-823: not a multimedia/FB heap, logged and answered 0. */
            logline("ION ioctl CUSTOM mm=CONFIG_BUFFER handle=%d -> 0 (not a multimedia heap)",
                    handle);
            return 0;
        }
        if (b->mva == 0) {
            b->module = mm->config_buffer_param.eModuleID;
            b->security = mm->config_buffer_param.security;
            b->coherent = mm->config_buffer_param.coherent;
            logline("ION ioctl CUSTOM mm=CONFIG_BUFFER handle=%d module=%d sec=%u coh=%u",
                    handle, b->module, b->security, b->coherent);
            return 0;
        }
        if (b->security != mm->config_buffer_param.security ||
            b->coherent != mm->config_buffer_param.coherent) {
            logline("ION ioctl CUSTOM mm=CONFIG_BUFFER handle=%d -> -0x10000 (config locked)",
                    handle);
            return -ION_ERROR_CONFIG_LOCKED;
        }
        logline("ION ioctl CUSTOM mm=CONFIG_BUFFER handle=%d -> 0 (same sec/coh, MVA exists)",
                handle);
        return 0;
    }
    default:
        /* ion_mm_heap.c:989-991: an unknown mm_cmd is -EFAULT. */
        logline("ION ioctl CUSTOM mm_cmd=%u -> -EFAULT (unmodelled)", mm->mm_cmd);
        errno = EFAULT;
        return -1;
    }
}

static int ion_custom_sys(unsigned long arg)
{
    ion_sys_data_t *sys = (ion_sys_data_t *)(uintptr_t)arg;

    switch (sys->sys_cmd) {
    case ION_SYS_CACHE_SYNC: {
        struct emu_ion_buf *b = ion_buf_by_handle(sys->cache_sync_param.handle);

        /* ion_drv.c:120-134: an unknown handle is -EINVAL. For the by-handle sync types the
         * kernel walks the buffer's pages through its own mapping and ignores the user va
         * (ion_drv.c:137-199); the _USE_VA types use the user address instead - the variants
         * that crashed the phone kernel, never sent here. */
        if (!b) {
            logline("ION ioctl CUSTOM sys=CACHE_SYNC handle=%d -> -EINVAL",
                    sys->cache_sync_param.handle);
            errno = EINVAL;
            return -1;
        }
        logline("ION ioctl CUSTOM sys=CACHE_SYNC handle=%d va=0x%x size=%u type=%u",
                b->handle, (uint32_t)(uintptr_t)sys->cache_sync_param.va,
                sys->cache_sync_param.size, sys->cache_sync_param.sync_type);
        return 0;
    }
    case ION_SYS_GET_PHYS: {
        struct emu_ion_buf *b = ion_buf_by_handle(sys->get_phys_param.handle);

        /* ion_drv.c:432-455 + ion_mm_heap.c:340-366: an unknown handle is -EINVAL; a buffer
         * that was never configured (eModuleID == -1) fails ion_phys and the answer is
         * -EFAULT with phy_addr/len zeroed; otherwise the MVA is allocated lazily on the
         * first call and returned ever after, with len = the buffer size. */
        if (!b) {
            logline("ION ioctl CUSTOM sys=GET_PHYS handle=%d -> -EINVAL",
                    sys->get_phys_param.handle);
            errno = EINVAL;
            return -1;
        }
        if (b->module == -1 || !(b->heap_mask & ION_HEAP_MULTIMEDIA_MASK)) {
            sys->get_phys_param.phy_addr = 0;
            sys->get_phys_param.len = 0;
            logline("ION ioctl CUSTOM sys=GET_PHYS handle=%d -> -EFAULT (not configured)",
                    b->handle);
            errno = EFAULT;
            return -1;
        }
        if (b->mva == 0) {
            b->mva = g_ion_next_mva;
            g_ion_next_mva += (b->len + 0xFFFu) & ~0xFFFu;
            logline("ION ioctl CUSTOM sys=GET_PHYS handle=%d module=%d -> mva=0x%x (allocated)",
                    b->handle, b->module, b->mva);
        } else {
            logline("ION ioctl CUSTOM sys=GET_PHYS handle=%d -> mva=0x%x", b->handle, b->mva);
        }
        sys->get_phys_param.phy_addr = b->mva;
        sys->get_phys_param.len = b->len;
        return 0;
    }
    case ION_SYS_SET_CLIENT_NAME:
        /* ion_drv.c:458-460: always answered 0; the name lands in the debugfs listing. */
        logline("ION client name '%.16s'", sys->client_name_param.name);
        return 0;
    default:
        /* ion_drv.c:487-489: an unknown sys_cmd is -EFAULT. */
        logline("ION ioctl CUSTOM sys_cmd=%u -> -EFAULT (unmodelled)", sys->sys_cmd);
        errno = EFAULT;
        return -1;
    }
}

static int ion_ioctl(struct fakefd *f, unsigned int cmd, unsigned long arg)
{
    (void)f;
    switch (cmd) {
    case ION_IOC_ALLOC:
        return ion_alloc_ioctl(arg);
    case ION_IOC_FREE:
        return ion_free_ioctl(arg);
    case ION_IOC_SHARE:
        return ion_share_ioctl(arg);
    case ION_IOC_IMPORT:
        return ion_import_ioctl(arg);
    case ION_IOC_CUSTOM: {
        struct ion_custom_data *d = (struct ion_custom_data *)(uintptr_t)arg;

        if (d->cmd == ION_CMD_MULTIMEDIA)
            return ion_custom_mm((unsigned long)(uintptr_t)d->arg);
        if (d->cmd == ION_CMD_SYSTEM)
            return ion_custom_sys((unsigned long)(uintptr_t)d->arg);
        logline("ION ioctl CUSTOM cmd=%u -> -EFAULT (unmodelled)", d->cmd);
        errno = EFAULT;
        return -1;
    }
    default:
        /* ION_IOC_MAP / ION_IOC_SYNC and anything else: not modelled; the kernel would answer
         * them, nothing in the camera path sends them (AUDIT.md lists the gap). */
        logline("ION ioctl cmd=0x%x -> -ENOTTY (unmodelled)", cmd);
        errno = ENOTTY;
        return -1;
    }
}

static int m4u_ioctl(unsigned int cmd, unsigned long arg)
{
    if (cmd == MEDIA_M4U_T_CONFIG_PORT) {
        M4U_PORT_STRUCT port;

        /* m4u.c:2073-2083 copies the 24-byte struct; m4u_config_port (m4u_hw.c:1229-1267)
         * writes the SMI_LARB_MMU_EN bit from Virtuality and returns 0 unconditionally - it
         * does not validate the port id on this path. */
        memcpy(&port, (void *)(uintptr_t)arg, sizeof(port));
        logline("M4U ioctl CONFIG_PORT port=%d virt=%u sec=%u domain=%u dist=%u dir=%u",
                port.ePortID, port.Virtuality, port.Security, port.domain, port.Distance,
                port.Direction);
        return 0;
    }
    logline("M4U ioctl cmd=0x%x -> -ENOTTY (unmodelled)", cmd);
    errno = ENOTTY;
    return -1;
}

int ioctl(int fd, int request, ...)
{
    va_list ap;
    unsigned long arg;
    struct fakefd *f;
    int ret;

    va_start(ap, request);
    arg = va_arg(ap, unsigned long);
    va_end(ap);
    emu_init();
    f = find_fd(fd);
    if (f == NULL)
        return real_ioctl(fd, request, arg);
    if (f->node == NODE_SENSOR)
        ret = sensor_ioctl(f, (unsigned int)request, arg);
    else if (f->node == NODE_ISP)
        ret = isp_ioctl((unsigned int)request, arg);
    else if (f->node == NODE_ION)
        ret = ion_ioctl(f, (unsigned int)request, arg);
    else if (f->node == NODE_M4U)
        ret = m4u_ioctl((unsigned int)request, arg);
    else {
        /* A share fd is a dma_buf: the camera path never ioctls it. */
        logline("ION share fd=%d ioctl cmd=0x%x -> -ENOTTY", fd, request);
        errno = ENOTTY;
        ret = -1;
    }
    return ret;
}

/* The register windows. ISP_mmap reads the offset as a physical address and admits only its
 * whitelist, with a length limit each (camera_isp_D1.c:11261-11336); the sensor node has no mmap at
 * all (kd_sensorlist.c:2986-2994), which is why every mapping has to come through the ISP device.
 * The model hands back anonymous memory: the client's stores land there and isp_dump_regs reads
 * them back, but no hardware is behind it. */
static int isp_window_admits(uint32_t phys, uint32_t length)
{
    struct {
        uint32_t addr;
        uint32_t range;
    } window[] = {
        { CAMERA_ISP_MMAP_REGS_OFFSET, CAMERA_ISP_MMAP_REGS_SIZE },
        { CAMERA_ISP_MMAP_SENINF_OFFSET, CAMERA_ISP_MMAP_SENINF_SIZE },
        { CAMERA_ISP_MMAP_PLL_OFFSET, CAMERA_ISP_MMAP_PLL_SIZE },
        { CAMERA_ISP_MMAP_MIPIRX_CONFIG_OFFSET, CAMERA_ISP_MMAP_MIPIRX_CONFIG_SIZE },
        { CAMERA_ISP_MMAP_MIPIRX_ANALOG_OFFSET, CAMERA_ISP_MMAP_MIPIRX_ANALOG_SIZE },
        { CAMERA_ISP_MMAP_GPIO_OFFSET, CAMERA_ISP_MMAP_GPIO_SIZE },
    };

    for (size_t i = 0; i < sizeof(window) / sizeof(window[0]); i++)
        if (window[i].addr == phys)
            return length <= window[i].range;
    return 0;
}

void *mmap(void *addr, size_t length, int prot, int flags, int fd, off_t offset)
{
    struct fakefd *f;
    void *m;

    emu_init();
    f = find_fd(fd);
    if (f == NULL)
        return real_mmap(addr, length, prot, flags, fd, offset);
    if (f->node == NODE_SENSOR) {
        logline("SENSOR mmap len=0x%lx phys=0x%lx -> -ENODEV", (unsigned long)length,
                (unsigned long)offset);
        errno = ENODEV;
        return MAP_FAILED;
    }
    if (f->node == NODE_ION_SHARE) {
        /* dma_buf mmap: the client maps the buffer the share fd stands for. The model hands
         * back anonymous memory and records the mapping so munmap and the buffer GC can see
         * it; there is no hardware behind it. */
        struct emu_ion_buf *b = &g_ion[f->aux];
        void *m = real_mmap(NULL, length, prot, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

        if (m == MAP_FAILED)
            return MAP_FAILED;
        b->mapping = m;
        b->map_len = length;
        logline("ION mmap share_fd=%d len=0x%lx prot=%d -> va=%p", fd, (unsigned long)length,
                prot, m);
        return m;
    }
    if (f->node == NODE_ION || f->node == NODE_M4U) {
        /* Neither /dev/ion nor /proc/m4u admits a direct mmap; buffers are mapped through
         * the share fd (ION_IOC_MAP is not modelled, AUDIT.md). */
        logline("node=%d mmap len=0x%lx -> -ENODEV", f->node, (unsigned long)length);
        errno = ENODEV;
        return MAP_FAILED;
    }
    if (!isp_window_admits((uint32_t)offset, (uint32_t)length)) {
        logline("ISP mmap len=0x%lx phys=0x%lx -> -EAGAIN (not a window)", (unsigned long)length,
                (unsigned long)offset);
        errno = EAGAIN;
        return MAP_FAILED;
    }
    /* The model adds PROT_WRITE to whatever was asked for: it has to fill the window with a pattern,
     * and it cannot enforce a protection a client would feel anyway (a real mapping of an uncached
     * register page fails a store only because the hardware bus does). The protection the client asked
     * for is logged, so a test can still see that a tool mapped the window read only. */
    m = real_mmap(NULL, length, prot | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (m == MAP_FAILED)
        return MAP_FAILED;
    if ((uint32_t)offset == CAMERA_ISP_MMAP_REGS_OFFSET) {
        g_regs = m;
        g_regs_len = (uint32_t)length;
    } else {
        /* The other windows are registers as well. This model has no hardware behind them, so it
         * fills them with a pattern that carries the physical address of each word; a dump line
         * taken from the wrong offset then reads as a mismatch instead of as a plausible zero. */
        for (uint32_t i = 0; i + 4 <= (uint32_t)length; i += 4) {
            uint32_t v = 0xb1000000u | (((uint32_t)offset + i) & 0xFFFFu);

            memcpy((uint8_t *)m + i, &v, sizeof(v));
        }
    }
    logline("ISP mmap len=0x%lx phys=0x%lx prot=%d -> ok", (unsigned long)length, (unsigned long)offset,
            prot);
    return m;
}

/* The client drops the window. The model copies what it left into its own shadow first, so the
 * digest can still be printed after the mapping is gone. */
int munmap(void *addr, size_t length)
{
    int (*real_munmap)(void *, size_t);

    emu_init();
    for (int i = 0; i < EMU_ION_MAX_BUFS; i++) {
        if (g_ion[i].used && g_ion[i].mapping == addr) {
            logline("ION munmap va=%p len=0x%lx (handle=%d)", addr, (unsigned long)length,
                    g_ion[i].handle);
            g_ion[i].mapping = NULL;
            g_ion[i].map_len = 0;
            ion_buf_gc(&g_ion[i]);
            break;
        }
    }
    if (g_regs != NULL && (uint8_t *)addr == g_regs) {
        uint32_t copy = g_regs_len < sizeof(g_shadow) ? g_regs_len : (uint32_t)sizeof(g_shadow);

        memcpy(g_shadow, g_regs, copy);
        g_shadow_valid = 1;
        logline("ISP munmap len=0x%lx", (unsigned long)length);
        isp_dump_regs();
        g_regs = NULL;
        g_regs_len = 0;
    }
    real_munmap = (int (*)(void *, size_t))dlsym(RTLD_NEXT, "munmap");
    return real_munmap(addr, length);
}
