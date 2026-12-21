// SPDX-License-Identifier: Apache-2.0
/*
 * Emulated kernel for the libhwm differential test (LD_PRELOAD).
 *
 * Paths are redirected under $HWM_ROOT, every operation is logged to
 * $HWM_LOG, and the device nodes answer as the target kernel does. Which
 * kernel is modeled comes from the platform header nvram_kernel.h
 * (NVRAM_GSENSOR_MODEL_*): the node set itself is modeled by the test-world
 * filesystem (a node that setup_scenario.sh did not create fails open with
 * ENOENT, as on the phone).
 *
 *   /dev/gsensor    present when the platform builds a gsensor driver. The
 *                   ioctl behavior follows the platform's model:
 *                   - NVRAM_GSENSOR_MODEL_MIR3DA (k3.18): SET_CALI and
 *                     GET_CALI return 0, GET_CALI fills the 12-byte buffer
 *                     with a fixed pattern, anything else returns -EINVAL
 *                     (mir3da_cust.c:804-805).
 *                   - NVRAM_GSENSOR_MODEL_MC3410 (k4.9): SET_CALI accumulates
 *                     into the driver's software calibration and GET_CALI
 *                     returns the accumulated value (mc3410.c:2914-2916,
 *                     :2943-2945); a NULL argument gives -EINVAL; unknown
 *                     commands return -ENOIOCTLCMD, reported to userspace as
 *                     ENOTTY (mc3410.c:3101-3104, fs/ioctl.c:44-45).
 *   /dev/gyroscope  absent unless the test world creates it: open fails with
 *                   ENOENT, as on the phone.
 *   /dev/als_ps     same: absent on k3.18 (no alsps driver in the defconfig),
 *                   present on k4.9 (stk3x1x is built) when the test world
 *                   creates the node.
 *
 * FileOp_BackupToBinRegion_All is interposed with a fixed return so this
 * test compares libhwm only; libfile_op has its own test.
 *
 * Fault injection (one per run): HWM_FAULT=read makes the record reads
 * fail with EIO, HWM_FAULT=write makes the record writes fail with ENOSPC.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <unistd.h>

#include "nvram_kernel.h" /* platform ioctl numbers and gsensor behavior model */

static const char* const kPrefixes[] = {"/nvdata",   "/nvram", "/data",
                                        "/dev/block", "/sys/class/BOOT",
                                        "/dev/gsensor", "/dev/gyroscope",
                                        "/dev/als_ps", NULL};

static char g_root[512];
static int g_logfd = -1;
static int g_inited;
static const char* g_fault;

static int g_gsensor_fd = -1;
static int g_hwmon_fd[16];
static int g_hwmon_fds;

static __thread int g_logging;

/* bionic calls access("/dev/urandom") during libc init, before environ is
 * set up: an interposed function can run before getenv works.  Latch only
 * once HWM_ROOT is actually readable, and retry until then (sandbox.c does
 * the same); latching early would silence the whole shim. */
static void init_once(void) {
    if (g_inited) return;
    const char* r = getenv("HWM_ROOT");
    if (!r || !r[0]) return;
    snprintf(g_root, sizeof g_root, "%s", r);
    const char* l = getenv("HWM_LOG");
    if (l && l[0]) {
        /* raw syscalls: the logging path must not come back through the
         * intercepted open()/write(). */
        long fd = syscall(__NR_openat, AT_FDCWD, l, O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (fd >= 0) g_logfd = (int)fd;
    }
    g_fault = getenv("HWM_FAULT");
    g_inited = 1;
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

static void track_open(int fd, const char* path) {
    if (fd < 0 || !path) return;
    if (strcmp(path, "/dev/gsensor") == 0) g_gsensor_fd = fd;
    if (strstr(path, "HWMON_") && g_hwmon_fds < (int)(sizeof g_hwmon_fd / sizeof g_hwmon_fd[0]))
        g_hwmon_fd[g_hwmon_fds++] = fd;
}

static int is_hwmon_fd(int fd) {
    for (int i = 0; i < g_hwmon_fds; i++)
        if (g_hwmon_fd[i] == fd) return 1;
    return 0;
}

static void untrack_close(int fd) {
    if (fd == g_gsensor_fd) g_gsensor_fd = -1;
    for (int i = 0; i < g_hwmon_fds; i++) {
        if (g_hwmon_fd[i] == fd) {
            g_hwmon_fd[i] = g_hwmon_fd[--g_hwmon_fds];
            return;
        }
    }
}

static void hex_bytes(char* out, size_t outn, const unsigned char* p, size_t n) {
    size_t k = 0;
    out[0] = 0;
    for (size_t i = 0; i < n && k + 3 < outn; i++)
        k += (size_t)snprintf(out + k, outn - k, "%02x", p[i]);
}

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
    int fd = real_open(_p, flags, mode);
    logf_("open %s flags=%#x -> %d", path, flags, fd);
    track_open(fd, path);
    return fd;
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
    int fd = real_openat(dirfd, _p, flags, mode);
    logf_("openat %s flags=%#x -> %d", path, flags, fd);
    track_open(fd, path);
    return fd;
}

int __openat_2(int dirfd, const char* path, int flags) {
    if (!path) return -1;
    MAP(path);
    if (_p == path) {
        long fd = syscall(__NR_openat, dirfd, path, flags, 0);
        return (int)fd;
    }
    long fd = syscall(__NR_openat, dirfd, _p, flags, 0);
    logf_("openat %s flags=%#x -> %ld", path, flags, fd);
    track_open((int)fd, path);
    return (int)fd;
}

/* The rest of the filesystem calls libnvram makes on logical paths; without
 * them the host answers ENOENT for /data/... and the stock library takes its
 * restore-from-bin-region path, which is not what the phone does. */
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
    int r = real_rename(ob, nb);
    logf_("rename %s %s -> %d", o, n, r);
    return r;
}

/* Pinned clock (HWM_PIN_TIME) so two runs write identical bytes wherever a
 * timestamp lands. */
time_t time(time_t* t) {
    static __typeof__(time)* real_time;
    static time_t pinned;
    if (!pinned) {
        const char* v = getenv("HWM_PIN_TIME");
        if (v) pinned = (time_t)strtoul(v, NULL, 10);
    }
    if (pinned) {
        if (t) *t = pinned;
        return pinned;
    }
    if (!real_time) real_time = (__typeof__(time)*)dlsym(RTLD_NEXT, "time");
    return real_time(t);
}

/* Fortified entry points bionic uses internally. */
int __open_2(const char* path, int flags) {
    if (!path) return -1;
    int redirected = 0;
    MAP(path);
    redirected = _p != path;
    long fd = syscall(__NR_openat, AT_FDCWD, _p, flags, 0);
    if (redirected) {
        logf_("open %s flags=%#x -> %ld", path, flags, fd);
        track_open((int)fd, path);
    }
    return (int)fd;
}

int close(int fd) {
    REAL(close);
    if (fd == g_gsensor_fd || is_hwmon_fd(fd)) logf_("close %d", fd);
    untrack_close(fd);
    return real_close(fd);
}

ssize_t read(int fd, void* buf, size_t n) {
    REAL(read);
    ssize_t r = real_read(fd, buf, n);
    if (is_hwmon_fd(fd)) logf_("read fd=%d n=%zu -> %zd", fd, n, r);
    return r;
}

/* The read fault lives here, not in read(): libhwm reads its record through
 * __read_chk while libnvram's own checksum loop uses plain read(), and
 * faulting those would make NVM_GetFileDesc fail before libhwm's read is
 * ever reached. */
ssize_t __read_chk(int fd, void* buf, size_t count, size_t buflen) {
    static ssize_t (*real_chk)(int, void*, size_t, size_t);
    if (!real_chk) real_chk = (ssize_t(*)(int, void*, size_t, size_t))dlsym(RTLD_NEXT, "__read_chk");
    if (g_fault && strcmp(g_fault, "read") == 0 && is_hwmon_fd(fd)) {
        logf_("__read_chk fd=%d count=%zu buflen=%zu fault=read -> -1 EIO", fd, count, buflen);
        errno = EIO;
        return -1;
    }
    ssize_t r = real_chk(fd, buf, count, buflen);
    if (is_hwmon_fd(fd)) logf_("__read_chk fd=%d count=%zu buflen=%zu -> %zd", fd, count, buflen, r);
    return r;
}

ssize_t write(int fd, const void* buf, size_t n) {
    REAL(write);
    if (g_fault && strcmp(g_fault, "write") == 0 && is_hwmon_fd(fd)) {
        logf_("write fd=%d n=%zu fault=write -> -1 ENOSPC", fd, n);
        errno = ENOSPC;
        return -1;
    }
    ssize_t r = real_write(fd, buf, n);
    if (is_hwmon_fd(fd)) {
        char hex[3 * 64 + 1];
        hex_bytes(hex, sizeof hex, (const unsigned char*)buf, n > 64 ? 64 : n);
        logf_("write fd=%d n=%zu -> %zd bytes=%s", fd, n, r, hex);
    }
    return r;
}

off_t lseek(int fd, off_t off, int whence) {
    REAL(lseek);
    off_t r = real_lseek(fd, off, whence);
    if (is_hwmon_fd(fd)) logf_("lseek fd=%d off=%lld whence=%d -> %lld", fd, (long long)off, whence,
                               (long long)r);
    return r;
}

int ioctl(int fd, int req, ...) {
    va_list ap;
    va_start(ap, req);
    void* arg = va_arg(ap, void*);
    va_end(ap);
    unsigned long ureq = (unsigned long)(unsigned int)req;
    if (fd == g_gsensor_fd) {
#if defined(NVRAM_GSENSOR_MODEL_MC3410)
        /* mc3410-new model: SET_CALI accumulates into the driver's software
         * calibration, GET_CALI returns it (mc3410.c:2914-2916, :2943-2945;
         * storage zeroed at :1391). NULL argument: -EINVAL. Unknown command:
         * -ENOIOCTLCMD, reported as ENOTTY (mc3410.c:3101-3104,
         * fs/ioctl.c:44-45). */
        static int32_t cali_sw[3];
        if (ureq == NVRAM_GSENSOR_IOC_SET_CALI) {
            if (!arg) {
                logf_("ioctl gsensor SET_CALI NULL -> -1 EINVAL");
                errno = EINVAL;
                return -1;
            }
            char hex[3 * 12 + 1];
            hex_bytes(hex, sizeof hex, (const unsigned char*)arg, 12);
            logf_("ioctl gsensor SET_CALI args=%s", hex);
            const int32_t* v = (const int32_t*)arg;
            cali_sw[0] += v[0];
            cali_sw[1] += v[1];
            cali_sw[2] += v[2];
            return 0;
        }
        if (ureq == NVRAM_GSENSOR_IOC_GET_CALI) {
            if (!arg) {
                logf_("ioctl gsensor GET_CALI NULL -> -1 EINVAL");
                errno = EINVAL;
                return -1;
            }
            memcpy(arg, cali_sw, sizeof cali_sw);
            logf_("ioctl gsensor GET_CALI -> {%d, %d, %d}", cali_sw[0], cali_sw[1], cali_sw[2]);
            return 0;
        }
        logf_("ioctl gsensor req=%#lx -> -1 %s", ureq, NVRAM_GSENSOR_IOC_UNKNOWN_ERRNAME);
        errno = NVRAM_GSENSOR_IOC_UNKNOWN_ERRNO;
        return -1;
#else
        /* mir3da model (k3.18). */
        if (ureq == NVRAM_GSENSOR_IOC_SET_CALI) {
            char hex[3 * 12 + 1];
            hex_bytes(hex, sizeof hex, (const unsigned char*)arg, 12);
            logf_("ioctl gsensor SET_CALI args=%s", hex);
            return 0; /* mir3da_cust.c: writeCalibration success */
        }
        if (ureq == NVRAM_GSENSOR_IOC_GET_CALI) {
            /* Fixed pattern so both libraries convert the same bytes. */
            int v[3] = {1000, -1000, 12345};
            memcpy(arg, v, sizeof v);
            logf_("ioctl gsensor GET_CALI -> {1000, -1000, 12345}");
            return 0; /* mir3da_cust.c: readCalibration success */
        }
        logf_("ioctl gsensor req=%#lx -> -1 %s", ureq, NVRAM_GSENSOR_IOC_UNKNOWN_ERRNAME);
        errno = NVRAM_GSENSOR_IOC_UNKNOWN_ERRNO;
        return -1;
#endif
    }
    logf_("ioctl fd=%d req=%#lx -> -1 ENOTTY", fd, ureq);
    errno = ENOTTY;
    return -1;
}

void sync(void) {
    logf_("sync");
}

/* Isolates this test from libfile_op: fixed answer, logged. */
bool FileOp_BackupToBinRegion_All(void) {
    logf_("FileOp_BackupToBinRegion_All -> 0");
    return false;
}

__attribute__((weak)) int property_get(const char* key, char* value, const char* default_value) {
    init_once();
    /* ro.hardware selects the fstab the stock libnvram reads; the run script
     * passes the device's configured value (nvram.conf), as setup_scenario.sh
     * uses to name the fstab file it installs. */
    const char* hw = getenv("HWM_HARDWARE");
    if (strcmp(key, "ro.hardware") == 0 && hw && hw[0]) {
        strcpy(value, hw);
    } else if (default_value) {
        strcpy(value, default_value);
    } else {
        value[0] = 0;
    }
    logf_("property_get %s -> \"%s\"", key, value);
    return (int)strlen(value);
}

__attribute__((weak)) int __android_log_print(int prio, const char* tag, const char* fmt, ...) {
    char msg[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    logf_("log prio=%d %s: %s", prio, tag ? tag : "?", msg);
    return (int)strlen(msg);
}
