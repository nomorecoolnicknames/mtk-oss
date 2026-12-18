// SPDX-License-Identifier: Apache-2.0
/*
 * Emulated kernel and filesystem for the NVRAM differential tests.  Paths are
 * redirected under $NVRAM_ROOT, MTD/AUXADC/gsensor ioctls answer as their
 * kernel drivers do (platform header cites each), and every operation is
 * logged to $NVRAM_LOG so the stock binary and the replacement can be compared.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <unistd.h>

#include "mtkoss_config.h"
#include "nvram_kernel.h"
#include "nvram_platform.h"

static const char* const kPrefixes[] = {"/nvdata",
                                        "/nvram",
                                        "/misc",
                                        "/proinfo",
                                        "/data",
                                        "/dev/nvram",
                                        "/dev/misc",
                                        "/dev/pro_info",
                                        "/dev/block",
                                        "/mnt/vendor",
                                        NVRAM_AUXADC_DEVICE,
                                        NVRAM_GSENSOR_DEVICE,
                                        "/sys/class/BOOT",
                                        "/dev/binder",
                                        NULL};

static char g_root[512];
static int g_inited;
static int g_logfd = -1;

/* --------------------------------------------------------- fault injection
 *
 * Fault injection for the data-safety tests: a full disk, a read-only
 * filesystem, a process dying mid-write and a failing rename.  Off unless
 * NVRAM_FAULT is set.
 *
 *   NVRAM_FAULT=readonly    open() for writing fails with EROFS
 *   NVRAM_FAULT=shortwrite  write() stores half and reports half
 *   NVRAM_FAULT=enospc      write() stores half, then fails with ENOSPC
 *   NVRAM_FAULT=crash       the process exits with 99 instead of the write
 *   NVRAM_FAULT=renamefail  rename() fails with EROFS (a read-only filesystem)
 *
 * NVRAM_FAULT_PATH narrows it to paths that contain that string.
 */
static const char* g_fault;
static const char* g_fault_path;
static int g_faultfd[64];
static int g_faultdone[64];
static int g_faultfds;
/* Re-entrancy guard, per thread: several daemon threads log at once and a
 * process-wide flag would silently drop lines.  One write(2) per line keeps
 * the file itself consistent. */
static __thread int g_logging;

/* bionic opens files during start-up before the environment is usable. */
static void init_once(void) {
    if (g_root[0] == 0) {
        const char* r = getenv("NVRAM_ROOT");
        if (!r) return;
        snprintf(g_root, sizeof g_root, "%s", r);
    }
    if (g_logfd < 0) {
        const char* l = getenv("NVRAM_LOG");
        if (!l) return;
        /* raw syscalls: the logging path must not come back through the
         * intercepted open()/write(). */
        long fd = syscall(__NR_openat, AT_FDCWD, l, O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (fd < 0) return;
        g_logfd = (int)fd;
    }
    g_fault = getenv("NVRAM_FAULT");
    g_fault_path = getenv("NVRAM_FAULT_PATH");
    g_inited = 1;
}

/* Does a path fall under the fault? */
static int faulted_path(const char* path) {
    init_once();
    if (!g_fault || !g_fault[0] || !path) return 0;
    if (g_fault_path && g_fault_path[0] && !strstr(path, g_fault_path)) return 0;
    return 1;
}

static int fault_of(int fd) {
    for (int i = 0; i < g_faultfds; i++)
        if (g_faultfd[i] == fd) return i;
    return -1;
}

static void fault_track(int fd, const char* path) {
    if (fd < 0 || g_faultfds >= (int)(sizeof g_faultfd / sizeof g_faultfd[0])) return;
    if (!faulted_path(path)) return;
    g_faultfd[g_faultfds] = fd;
    g_faultdone[g_faultfds] = 0;
    g_faultfds++;
}

static void logf_(const char* fmt, ...) {
    if (g_logging) return;
    init_once();
    if (g_logfd < 0) return;
    g_logging = 1;
    char line[1200];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof line - 1, fmt, ap);
    va_end(ap);
    if (n > 0) {
        if (n > (int)sizeof line - 2) n = (int)sizeof line - 2;
        line[n++] = '\n';
        syscall(__NR_write, g_logfd, line, (size_t)n);
    }
    g_logging = 0;
}

/* The emulated filesystem has no power-loss model; strip the sync flag so the
 * test runs do not pay the host filesystem's O_DSYNC cost.  The log still
 * records the original flags. */
static int open_flags_for_host(int flags) {
    return flags & ~(O_SYNC | O_DSYNC);
}

/* The daemon's ten second wait is not part of the compared behaviour. */
unsigned int sleep(unsigned int seconds) {
    (void)seconds;
    return 0;
}

int fsync(int fd) {
    (void)fd;
    return 0;
}

int fdatasync(int fd) {
    (void)fd;
    return 0;
}

/* sync() is a host-wide flush in the test environment, not the phone's eMMC
 * flush: on a busy machine it can block for minutes and make the daemon hit
 * the harness timeout.  The emulated filesystem has no power-loss model, so
 * the call is a no-op here (as fsync/fdatasync above). */
void sync(void) {}

/* Returns 1 and fills out when path is one of the sandboxed prefixes. */
static int redirect(const char* path, char* out, size_t n) {
    init_once();
    if (!g_root[0] || !path) return 0;
    for (int i = 0; kPrefixes[i]; i++) {
        size_t len = strlen(kPrefixes[i]);
        if (strncmp(path, kPrefixes[i], len) == 0 && (path[len] == 0 || path[len] == '/')) {
            snprintf(out, n, "%s%s", g_root, path);
            return 1;
        }
    }
    return 0;
}

#define MAP(p)            \
    char _b[1024];        \
    const char* _p = (p); \
    if (redirect((p), _b, sizeof _b)) _p = _b

#define REAL(name)                        \
    static __typeof__(name)* real_##name; \
    if (!real_##name) real_##name = (__typeof__(name)*)dlsym(RTLD_NEXT, #name)

int open(const char* path, int flags, ...) {
    mode_t mode = 0;
    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        mode = va_arg(ap, int);
        va_end(ap);
    }
    MAP(path);
    REAL(open);
    if ((flags & (O_WRONLY | O_RDWR)) && g_fault && strcmp(g_fault, "readonly") == 0 &&
        faulted_path(path)) {
        errno = EROFS;
        logf_("open %s fault=readonly -> -1", path);
        return -1;
    }
    int fd = real_open(_p, open_flags_for_host(flags), mode);
    if (fd >= 0 && (flags & (O_WRONLY | O_RDWR))) fault_track(fd, path);
    if (fd >= 0) {
        /* fsync() on a directory needs the directory open; log those apart so
         * the comparison is about files. */
        struct stat st;
        if (fstat(fd, &st) == 0 && S_ISDIR(st.st_mode))
            logf_("opendir %s flags=%#x -> %d", path, flags, fd);
        else
            logf_("open %s flags=%#x -> %d", path, flags, fd);
    } else {
        logf_("open %s flags=%#x -> %d", path, flags, fd);
    }
    return fd;
}

/* Bionic's fortified open() entry points.  libbinder is built with FORTIFY and
 * calls __open_2() directly, so an interposer that only defines open() does not
 * see the binder driver open.  These use raw syscalls rather than
 * dlsym(RTLD_NEXT, "open"), because the first caller can be a C++ static
 * initializer before the loader can resolve the lookup. */
static int under_sandbox_prefix(const char* path) {
    if (!path) return 0;
    for (int i = 0; kPrefixes[i]; i++) {
        size_t len = strlen(kPrefixes[i]);
        if (strncmp(path, kPrefixes[i], len) == 0 && (path[len] == 0 || path[len] == '/')) return 1;
    }
    return 0;
}

int __open_2(const char* path, int flags) {
    /* libc itself calls this during malloc start-up (it reads
     * /proc/sys/vm/overcommit_memory); do not take locks or log for paths the
     * sandbox does not own, or start-up deadlocks before main. */
    if (!under_sandbox_prefix(path)) {
        long fd = syscall(__NR_openat, AT_FDCWD, path, open_flags_for_host(flags), 0);
        return (int)fd;
    }
    MAP(path);
    long fd = syscall(__NR_openat, AT_FDCWD, _p, open_flags_for_host(flags), 0);
    logf_("open %s flags=%#x -> %ld", path, flags, fd);
    return (int)fd;
}

int __openat_2(int dirfd, const char* path, int flags) {
    if (!under_sandbox_prefix(path)) {
        long fd = syscall(__NR_openat, dirfd, path, open_flags_for_host(flags), 0);
        return (int)fd;
    }
    MAP(path);
    long fd = syscall(__NR_openat, dirfd, _p, open_flags_for_host(flags), 0);
    logf_("openat %s flags=%#x -> %ld", path, flags, fd);
    return (int)fd;
}

int openat(int dirfd, const char* path, int flags, ...) {
    mode_t mode = 0;
    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        mode = va_arg(ap, int);
        va_end(ap);
    }
    MAP(path);
    REAL(openat);
    int fd = real_openat(dirfd, _p, open_flags_for_host(flags), mode);
    if (fd >= 0) {
        struct stat st;
        if (fstat(fd, &st) == 0 && S_ISDIR(st.st_mode))
            logf_("opendir %s flags=%#x -> %d", path, flags, fd);
        else
            logf_("openat %s flags=%#x -> %d", path, flags, fd);
    } else {
        logf_("openat %s flags=%#x -> %d", path, flags, fd);
    }
    return fd;
}

/* --- opt-in I/O tracing -------------------------------------------------
 *
 * NVRAM_LOG_IO=1 adds one line per seek, read and write to the same log.  It
 * is off by default so that the existing comparisons stay the same size; the
 * audit uses it to see WHERE a library reads and writes, which is the part a
 * byte-for-byte comparison of the tree cannot show (a journal record in the
 * wrong 512-byte page of the raw partition leaves the record files alone).
 */
static int io_trace(void) {
    /* Not latched while it is off: the first intercepted call happens inside
     * the dynamic linker, before the environment is readable, and a latch there
     * would hide every later call. */
    static int on;
    if (!on) on = getenv("NVRAM_LOG_IO") != NULL;
    return on;
}

/* Pinned clock (NVRAM_PIN_TIME) so two runs write identical journal bytes. */
time_t time(time_t* t) {
    static __typeof__(time)* real_time;
    static time_t pinned;
    if (!pinned) {
        const char* v = getenv("NVRAM_PIN_TIME");
        if (v) pinned = (time_t)strtoul(v, NULL, 10);
    }
    if (pinned) {
        if (t) *t = pinned;
        return pinned;
    }
    if (!real_time) real_time = (__typeof__(time)*)dlsym(RTLD_NEXT, "time");
    return real_time(t);
}

off_t lseek(int fd, off_t off, int whence) {
    static __typeof__(lseek)* real_lseek;
    if (!real_lseek) real_lseek = (__typeof__(lseek)*)dlsym(RTLD_NEXT, "lseek");
    off_t r = real_lseek(fd, off, whence);
    if (io_trace())
        logf_("lseek fd=%d off=%lld whence=%d -> %lld", fd, (long long)off, whence, (long long)r);
    return r;
}

ssize_t pread(int fd, void* buf, size_t n, off_t off) {
    static __typeof__(pread)* real_pread;
    if (!real_pread) real_pread = (__typeof__(pread)*)dlsym(RTLD_NEXT, "pread");
    ssize_t r = real_pread(fd, buf, n, off);
    if (io_trace()) logf_("pread fd=%d off=%lld n=%zu -> %zd", fd, (long long)off, n, r);
    return r;
}

ssize_t pwrite(int fd, const void* buf, size_t n, off_t off) {
    static __typeof__(pwrite)* real_pwrite;
    if (!real_pwrite) real_pwrite = (__typeof__(pwrite)*)dlsym(RTLD_NEXT, "pwrite");
    ssize_t r = real_pwrite(fd, buf, n, off);
    if (io_trace()) logf_("pwrite fd=%d off=%lld n=%zu -> %zd", fd, (long long)off, n, r);
    return r;
}

ssize_t read(int fd, void* buf, size_t n) {
    static __typeof__(read)* real_read;
    if (!real_read) real_read = (__typeof__(read)*)dlsym(RTLD_NEXT, "read");
    ssize_t r = real_read(fd, buf, n);
    if (io_trace()) logf_("read fd=%d n=%zu -> %zd", fd, n, r);
    return r;
}

ssize_t write(int fd, const void* buf, size_t n) {
    static __typeof__(write)* real_write;
    if (!real_write) real_write = (__typeof__(write)*)dlsym(RTLD_NEXT, "write");
    int i = fault_of(fd);
    if (i >= 0 && g_fault) {
        if (strcmp(g_fault, "crash") == 0) {
            logf_("write fd=%d fault=crash, exiting 99", fd);
            _exit(99);
        }
        if (strcmp(g_fault, "shortwrite") == 0) return real_write(fd, buf, n > 1 ? n / 2 : n);
        if (strcmp(g_fault, "enospc") == 0) {
            if (!g_faultdone[i]) {
                g_faultdone[i] = 1;
                return real_write(fd, buf, n > 1 ? n / 2 : n);
            }
            errno = ENOSPC;
            return -1;
        }
    }
    ssize_t w = real_write(fd, buf, n);
    if (io_trace()) logf_("write fd=%d n=%zu -> %zd", fd, n, w);
    return w;
}

int stat(const char* path, struct stat* st) {
    MAP(path);
    REAL(stat);
    int r = real_stat(_p, st);
    logf_("stat %s -> %d size=%lld", path, r, r == 0 ? (long long)st->st_size : -1LL);
    return r;
}

int access(const char* path, int mode) {
    MAP(path);
    REAL(access);
    int r = real_access(_p, mode);
    logf_("access %s %d -> %d", path, mode, r);
    return r;
}

/* The libraries chmod and chown what they create - the blob does it through
 * open_file_with_dirs and Check_UpdateStatus - and those paths are logical
 * (/data/nvram/...).  Without these two the calls would hit the host's /data
 * and fail with ENOENT, which is not what the phone answers. */
int chmod(const char* path, mode_t mode) {
    MAP(path);
    REAL(chmod);
    int r = real_chmod(_p, mode);
    logf_("chmod %s %o -> %d", path, mode, r);
    return r;
}

int chown(const char* path, uid_t uid, gid_t gid) {
    MAP(path);
    REAL(chown);
    int r = real_chown(_p, uid, gid);
    logf_("chown %s %d %d -> %d", path, (int)uid, (int)gid, r);
    return r;
}

int mkdir(const char* path, mode_t mode) {
    MAP(path);
    REAL(mkdir);
    int r = real_mkdir(_p, mode);
    logf_("mkdir %s %o -> %d", path, mode, r);
    return r;
}

int unlink(const char* path) {
    MAP(path);
    REAL(unlink);
    int r = real_unlink(_p);
    logf_("unlink %s -> %d", path, r);
    return r;
}

int rename(const char* o, const char* n) {
    char ob[1024], nb[1024];
    if (!redirect(o, ob, sizeof ob)) snprintf(ob, sizeof ob, "%s", o);
    if (!redirect(n, nb, sizeof nb)) snprintf(nb, sizeof nb, "%s", n);
    REAL(rename);
    if (g_fault && strcmp(g_fault, "renamefail") == 0 && faulted_path(n)) {
        errno = EROFS;
        logf_("rename %s %s fault=renamefail -> -1", o, n);
        return -1;
    }
    int r = real_rename(ob, nb);
    logf_("rename %s %s -> %d", o, n, r);
    return r;
}

int ioctl(int fd, int req, ...) {
    va_list ap;
    va_start(ap, req);
    void* arg = va_arg(ap, void*);
    va_end(ap);
    static int (*real_ioctl)(int, int, ...);
    if (!real_ioctl) real_ioctl = (int (*)(int, int, ...))dlsym(RTLD_NEXT, "ioctl");
    unsigned long ureq = (unsigned long)(unsigned int)req;
    /* The host has no binder driver; answer the two start-up ioctls the
     * libbinder tests make. */
    if (ureq == 0xc0046209UL) { /* BINDER_VERSION */
        int* vers = (int*)arg;
        if (vers) *vers = 8;
        logf_("ioctl BINDER_VERSION -> 8");
        return 0;
    }
    if (ureq == 0x40046205UL) { /* BINDER_SET_MAX_THREADS */
        logf_("ioctl BINDER_SET_MAX_THREADS");
        return 0;
    }
    if (ureq == (unsigned long)(unsigned int)MEMGETINFO) {
        struct stat st;
        fstat(fd, &st);
        struct mtd_info_user info;
        memset(&info, 0, sizeof info);
        info.type = NVRAM_MTD_TYPE_NANDFLASH;
        info.flags = NVRAM_MTD_FLAG_WRITEABLE;
        info.size = (unsigned int)st.st_size;
        info.erasesize = NVRAM_MTD_ERASE_SIZE;
        info.writesize = NVRAM_MTD_WRITE_SIZE;
        info.oobsize = NVRAM_MTD_OOB_SIZE;
        memcpy(arg, &info, sizeof info);
        logf_("ioctl MEMGETINFO -> size=%u flags=%#x", info.size, info.flags);
        return 0;
    }
    if (ureq == (unsigned long)(unsigned int)MEMERASE) {
        struct erase_info_user e;
        memcpy(&e, arg, sizeof e);
        if (e.length) {
            unsigned char* buf = malloc(e.length);
            if (!buf) return -ENOMEM;
            memset(buf, 0xFF, e.length);
            pwrite(fd, buf, e.length, e.start);
            free(buf);
        }
        logf_("ioctl MEMERASE start=%u len=%u", e.start, e.length);
        return e.length ? NVRAM_MTD_ERASE_WRITTEN : 0;
    }
    /* AUXADC calibration device handler (platform header). */
    if (ureq == (unsigned long)(unsigned int)NVRAM_AUXADC_IOC_SET_SLOP ||
        ureq == (unsigned long)(unsigned int)NVRAM_AUXADC_IOC_SET_OFFSET ||
        ureq == (unsigned long)(unsigned int)NVRAM_AUXADC_IOC_SET_CAL) {
        unsigned n = (ureq == (unsigned long)(unsigned int)NVRAM_AUXADC_IOC_SET_CAL)
                             ? NVRAM_AUXADC_CAL_BYTES
                             : NVRAM_AUXADC_SLOP_BYTES;
        const unsigned char* p = (const unsigned char*)arg;
        char hex[3 * 36 + 1];
        int k;
        for (k = 0; k < (int)n && p; k++) snprintf(hex + 3 * k, 4, "%02x ", p[k]);
        hex[3 * k] = 0;
        logf_("ioctl adc %#lx %u bytes: %s", ureq, n, p ? hex : "(null)");
        return 0;
    }
    /* Mir3da accelerometer returns 0 for every command libhwm uses and
     * -EINVAL otherwise (platform header). */
    switch (ureq) {
        case NVRAM_GSENSOR_IOC_INIT:
        case NVRAM_GSENSOR_IOC_READ_CHIPINFO:
        case NVRAM_GSENSOR_IOC_READ_SENSORDATA:
        case NVRAM_GSENSOR_IOC_READ_OFFSET:
        case NVRAM_GSENSOR_IOC_READ_GAIN:
        case NVRAM_GSENSOR_IOC_READ_RAW_DATA:
        case NVRAM_GSENSOR_IOC_SET_CALI:
        case NVRAM_GSENSOR_IOC_GET_CALI:
        case NVRAM_GSENSOR_IOC_CLR_CALI:
        case NVRAM_GSENSOR_IOC_MIR3DA_CALIBRATION:
            logf_("ioctl gsensor %#lx", ureq);
            return 0;
        default:
            break;
    }
    int r = real_ioctl(fd, req, arg);
    logf_("ioctl %#lx -> %d", ureq, r);
    return r;
}

/* Property service and logd stand-ins: the phone's property values come from
 * the device header, and every access is logged for the comparison. */
struct prop {
    const char* key;
    const char* value;
};
static struct prop g_props[] = {{NVRAM_PROP_CRYPTO_STATE, "unencrypted"},
                                {NVRAM_PROP_VOLD_DECRYPT, ""},
                                {NVRAM_PROP_NVRAM_INIT, ""},
                                {NVRAM_PROP_WIFI_5G, ""},
                                {NULL, NULL}};

static struct mtkoss_config* g_cfg;
static int g_cfg_loaded;

static const struct mtkoss_config* test_config(void) {
    if (!g_cfg_loaded) {
        g_cfg_loaded = 1;
        g_cfg = mtkoss_config_load("nvram");
    }
    return g_cfg;
}

/* Weak so a test can supply its own property table. */
__attribute__((weak)) int property_get(const char* key, char* value, const char* default_value) {
    init_once();
    const char* configured = NULL;
    if (strcmp(key, NVRAM_PROP_HARDWARE) == 0)
        configured = mtkoss_config_str(test_config(), "hardware", NVRAM_DEFAULT_HARDWARE);
    else if (strcmp(key, NVRAM_PROP_COMBO_CHIPID) == 0)
        configured = mtkoss_config_str(test_config(), "combo_chipid", NVRAM_DEFAULT_COMBO_CHIPID);
    if (configured && configured[0]) {
        strcpy(value, configured);
        logf_("property_get %s -> \"%s\"", key, value);
        return (int)strlen(value);
    }
    for (int i = 0; g_props[i].key; i++) {
        if (strcmp(g_props[i].key, key) == 0 && g_props[i].value[0]) {
            strcpy(value, g_props[i].value);
            logf_("property_get %s -> \"%s\"", key, value);
            return (int)strlen(value);
        }
    }
    if (default_value)
        strcpy(value, default_value);
    else
        value[0] = 0;
    logf_("property_get %s -> default \"%s\"", key, value);
    return 0;
}

__attribute__((weak)) int property_set(const char* key, const char* value) {
    init_once();
    for (int i = 0; g_props[i].key; i++) {
        if (strcmp(g_props[i].key, key) == 0) {
            g_props[i].value = strdup(value);
            logf_("property_set %s = \"%s\"", key, value);
            return 0;
        }
    }
    logf_("property_set %s = \"%s\" (no slot)", key, value);
    return 0;
}

__attribute__((weak)) int __android_log_print(int prio, const char* tag, const char* fmt, ...) {
    char msg[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    logf_("log %s: %s", tag ? tag : "?", msg);
    return (int)strlen(msg);
}
