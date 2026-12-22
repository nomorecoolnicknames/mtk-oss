// SPDX-License-Identifier: Apache-2.0
/*
 * LD_PRELOAD model of the kernel interfaces the media libraries touch:
 * /proc/m4u, /dev/MTK_SMI, the EMI BWL sysfs attributes and the Android
 * property used by m4u_config_mau. Every call is logged so stock and
 * replacement traces can be compared; the model's answers are checked by
 * tests/answers.c against the kernel ABI in platform/mt6735-k3.18/media*.h.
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
#include <unistd.h>

#include "media_bwc.h"
#include "media_m4u.h"

#define MAX_FDS 64
enum node { NODE_NONE, NODE_M4U, NODE_SMI, NODE_DDR, NODE_MEMBW };

struct fakefd {
    int used;
    int node;
    int ref;
    int pos;
    int bufcap;
    char buf[256];
};

static struct fakefd g_fd[MAX_FDS];
static int g_log_ready;
static FILE* g_log;
static char** g_env;
extern char** environ;

static int (*real_open)(const char*, int, ...);
static int (*real_openat)(int, const char*, int, ...);
static int (*real_close)(int);
static int (*real_ioctl)(int, unsigned long, ...);
static ssize_t (*real_read)(int, void*, size_t);
static ssize_t (*real_write)(int, const void*, size_t);
static int (*real_fsync)(int);

/* Kernel state g_smi_bwc_mm_info (smi_common.c:274-278). */
static MTK_SMI_BWC_MM_INFO g_mm_info;

struct m4u_alloc {
    int used;
    int port;
    uint32_t mva;
    uint32_t va;
    uint32_t size;
    uint32_t prot;
    uint32_t flags;
};
static struct m4u_alloc g_m4u_alloc[64];
static uint32_t g_next_mva = 0x10000000u;
static int g_mmdvfs_scen_voltage[MEDIA_MMDVFS_SCEN_COUNT];
static int g_mmdvfs_current_step; /* MMDVFS_VOLTAGE_LOW */
static int g_env_ready;

#ifdef MEDIA_MMDVFS_V2_MODEL
/* MMDVFS v2 model state (mmdvfs_mgr_v2.c, MMDVFS_O1 build); the model
 * functions below emulate_smi document the simplifications. */
static int g_v2_scen_voltage[MEDIA_MMDVFS_SCEN_COUNT];
static int g_v2_current_step;
static int g_v2_current_mmsys_clk;
static int g_v2_is_lpddr4;
static unsigned int g_v2_last_sensor_size;
static unsigned int g_v2_last_sensor_fps;
static unsigned int g_v2_last_camera_mode;
static unsigned int g_v2_concurrency;
/* SMI global concurrency table, smi_common.c:1547-1564. */
static unsigned int g_smi_concurrency_cnt[MEDIA_SMI_BWC_SCEN_CNT];
#endif

#ifdef MEDIA_MMDVFS_D2_MODEL
/* g_mmdvfs_cmd of mmdvfs_mgr.c: the values of the last SET. */
static unsigned int g_d2_last_sensor_size;
static unsigned int g_d2_last_sensor_fps;
static unsigned int g_d2_last_camera_mode;
#endif

static void logline(const char* fmt, ...) {
    va_list ap;
    if (!g_log) g_log = stderr;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
}

static void env_init(void) {
    if (g_env_ready) return;
    g_env = environ;
    g_env_ready = 1;
    g_log = stderr;
    memset(&g_mm_info, 0, sizeof(g_mm_info));
    g_mm_info.hw_ovl_limit = MEDIA_BWC_DEFAULT_HW_OVL_LIMIT;
    g_next_mva = 0x10000000u;
    memset(g_m4u_alloc, 0, sizeof(g_m4u_alloc));
    memset(g_mmdvfs_scen_voltage, 0, sizeof(g_mmdvfs_scen_voltage));
    g_mmdvfs_current_step = 0;
#ifdef MEDIA_MMDVFS_V2_MODEL
    /* mmdvfs_init, mmdvfs_mgr_v2.c:1436-1452 (MMDVFS_O1): every scenario
     * starts at DEFAULT_STEP and the current step at the default step;
     * current_mmsys_clk starts at MEDIUM (v2.c:126). mmdvfs_init_ddr
     * (v2.c:1422-1431) maps the DDR type: LPDDR3 -> is_lpddr4 = 0,
     * anything else -> 1; the emu takes the type from the same fixture as
     * the ddr_type sysfs file. g_mmdvfs_cmd is zero-initialized. */
    for (int i = 0; i < MEDIA_MMDVFS_SCEN_COUNT; i++)
        g_v2_scen_voltage[i] = MEDIA_MMDVFS_VOLTAGE_DEFAULT_STEP;
    {
        const char* ddr = getenv("EMU_DDR_TYPE");
        if (!ddr) ddr = MEDIA_BWC_DDR_DEFAULT;
        g_v2_is_lpddr4 = strncmp(ddr, "LPDDR3", 6) != 0;
    }
    g_v2_current_step = g_v2_is_lpddr4 ? MEDIA_MMDVFS_VOLTAGE_LOW_LOW : MEDIA_MMDVFS_VOLTAGE_LOW;
    g_v2_current_mmsys_clk = MEDIA_MMSYS_CLK_MEDIUM;
    g_v2_last_sensor_size = 0;
    g_v2_last_sensor_fps = 0;
    g_v2_last_camera_mode = 0;
    g_v2_concurrency = 0;
    memset(g_smi_concurrency_cnt, 0, sizeof(g_smi_concurrency_cnt));
#endif
}

static void emu_init(void) {
    if (g_log_ready) return;
    g_log_ready = 1;
    real_open = (int (*)(const char*, int, ...))dlsym(RTLD_NEXT, "open");
    real_openat = (int (*)(int, const char*, int, ...))dlsym(RTLD_NEXT, "openat");
    real_close = (int (*)(int))dlsym(RTLD_NEXT, "close");
    real_ioctl = (int (*)(int, unsigned long, ...))dlsym(RTLD_NEXT, "ioctl");
    real_read = (ssize_t(*)(int, void*, size_t))dlsym(RTLD_NEXT, "read");
    real_write = (ssize_t(*)(int, const void*, size_t))dlsym(RTLD_NEXT, "write");
    real_fsync = (int (*)(int))dlsym(RTLD_NEXT, "fsync");
}

static struct fakefd* find_fd(int fd) {
    for (int i = 0; i < MAX_FDS; i++)
        if (g_fd[i].used && g_fd[i].ref == fd) return &g_fd[i];
    return NULL;
}

static struct fakefd* alloc_fd(int node) {
    for (int i = 0; i < MAX_FDS; i++) {
        if (!g_fd[i].used) {
            memset(&g_fd[i], 0, sizeof(g_fd[i]));
            g_fd[i].used = 1;
            g_fd[i].node = node;
            g_fd[i].ref = 300 + i;
            return &g_fd[i];
        }
    }
    return NULL;
}

static int open_node(const char* path, int flags) {
    if (!path) return -1;
    env_init();
    if (!strcmp(path, MEDIA_M4U_DEVICE)) {
        struct fakefd* f = alloc_fd(NODE_M4U);
        if (!f) return -1;
        if (getenv("EMU_M4U_FAIL_OPEN")) {
            f->used = 0;
            errno = ENODEV;
            logline("open %s flags=%d -> -1", path, flags);
            return -1;
        }
        logline("open %s flags=%d -> fd=%d", path, flags, f->ref);
        return f->ref;
    }
    if (!strcmp(path, MEDIA_BWC_SMI_DEVICE)) {
        if (getenv("EMU_FAIL_SMI_OPEN")) {
            errno = ENOENT;
            logline("open %s flags=%d -> -1", path, flags);
            return -1;
        }
        struct fakefd* f = alloc_fd(NODE_SMI);
        if (!f) return -1;
        logline("open %s flags=%d -> fd=%d", path, flags, f->ref);
        return f->ref;
    }
    if (!strcmp(path, MEDIA_BWC_DDR_TYPE_PATH)) {
        if (getenv("EMU_FAIL_DDR_OPEN")) {
            errno = ENOENT;
            logline("open %s flags=%d -> -1", path, flags);
            return -1;
        }
        struct fakefd* f = alloc_fd(NODE_DDR);
        if (!f) return -1;
        const char* v = getenv("EMU_DDR_TYPE");
        if (!v) v = MEDIA_BWC_DDR_DEFAULT;
        snprintf(f->buf, sizeof(f->buf), "%s\n", v);
        f->pos = 0;
        f->bufcap = (int)strlen(f->buf);
        logline("open %s flags=%d -> fd=%d", path, flags, f->ref);
        return f->ref;
    }
    if (!strcmp(path, MEDIA_BWC_EMI_SCENARIO_PATH)) {
        struct fakefd* f = alloc_fd(NODE_MEMBW);
        if (!f) return -1;
        f->bufcap = 0;
        if (getenv("EMU_FAIL_MEMBW_OPEN")) {
            f->used = 0;
            errno = ENOENT;
            logline("open %s flags=%d -> -1", path, flags);
            return -1;
        }
        logline("open %s flags=%d -> fd=%d", path, flags, f->ref);
        return f->ref;
    }
    return -1;
}

int __open_2(const char* path, int flags);
int __open_2(const char* path, int flags) {
    int r = open_node(path, flags);
    if (r >= 0) return r;
    emu_init();
    return real_open(path, flags, 0);
}

int open(const char* path, int flags, ...) {
    mode_t m = 0;
    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        m = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    int r = open_node(path, flags);
    if (r >= 0) return r;
    emu_init();
    return real_open(path, flags, m);
}

int open64(const char* path, int flags, ...) {
    mode_t m = 0;
    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        m = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    int r = open_node(path, flags);
    if (r >= 0) return r;
    emu_init();
    return real_open(path, flags, m);
}

int openat(int dirfd, const char* path, int flags, ...) {
    mode_t m = 0;
    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        m = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    if (dirfd == AT_FDCWD) {
        int r = open_node(path, flags);
        if (r >= 0) return r;
    }
    emu_init();
    return real_openat(dirfd, path, flags, m);
}

int close(int fd) {
    struct fakefd* f = find_fd(fd);
    if (f) {
        logline("close fd=%d", fd);
        f->used = 0;
        return 0;
    }
    emu_init();
    return real_close(fd);
}

ssize_t read(int fd, void* buf, size_t count) {
    emu_init();
    struct fakefd* f = find_fd(fd);
    if (!f) return real_read(fd, buf, count);
    if (f->node == NODE_DDR) {
        int avail = f->bufcap - f->pos;
        int n = avail > 0 ? (int)((size_t)avail < count ? (size_t)avail : count) : 0;
        if (n > 0) memcpy(buf, f->buf + f->pos, n);
        if (n > 0) f->pos += n;
        logline("read fd=%d n=%d -> %d byte=%02x", fd, (int)count, n,
                n > 0 ? ((unsigned char*)buf)[0] : 0);
        return n;
    }
    logline("read fd=%d n=%d -> -1 (EINVAL)", fd, (int)count);
    errno = EINVAL;
    return -1;
}

ssize_t write(int fd, const void* buf, size_t count) {
    emu_init();
    struct fakefd* f = find_fd(fd);
    if (!f) return real_write(fd, buf, count);
    if (f->node == NODE_MEMBW) {
        int n = count < 250 ? (int)count : 250;
        memcpy(f->buf, buf, n);
        f->buf[n] = 0;
        f->bufcap = n;
        logline("write fd=%d len=%d data=\"%s\" -> %d", fd, (int)count, f->buf, (int)count);
        return (ssize_t)count;
    }
    logline("write fd=%d len=%d -> -1 (EINVAL)", fd, (int)count);
    errno = EINVAL;
    return -1;
}

#ifdef MEDIA_BWC_FORTIFY_SYSCALL_WRAPPERS
/* The MT6757 stock libraries call the fortified __read_chk/__write_chk,
 * and the phone's libc implements them with an internal tail call that
 * bypasses LD_PRELOAD interposition of read/write (stock libc.so
 * __write_chk at 0x50cac branches to the internal 0x75200; the MT6735
 * stock libraries call read/write directly). Interpose the chk variants
 * here so the stock trace sees the same emulated operations as the
 * replacement. The fortify check aborts like bionic's __fortify_chk_fail;
 * the stock libraries always pass destlen = (size_t)-1, so it never
 * fires in the tests. */
ssize_t __write_chk(int fd, const void* buf, size_t count, size_t destlen) {
    if (count > destlen) abort();
    return write(fd, buf, count);
}

ssize_t __read_chk(int fd, void* buf, size_t count, size_t destlen) {
    if (count > destlen) abort();
    return read(fd, buf, count);
}
#endif /* MEDIA_BWC_FORTIFY_SYSCALL_WRAPPERS */

int fsync(int fd) {
    emu_init();
    env_init();
    if (find_fd(fd)) {
        logline("fsync fd=%d -> 0", fd);
        return 0;
    }
    int r = real_fsync(fd);
    logline("fsync fd=%d -> %d", fd, r);
    return r;
}

int property_get(const char* key, char* value, const char* default_value) {
    env_init();
    const char* v = NULL;
    if (key && !strcmp(key, MEDIA_M4U_MAU_ENABLE_PROPERTY))
        v = getenv("EMU_PROP_MTK_M4U_MAU_ENABLE");
    if (!v) v = default_value ? default_value : "";
    if (value) strcpy(value, v);
    logline("property_get \"%s\" -> \"%s\"", key ? key : "", v);
    return (int)strlen(v);
}

static long emulate_m4u(unsigned long cmd, void* arg) {
    uint8_t* p = arg;
#ifdef MEDIA_M4U_KERNEL_CHECKS_PORT
    /* The port id is the first member of every one of these structures. */
    if (cmd == MEDIA_M4U_T_POWER_ON || cmd == MEDIA_M4U_T_POWER_OFF ||
        cmd == MEDIA_M4U_T_DUMP_INFO || cmd == MEDIA_M4U_T_ALLOC_MVA ||
        cmd == MEDIA_M4U_T_DEALLOC_MVA || cmd == MEDIA_M4U_T_CACHE_SYNC ||
        cmd == MEDIA_M4U_T_DMA_OP || cmd == MEDIA_M4U_T_CONFIG_PORT) {
        int port = *(int*)arg;
        if (port < 0 || port >= MEDIA_M4U_PORT_UNKNOWN) {
            logline("M4U ioctl cmd=0x%lx port=%d -> -EFAULT", cmd, port);
            errno = EFAULT;
            return -1;
        }
    }
#endif
    if (cmd == MEDIA_M4U_T_POWER_ON || cmd == MEDIA_M4U_T_POWER_OFF ||
        cmd == MEDIA_M4U_T_DUMP_INFO || cmd == MEDIA_M4U_T_MONITOR_START ||
        cmd == MEDIA_M4U_T_MONITOR_STOP) {
        int v = p ? *(int*)p : 0;
#ifdef MEDIA_M4U_KERNEL_NO_MONITOR
        if (cmd == MEDIA_M4U_T_MONITOR_START || cmd == MEDIA_M4U_T_MONITOR_STOP) {
            logline("M4U ioctl cmd=0x%lx -> -EINVAL", cmd);
            errno = EINVAL;
            return -1;
        }
#endif
        logline("M4U ioctl cmd=0x%lx arg_int=%d -> 0", cmd, v);
        return 0;
    }
    if (cmd == MEDIA_M4U_T_ALLOC_MVA) {
        M4U_MOUDLE_STRUCT* m = (M4U_MOUDLE_STRUCT*)arg;
        int port = m->port;
        uint32_t va = (uint32_t)m->BufAddr;
        uint32_t size = m->BufSize;
        uint32_t prot = m->prot;
        uint32_t mva_start = m->MVAStart;
        uint32_t flags = m->flags;
        if (getenv("EMU_M4U_FAIL_ALLOC")) {
            logline("M4U ioctl ALLOC port=%d va=0x%x size=%u prot=0x%x flags=0x%x -> -ENOMEM", port,
                    va, size, prot, flags);
            errno = ENOMEM;
            return -1;
        }
        if (size == 0) {
            logline("M4U ioctl ALLOC port=%d va=0x%x size=0 -> -EINVAL", port, va);
            errno = EINVAL;
            return -1;
        }
        uint32_t out;
        if (flags & M4U_FLAGS_FIX_MVA) {
            if (mva_start == 0) {
                logline("M4U ioctl ALLOC port=%d va=0x%x size=%u flags=0x%x in_mva=0 -> -EINVAL",
                        port, va, size, flags);
                errno = EINVAL;
                return -1;
            }
            for (int i = 0; i < 64; i++) {
                if (g_m4u_alloc[i].used &&
                    !(mva_start + size <= g_m4u_alloc[i].mva ||
                      g_m4u_alloc[i].mva + g_m4u_alloc[i].size <= mva_start)) {
                    logline("M4U ioctl ALLOC fixed mva=0x%x overlaps -> -EINVAL", mva_start);
                    errno = EINVAL;
                    return -1;
                }
            }
            out = mva_start;
        } else {
            g_next_mva = (g_next_mva + 0xfff) & ~0xfffu;
            out = g_next_mva;
            g_next_mva += (size + 0xfff) & ~0xfffu;
        }
        int slot = -1;
        for (int i = 0; i < 64; i++)
            if (!g_m4u_alloc[i].used) {
                slot = i;
                break;
            }
        if (slot < 0) {
            logline("M4U ioctl ALLOC no mva slot -> -ENOMEM");
            errno = ENOMEM;
            return -1;
        }
        g_m4u_alloc[slot].used = 1;
        g_m4u_alloc[slot].port = port;
        g_m4u_alloc[slot].mva = out;
        g_m4u_alloc[slot].va = va;
        g_m4u_alloc[slot].size = size;
        g_m4u_alloc[slot].prot = prot;
        g_m4u_alloc[slot].flags = flags;
        m->MVAStart = out;
        logline("M4U ioctl ALLOC port=%d va=0x%x size=%u prot=0x%x in_mva=0x%x flags=0x%x -> "
                "mva=0x%x",
                port, va, size, prot, mva_start, flags, out);
        return 0;
    }
    if (cmd == MEDIA_M4U_T_DEALLOC_MVA) {
        M4U_MOUDLE_STRUCT* m = (M4U_MOUDLE_STRUCT*)arg;
        int port = m->port;
        uint32_t mva = m->MVAStart;
        int slot = -1;
        for (int i = 0; i < 64; i++)
            if (g_m4u_alloc[i].used && g_m4u_alloc[i].mva == mva) {
                slot = i;
                break;
            }
        if (slot < 0 || getenv("EMU_M4U_FAIL_DEALLOC")) {
            logline("M4U ioctl DEALLOC port=%d mva=0x%x -> -EINVAL", port, mva);
            errno = EINVAL;
            return -1;
        }
        g_m4u_alloc[slot].used = 0;
        logline("M4U ioctl DEALLOC port=%d mva=0x%x -> 0", port, mva);
        return 0;
    }
    if (cmd == MEDIA_M4U_T_CONFIG_PORT) {
        M4U_PORT_STRUCT* m = (M4U_PORT_STRUCT*)arg;
        logline("M4U ioctl CONFIG_PORT port=%d v=%u s=%u domain=%u dist=%u dir=%u -> 0", m->ePortID,
                m->Virtuality, m->Security, m->domain, m->Distance, m->Direction);
        return 0;
    }
    if (cmd == MEDIA_M4U_T_CACHE_SYNC) {
        M4U_CACHE_STRUCT* m = (M4U_CACHE_STRUCT*)arg;
        int port = m->port;
        uint32_t sync = (uint32_t)m->eCacheSync;
        uint32_t va = (uint32_t)m->va;
        uint32_t size = m->size;
        uint32_t mva = m->mva;
        long ret = 0;
        if (sync < 3) {
            int slot = -1;
            for (int i = 0; i < 64; i++)
                if (g_m4u_alloc[i].used && g_m4u_alloc[i].mva == mva) {
                    slot = i;
                    break;
                }
            if (slot < 0 || g_m4u_alloc[slot].size != size || g_m4u_alloc[slot].va != va) ret = -1;
        } else if (sync == 4) {
            ret = -1;
        } else {
            ret = 0;
        }
        logline("M4U ioctl CACHE_SYNC port=%d sync=%u va=0x%x size=%u mva=0x%x -> %ld", port, sync,
                va, size, mva, ret);
        /* m4u_cache_sync() returns raw -1 (m4u.c:1044,1062,1088): EPERM. */
        if (ret < 0) errno = EPERM;
        return ret;
    }
    if (cmd == MEDIA_M4U_T_DMA_OP) {
        M4U_DMA_STRUCT* m = (M4U_DMA_STRUCT*)arg;
        int port = m->port;
        uint32_t type = (uint32_t)m->eDMAType;
        uint32_t dir = (uint32_t)m->eDMADir;
        uint32_t va = (uint32_t)m->va;
        uint32_t size = m->size;
        uint32_t mva = m->mva;
        long ret = -1;
        for (int i = 0; i < 64; i++) {
            if (g_m4u_alloc[i].used && g_m4u_alloc[i].mva == mva && g_m4u_alloc[i].size == size &&
                g_m4u_alloc[i].va == va) {
                ret = 0;
                break;
            }
        }
#ifdef MEDIA_M4U_DMA_TYPE_FLUSH_BY_RANGE
        /* The MT6757 stock library leaves eDMADir uninitialized for
         * M4U_DMA_FLUSH_BY_RANGE (the kernel ignores the direction for
         * this type, m4u.c:1239-1240), so it is not logged for it. */
        if (type == MEDIA_M4U_DMA_TYPE_FLUSH_BY_RANGE) {
            logline("M4U ioctl DMA_OP port=%d type=%u va=0x%x size=%u mva=0x%x -> %ld", port, type,
                    va, size, mva, ret);
        } else
#endif
        {
            logline("M4U ioctl DMA_OP port=%d type=%u dir=%u va=0x%x size=%u mva=0x%x -> %ld", port,
                    type, dir, va, size, mva, ret);
        }
        /* m4u_dma_op() returns raw -1 for an unknown mva or a size/va
         * mismatch (MT6735 m4u.c:1130,1137; MT6757 2.0 m4u.c:1174,1180):
         * EPERM. */
        if (ret < 0) errno = EPERM;
        return ret;
    }
    if (cmd == MEDIA_M4U_T_CONFIG_PORT_ARRAY) {
        char hex[MEDIA_M4U_PORT_ARRAY_LEN * 2 + 2];
        for (int i = 0; i < MEDIA_M4U_PORT_ARRAY_LEN; i++) snprintf(hex + i * 2, 3, "%02x", p[i]);
        hex[MEDIA_M4U_PORT_ARRAY_LEN * 2] = 0;
#ifdef MEDIA_M4U_KERNEL_NO_PORT_ARRAY
        logline("M4U ioctl CONFIG_PORT_ARRAY ports=%s -> -EINVAL", hex);
        errno = EINVAL;
        return -1;
#endif
        logline("M4U ioctl CONFIG_PORT_ARRAY ports=%s -> 0", hex);
        return 0;
    }
    if (cmd == MEDIA_M4U_T_CACHE_FLUSH_ALL) {
        logline("M4U ioctl CACHE_FLUSH_ALL -> 0");
        return 0;
    }
    /* A 32-bit process enters MTK_M4U_COMPAT_ioctl (m4u.c:2302-2400).
     * CONFIG_MAU, CONFIG_TF, DUMP_PAGETABLE and unknown requests are not in
     * its switch (-ENOIOCTLCMD -> -ENOTTY, fs/compat_ioctl.c:1599-1604). */
    if (cmd == MEDIA_M4U_T_SEC_INIT) {
        logline("M4U ioctl cmd=0x%lx -> -EINVAL", cmd);
        errno = EINVAL;
        return -1;
    }
    logline("M4U ioctl cmd=0x%lx -> -ENOTTY", cmd);
    errno = ENOTTY;
    return -1;
}

#ifdef MEDIA_MMDVFS_V2_MODEL
/* --- MMDVFS v2 model (mmdvfs_mgr_v2.c, MMDVFS_O1 build) -----------------
 * Simplifications against the kernel, all documented in AUDIT.md:
 *  - mmdvfs_notify_scenario_enter/exit voltage effects are not modeled;
 *    only the SMI concurrency table/mask is tracked (smi_common.c:1494-1564).
 *  - is_force_camera_hpm() / is_force_max_mmsys_clk() are assumed false.
 *  - the LCD resolution is FHD unless EMU_MMDVFS_LCD_WQHD is set (the
 *    Pro 7s panel is 1080x1920), so the get_vr_step HPM mask excludes
 *    IVHDR (mmdvfs_mgr_v2.c:713-748).
 *  - the check_if_enter_low_low display limiting is not modeled.
 *  - mmdfvs_adjust_mmsys_clk_by_hopping is modeled as always accepting:
 *    current_mmsys_clk follows the final step (v2.c:946-971).
 *  - is_boost_disable (v2.c:510, camera monitor only) is not modeled.
 */

/* mmdvfs_get_default_step, mmdvfs_mgr_v2.c:201-212 (MMDVFS_O1). */
static int v2_default_step(void) {
    return g_v2_is_lpddr4 ? MEDIA_MMDVFS_VOLTAGE_LOW_LOW : MEDIA_MMDVFS_VOLTAGE_LOW;
}

/* get_vr_step, mmdvfs_mgr_v2.c:713-748 (MMDVFS_O1 branch). */
static int v2_get_vr_step(unsigned int sensor_size, unsigned int camera_mode) {
    unsigned int hpm_cam_mode =
            MEDIA_MMDVFS_CAMERA_MODE_FLAG_PIP | MEDIA_MMDVFS_CAMERA_MODE_FLAG_VFB |
            MEDIA_MMDVFS_CAMERA_MODE_FLAG_EIS_2_0 | MEDIA_MMDVFS_CAMERA_MODE_FLAG_STEREO;
    if (getenv("EMU_MMDVFS_LCD_WQHD"))
        hpm_cam_mode |= MEDIA_MMDVFS_CAMERA_MODE_FLAG_IVHDR;
    int step = MEDIA_MMDVFS_VOLTAGE_LOW;
    if (sensor_size >= MEDIA_MMDVFS_PIXEL_NUM_SENSOR_FULL) step = MEDIA_MMDVFS_VOLTAGE_HIGH;
    if (camera_mode & hpm_cam_mode) step = MEDIA_MMDVFS_VOLTAGE_HIGH;
    return step;
}

/* mmdvfs_query, mmdvfs_mgr_v2.c:270-321. Like the kernel, fills the
 * command from the last SET command in place (the ioctl handler copies
 * the mutated command back to userspace, smi_common.c:1855-1858). */
static int v2_mmdvfs_query(uint32_t scen, MTK_MMDVFS_CMD* cmd) {
    if (cmd->sensor_size == 0) cmd->sensor_size = g_v2_last_sensor_size;
    if (cmd->sensor_fps == 0) cmd->sensor_fps = g_v2_last_sensor_fps;
    if (cmd->camera_mode == MEDIA_MMDVFS_CAMERA_MODE_FLAG_DEFAULT)
        cmd->camera_mode = g_v2_last_camera_mode;
    switch (scen) {
        case MEDIA_SMI_BWC_SCEN_VR:
        case MEDIA_SMI_BWC_SCEN_VSS:
            return v2_get_vr_step(cmd->sensor_size, cmd->camera_mode);
        case MEDIA_SMI_BWC_SCEN_VR_SLOW:
            /* get_smvr_step MMDVFS_O1, mmdvfs_mgr_v2.c:767-773. */
            return g_v2_is_lpddr4 ? MEDIA_MMDVFS_VOLTAGE_LOW_LOW : MEDIA_MMDVFS_VOLTAGE_HIGH;
        case MEDIA_SMI_BWC_SCEN_ICFP:
            return MEDIA_MMDVFS_VOLTAGE_HIGH;
        default:
            return v2_default_step();
    }
}

/* mmsys_clk_query, mmdvfs_mgr_v2.c:220-267. */
static int v2_mmsys_clk_query(uint32_t scen, MTK_MMDVFS_CMD* cmd) {
    if (cmd->sensor_size == 0) cmd->sensor_size = g_v2_last_sensor_size;
    if (cmd->sensor_fps == 0) cmd->sensor_fps = g_v2_last_sensor_fps;
    if (cmd->camera_mode == MEDIA_MMDVFS_CAMERA_MODE_FLAG_DEFAULT)
        cmd->camera_mode = g_v2_last_camera_mode;
    switch (scen) {
        case MEDIA_SMI_BWC_SCEN_VR:
            if (cmd->sensor_size >= MEDIA_MMDVFS_PIXEL_NUM_SENSOR_FULL) return MEDIA_MMSYS_CLK_HIGH;
            if (cmd->camera_mode &
                (MEDIA_MMDVFS_CAMERA_MODE_FLAG_PIP | MEDIA_MMDVFS_CAMERA_MODE_FLAG_STEREO))
                return MEDIA_MMSYS_CLK_HIGH;
            return MEDIA_MMSYS_CLK_MEDIUM;
        case MEDIA_SMI_BWC_SCEN_VR_SLOW:
        case MEDIA_SMI_BWC_SCEN_ICFP:
            return MEDIA_MMSYS_CLK_HIGH;
        default:
            return MEDIA_MMSYS_CLK_MEDIUM;
    }
}

/* mmdvfs_set_step_with_mmsys_clk_low_low, mmdvfs_mgr_v2.c:842-1000
 * (MMDVFS_O1 branch), simplified as documented above. The mmsys clock
 * request argument does not influence the modeled clock (the kernel
 * recomputes it from the scenario voltages). */
static int v2_set_step_with_mmsys_clk(uint32_t scen, int step, int mmsys_clk_request) {
    (void)mmsys_clk_request;
    if (scen >= MEDIA_MMDVFS_SCEN_COUNT) return -1; /* v2.c:880-884 */
    g_v2_scen_voltage[scen] = step;
    unsigned int hpm = 0, lpm = 0, ulpm = 0;
    for (int i = 0; i < MEDIA_MMDVFS_SCEN_COUNT; i++) {
        if (g_v2_scen_voltage[i] == MEDIA_MMDVFS_VOLTAGE_HIGH) hpm |= 1u << i;
        if (g_v2_scen_voltage[i] == MEDIA_MMDVFS_VOLTAGE_LOW) lpm |= 1u << i;
        if (g_v2_scen_voltage[i] == MEDIA_MMDVFS_VOLTAGE_LOW_LOW) ulpm |= 1u << i;
    }
    int final_step;
    if (hpm)
        final_step = MEDIA_MMDVFS_VOLTAGE_HIGH;
    else if (lpm)
        final_step = MEDIA_MMDVFS_VOLTAGE_LOW;
    else if (ulpm)
        final_step = MEDIA_MMDVFS_VOLTAGE_LOW_LOW;
    else
        final_step = MEDIA_MMDVFS_VOLTAGE_DEFAULT_STEP;
    g_v2_current_step = final_step;
    /* mmdfvs_adjust_mmsys_clk_by_hopping calls, v2.c:946-971. */
    g_v2_current_mmsys_clk =
            (final_step == MEDIA_MMDVFS_VOLTAGE_HIGH) ? MEDIA_MMSYS_CLK_HIGH : MEDIA_MMSYS_CLK_MEDIUM;
    return 0;
}
#endif /* MEDIA_MMDVFS_V2_MODEL */

#ifdef MEDIA_MMDVFS_D2_MODEL
/* --- MMDVFS of the 4.9 kernel, SMI_D2 build (mmdvfs_mgr.c) ----------------
 * The panel is HD, so the default step is LOW (:118-137). The camera monitor
 * drops its slot back after 4 s (:206-233); a test run is shorter, so the
 * slot stays high here once a camera scenario was left. */
static int d2_query(int scen, unsigned int sensor_size) { /* :144-187 */
    if (sensor_size == 0) sensor_size = g_d2_last_sensor_size;
    if ((scen == MEDIA_SMI_BWC_SCEN_VR || scen == MEDIA_SMI_BWC_SCEN_VR_SLOW) &&
        sensor_size >= MEDIA_MMDVFS_PIXEL_NUM_SENSOR_6M)
        return 1;
    return scen == MEDIA_SMI_BWC_SCEN_ICFP || scen == MEDIA_SMI_BWC_SCEN_FORCE_MMDVFS;
}

static int d2_set_step(int scen, int step) { /* :235-290 */
    if (scen < 0 || scen >= MEDIA_MMDVFS_SCEN_COUNT) return -1;
    g_mmdvfs_scen_voltage[scen] = step;
    g_mmdvfs_current_step = 0;
    for (int i = 0; i < MEDIA_MMDVFS_SCEN_COUNT; i++)
        if (g_mmdvfs_scen_voltage[i]) g_mmdvfs_current_step = 1;
    return 0;
}

static void d2_notify(int scen, int on) { /* :344-399 */
    if (on) {
        if (scen == MEDIA_SMI_BWC_SCEN_VR)
            d2_set_step(scen, d2_query(scen, 0));
        else if (scen == MEDIA_SMI_BWC_SCEN_WFD || scen == MEDIA_SMI_BWC_SCEN_VR_SLOW ||
                 scen == MEDIA_SMI_BWC_SCEN_VSS || scen == MEDIA_SMI_BWC_SCEN_ICFP ||
                 scen == MEDIA_SMI_BWC_SCEN_FORCE_MMDVFS)
            d2_set_step(scen, 1);
        return;
    }
    if (scen == MEDIA_SMI_BWC_SCEN_VR || scen == MEDIA_SMI_BWC_SCEN_VR_SLOW ||
        scen == MEDIA_SMI_BWC_SCEN_ICFP)
        d2_set_step(MEDIA_MMDVFS_SCEN_CAM_MON, 1);
    d2_set_step(scen, 0);
}

static void d2_handle_cmd(MTK_MMDVFS_CMD* c) { /* :292-342 */
    int scen = (int)c->scen;
    if (c->type == MEDIA_MMDVFS_CMD_TYPE_SET) {
        if (c->sensor_size) g_d2_last_sensor_size = c->sensor_size;
        if (c->sensor_fps) g_d2_last_sensor_fps = c->sensor_fps;
        g_d2_last_camera_mode = c->camera_mode;
    } else if (c->type != MEDIA_MMDVFS_CMD_TYPE_QUERY) {
        logline("SMI ioctl MMDVFS invalid type=%u -> BUG()", c->type);
        abort();
    }
    int step = d2_query(scen, c->sensor_size);
    /* mmdvfs_query fills the missing values in place (:157-165). */
    if (c->sensor_size == 0) c->sensor_size = g_d2_last_sensor_size;
    if (c->sensor_fps == 0) c->sensor_fps = g_d2_last_sensor_fps;
    if (c->camera_mode == MEDIA_MMDVFS_CAMERA_MODE_FLAG_DEFAULT)
        c->camera_mode = g_d2_last_camera_mode;
    if (c->type == MEDIA_MMDVFS_CMD_TYPE_SET)
        c->ret = (unsigned int)d2_set_step(scen, step);
    else if (g_mmdvfs_current_step < step)
        c->ret = MEDIA_MMDVFS_STEP_LOW2HIGH;
    else if (g_mmdvfs_current_step > step)
        c->ret = MEDIA_MMDVFS_STEP_HIGH2LOW;
    else
        c->ret = step ? MEDIA_MMDVFS_STEP_HIGH2HIGH : MEDIA_MMDVFS_STEP_LOW2LOW;
}
#endif /* MEDIA_MMDVFS_D2_MODEL */

#ifdef MEDIA_BWC_STOCK_SCENARIOS
/* With EMU_STOCK_ABI=1 the SMI node also takes the requests of the stock
 * library, which was built for the 3.18 kernel: its scenario numbers and its
 * 28-byte MMDVFS command are converted to the platform ones and then handled
 * (and logged) like any other request. A replacement that converts correctly
 * thus leaves the same trace. Without the variable the node behaves like the
 * platform kernel and refuses the 28-byte command. */
struct stock_mmdvfs_cmd { /* 3.18 mt_smi.h MTK_MMDVFS_CMD */
    unsigned int type, scen, sensor_size, sensor_fps, camera_mode, venc_size, ret;
};
#define STOCK_IOC_MMDVFS_CMD _IOW('O', 88, struct stock_mmdvfs_cmd)

static int stock_scenario(int number) {
#define STOCK_SCENARIO_ENTRY(n, name) [n] = MEDIA_SMI_BWC_SCEN_##name,
    static const int table[] = {MEDIA_BWC_STOCK_SCENARIOS(STOCK_SCENARIO_ENTRY)};
    if (number < 0 || number >= (int)(sizeof(table) / sizeof(table[0]))) return number;
    return table[number];
}

static long emulate_smi_platform(unsigned long cmd, void* arg);

static long emulate_smi(unsigned long cmd, void* arg) {
    if (!getenv("EMU_STOCK_ABI")) return emulate_smi_platform(cmd, arg);
    if (cmd == MEDIA_BWC_IOC_SMI_BWC_CONFIG) {
        MTK_SMI_BWC_CONFIG c = *(MTK_SMI_BWC_CONFIG*)arg;
        c.scenario = stock_scenario(c.scenario);
        return emulate_smi_platform(cmd, &c);
    }
    if (cmd == STOCK_IOC_MMDVFS_CMD) {
        struct stock_mmdvfs_cmd* s = arg;
        MTK_MMDVFS_CMD c;
        memset(&c, 0, sizeof(c));
        c.type = s->type;
        c.scen = (MTK_SMI_BWC_SCEN)stock_scenario((int)s->scen);
        c.sensor_size = s->sensor_size;
        c.sensor_fps = s->sensor_fps;
        c.camera_mode = s->camera_mode;
        c.venc_size = s->venc_size;
        c.ret = s->ret;
        long r = emulate_smi_platform(MEDIA_BWC_IOC_MMDVFS_CMD, &c);
        s->ret = c.ret;
        return r;
    }
    return emulate_smi_platform(cmd, arg);
}
#define emulate_smi emulate_smi_platform
#endif /* MEDIA_BWC_STOCK_SCENARIOS */

static long emulate_smi(unsigned long cmd, void* arg) {
    if (cmd == MEDIA_BWC_IOC_SMI_BWC_CONFIG) {
        MTK_SMI_BWC_CONFIG* c = (MTK_SMI_BWC_CONFIG*)arg;
        int scen = c->scenario;
        int on = c->b_on_off;
        if (scen < 0 || scen >= MEDIA_SMI_BWC_SCEN_CNT || getenv("EMU_SMI_FAIL_CONFIG")) {
#ifdef MEDIA_SMI_CONFIG_BAD_ERRNO
            logline("SMI ioctl CONFIG scen=%d on=%d -> -%d", scen, on, MEDIA_SMI_CONFIG_BAD_ERRNO);
            errno = MEDIA_SMI_CONFIG_BAD_ERRNO;
            return -1;
#endif
            /* smi_bwc_config() returns raw -1 (smi_common.c:1007-1010). */
            logline("SMI ioctl CONFIG scen=%d on=%d -> -1 (EPERM)", scen, on);
            errno = EPERM;
            return -1;
        }
#ifdef MEDIA_MMDVFS_V2_MODEL
        /* smi_bwc_config, smi_common.c:1547-1564 (MMDVFS_HOOK build): the
         * global concurrency table counts turns on and off (off only when
         * the count is non-zero) and the mask is recomputed;
         * mmdvfs_notify_scenario_concurrency stores it
         * (mmdvfs_mgr_v2.c:1495). */
        if (on) {
            g_smi_concurrency_cnt[scen] += 1;
        } else if (g_smi_concurrency_cnt[scen] > 0) {
            g_smi_concurrency_cnt[scen] -= 1;
        }
        {
            unsigned int mask = 0;
            for (int i = 0; i < MEDIA_SMI_BWC_SCEN_CNT; i++)
                if (g_smi_concurrency_cnt[i]) mask |= 1u << i;
            g_v2_concurrency = mask;
        }
#endif
#ifdef MEDIA_MMDVFS_D2_MODEL
        d2_notify(scen, on);
#endif
        logline("SMI ioctl CONFIG scen=%d on=%d -> 0", scen, on);
        return 0;
    }
    if (cmd == MEDIA_BWC_IOC_SMI_BWC_INFO_SET) {
        MTK_SMI_BWC_INFO_SET* c = (MTK_SMI_BWC_INFO_SET*)arg;
        int prop = c->property;
        int v1 = c->value1;
        int v2 = c->value2;
        logline("SMI ioctl INFO_SET prop=%d v1=%d v2=%d -> 0", prop, v1, v2);
        switch (prop) {
            case MEDIA_SMI_BWC_INFO_CON_PROFILE:
                g_mm_info.concurrent_profile = v1;
                break;
            case MEDIA_SMI_BWC_INFO_SENSOR_SIZE:
                g_mm_info.sensor_size[0] = v1;
                g_mm_info.sensor_size[1] = v2;
                break;
            case MEDIA_SMI_BWC_INFO_VIDEO_RECORD_SIZE:
                g_mm_info.video_record_size[0] = v1;
                g_mm_info.video_record_size[1] = v2;
                break;
            case MEDIA_SMI_BWC_INFO_DISP_SIZE:
                g_mm_info.display_size[0] = v1;
                g_mm_info.display_size[1] = v2;
                break;
            case MEDIA_SMI_BWC_INFO_TV_OUT_SIZE:
                g_mm_info.tv_out_size[0] = v1;
                g_mm_info.tv_out_size[1] = v2;
                break;
            case MEDIA_SMI_BWC_INFO_FPS:
                g_mm_info.fps = v1;
                break;
            case MEDIA_SMI_BWC_INFO_VIDEO_ENCODE_CODEC:
                g_mm_info.video_encode_codec = v1;
                break;
            case MEDIA_SMI_BWC_INFO_VIDEO_DECODE_CODEC:
                g_mm_info.video_decode_codec = v1;
                break;
            default:
                break;
        }
        return 0;
    }
    if (cmd == MEDIA_BWC_IOC_SMI_BWC_INFO_GET) {
        MTK_SMI_BWC_MM_INFO* info = (MTK_SMI_BWC_MM_INFO*)arg;
        memcpy(info, &g_mm_info, sizeof(g_mm_info));
        logline("SMI ioctl INFO_GET concurrent=0x%x sensor=%dx%d vr=%dx%d disp=%dx%d tv=%dx%d "
                "fps=%d enc=%d dec=%d ovl=%d -> 0",
                g_mm_info.concurrent_profile, g_mm_info.sensor_size[0], g_mm_info.sensor_size[1],
                g_mm_info.video_record_size[0], g_mm_info.video_record_size[1],
                g_mm_info.display_size[0], g_mm_info.display_size[1], g_mm_info.tv_out_size[0],
                g_mm_info.tv_out_size[1], g_mm_info.fps, g_mm_info.video_encode_codec,
                g_mm_info.video_decode_codec, g_mm_info.hw_ovl_limit);
        return 0;
    }
    if (cmd == MEDIA_BWC_IOC_MMDVFS_CMD) {
        MTK_MMDVFS_CMD* w = (MTK_MMDVFS_CMD*)arg;
        if (getenv("EMU_SMI_FAIL_MMDVFS")) {
            logline("SMI ioctl MMDVFS type=%u scen=%u -> -EIO", w->type, (unsigned)w->scen);
            errno = EIO;
            return -1;
        }
#ifdef MEDIA_MMDVFS_D2_MODEL
        MTK_MMDVFS_CMD in = *w;
        d2_handle_cmd(w);
        logline("SMI ioctl MMDVFS type=%u scen=%u sensor=%u@%u mode=0x%x boost=%u ddr=%u step=%u "
                "venc=%u preview=%u -> ret=%d",
                in.type, (unsigned)in.scen, in.sensor_size, in.sensor_fps, in.camera_mode,
                in.boost_disable, in.ddr_type, in.step, in.venc_size, in.preview_size, (int)w->ret);
        return 0;
#else
        uint32_t type = w->type;
        uint32_t scen = (uint32_t)w->scen;
#ifdef MEDIA_MMDVFS_V2_MODEL
        /* mmdvfs_handle_cmd, mmdvfs_mgr_v2.c:1200-1290 (MMDVFS_O1). */
        int ret = (int)w->ret;
        switch (type) {
            case MEDIA_MMDVFS_CMD_TYPE_SET:
                /* mmdvfs_update_cmd, v2.c:400-415: sensor_size/fps only
                 * when non-zero, camera_mode always. */
                if (w->sensor_size) g_v2_last_sensor_size = w->sensor_size;
                if (w->sensor_fps) g_v2_last_sensor_fps = w->sensor_fps;
                g_v2_last_camera_mode = w->camera_mode;
                if (!(g_v2_concurrency & (scen < 32 ? (1u << scen) : 0u))) {
                    ret = -1;
                } else {
                    int voltage = v2_mmdvfs_query(scen, w);
                    int clk = v2_mmsys_clk_query(scen, w);
                    ret = v2_set_step_with_mmsys_clk(scen, voltage, clk);
                }
                break;
            case MEDIA_MMDVFS_CMD_TYPE_QUERY: {
                /* v2.c:1225-1258: rank table comparison. */
                static const int rank_table[MEDIA_MMDVFS_VOLTAGE_COUNT] = {
                        MEDIA_MMDVFS_VOLTAGE_RANK_LOW, MEDIA_MMDVFS_VOLTAGE_RANK_HIGH,
                        MEDIA_MMDVFS_VOLTAGE_RANK_DEFAULT_STEP, MEDIA_MMDVFS_VOLTAGE_RANK_LOW_LOW};
                int query_voltage = v2_mmdvfs_query(scen, w);
                int current_voltage = g_v2_current_step;
                int query_rank = -1, current_rank = -1;
                if (query_voltage >= 0 && query_voltage <= MEDIA_MMDVFS_VOLTAGE_LOW_LOW)
                    query_rank = rank_table[query_voltage];
                if (current_voltage >= 0 && current_voltage <= MEDIA_MMDVFS_VOLTAGE_LOW_LOW)
                    current_rank = rank_table[current_voltage];
                if (current_rank < query_rank)
                    ret = MEDIA_MMDVFS_STEP_LOW2HIGH;
                else if (current_rank > query_rank)
                    ret = MEDIA_MMDVFS_STEP_HIGH2LOW;
                else
                    ret = (query_voltage == MEDIA_MMDVFS_VOLTAGE_HIGH) ? MEDIA_MMDVFS_STEP_HIGH2HIGH
                                                                      : MEDIA_MMDVFS_STEP_LOW2LOW;
                break;
            }
            case MEDIA_MMDVFS_CMD_TYPE_GET:
                /* v2.c:1260-1270. */
                ret = (g_v2_current_step & MEDIA_MMDVFS_STEP_FIELD_MASK) |
                      ((g_v2_current_mmsys_clk << MEDIA_MMDVFS_STEP_FIELD_LEN) &
                       MEDIA_MMDVFS_MMCLK_FIELD_MASK);
                break;
            case MEDIA_MMDVFS_CMD_TYPE_CONFIG:
                /* v2.c:1272-1281: ret is left untouched. */
                if (w->ddr_type == MEDIA_MMDVFS_DDR_TYPE_AUTO_SELECT) {
                    /* mmdvfs_init_ddr, v2.c:1422-1431. */
                    const char* ddr = getenv("EMU_DDR_TYPE");
                    if (!ddr) ddr = MEDIA_BWC_DDR_DEFAULT;
                    g_v2_is_lpddr4 = strncmp(ddr, "LPDDR3", 6) != 0;
                } else {
                    g_v2_is_lpddr4 = (int)w->ddr_type;
                }
                break;
            case MEDIA_MMDVFS_CMD_TYPE_STEP_SET: {
                /* handle_step_mmmclk_set, v2.c:1176-1197: the range check
                 * only logs, the request goes to set_step_with_mmsys_clk. */
                int voltage_request = (int)(w->step & MEDIA_MMDVFS_STEP_FIELD_MASK);
                int mmclk_request = (int)((w->step & MEDIA_MMDVFS_MMCLK_FIELD_MASK) >>
                                          MEDIA_MMDVFS_STEP_FIELD_LEN);
                ret = v2_set_step_with_mmsys_clk(scen, voltage_request, mmclk_request);
                break;
            }
            default:
                /* v2.c:1286-1289: log + dump_stack, ret untouched; unlike
                 * the D1 model there is no BUG(). */
                break;
        }
        w->ret = (uint32_t)ret;
        logline("SMI ioctl MMDVFS type=%u scen=%u sensor=%u@%u mode=0x%x boost=%u ddr=%u "
                "step=0x%x venc=%u -> ret=%d",
                type, scen, w->sensor_size, w->sensor_fps, w->camera_mode, w->boost_disable,
                w->ddr_type, w->step, w->venc_size, ret);
        return 0;
#else
        uint32_t sensor_size = w->sensor_size;
        uint32_t sensor_fps = w->sensor_fps;
        uint32_t camera_mode = w->camera_mode;
        uint32_t venc_size = w->venc_size;
        int ret = (int)w->ret;
        if (type == MEDIA_MMDVFS_CMD_TYPE_SET) {
            /* mmdvfs_update_cmd at mmdvfs_mgr.c:184-197 only keeps the
             * latest command; the D1 query path does not use it. */
            if (scen >= MEDIA_MMDVFS_SCEN_COUNT) {
                ret = -1;
            } else {
                int step =
                        (scen == MEDIA_SMI_BWC_SCEN_ICFP || scen == MEDIA_SMI_BWC_SCEN_FORCE_MMDVFS)
                                ? 1
                                : 0;
                g_mmdvfs_scen_voltage[scen] = step;
                int final = 0;
                for (int i = 0; i < MEDIA_MMDVFS_SCEN_COUNT; i++)
                    if (g_mmdvfs_scen_voltage[i] == 1) final = 1;
                g_mmdvfs_current_step = final;
                ret = 0;
            }
        } else if (type == MEDIA_MMDVFS_CMD_TYPE_QUERY) {
            int query_voltage =
                    (scen == MEDIA_SMI_BWC_SCEN_ICFP || scen == MEDIA_SMI_BWC_SCEN_FORCE_MMDVFS)
                            ? 1
                            : 0;
            int current = g_mmdvfs_current_step;
            if (current < query_voltage)
                ret = MEDIA_MMDVFS_STEP_LOW2HIGH;
            else if (current > query_voltage)
                ret = MEDIA_MMDVFS_STEP_HIGH2LOW;
            else
                ret = query_voltage ? MEDIA_MMDVFS_STEP_HIGH2HIGH : MEDIA_MMDVFS_STEP_LOW2LOW;
        } else if (type == MEDIA_MMDVFS_CMD_TYPE_MMSYS_SET) {
            /* cmd->ret is left untouched. */
        } else {
            logline("SMI ioctl MMDVFS invalid type=%u -> BUG()", type);
            abort();
        }
        w->ret = (uint32_t)ret;
        logline("SMI ioctl MMDVFS type=%u scen=%u sensor=%u@%u mode=0x%x venc=%u -> ret=%d", type,
                scen, sensor_size, sensor_fps, camera_mode, venc_size, ret);
        return 0;
#endif /* MEDIA_MMDVFS_V2_MODEL */
#endif /* MEDIA_MMDVFS_D2_MODEL */
    }
    /* A 32-bit process enters MTK_SMI_COMPAT_ioctl (smi_common.c:1861-1965):
     * unknown commands return -ENOIOCTLCMD -> -ENOTTY. */
    logline("SMI ioctl cmd=0x%lx -> -ENOTTY", cmd);
    errno = ENOTTY;
    return -1;
}

#undef emulate_smi
int media_ioctl(int fd, int req_i, ...) __asm__("ioctl");
int media_ioctl(int fd, int req_i, ...) {
    unsigned long req = (unsigned long)(unsigned)req_i;
    va_list ap;
    void* arg;
    va_start(ap, req_i);
    arg = va_arg(ap, void*);
    va_end(ap);
    emu_init();
    env_init();
    struct fakefd* f = find_fd(fd);
    if (!f) return real_ioctl(fd, req, arg);
    if (f->node == NODE_M4U) return (int)emulate_m4u(req, arg);
    if (f->node == NODE_SMI) return (int)emulate_smi(req, arg);
    logline("ioctl fd=%d cmd=0x%lx -> -ENOTTY", fd, req);
    errno = ENOTTY;
    return -1;
}
