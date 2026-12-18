// SPDX-License-Identifier: Apache-2.0
/*
 * LD_PRELOAD stand-in for /proc/ged. It answers the GED bridge ioctls from the
 * kernel side and logs every call; both the stock module and the replacement
 * run against it.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

#include "graphics_ged.h"

typedef struct ged_bridge_package ged_pkg;
#define GED_MAGIC_NR(cmd) (((unsigned int)(cmd)) & 0xff)

/* The fake log handle the kernel would hand back. */
#define EMU_LOG_HANDLE 0x4001

static int (*real_open)(const char*, int, ...);
static int (*real_openat)(int, const char*, int, ...);
static int (*real_close)(int);
static int (*real_ioctl)(int, int, ...);

static int g_logfd = -1;
static int g_inited;
/* Each open() gets its own descriptor; ioctl() is recognised by membership. */
#define MAXGED 32
static int g_gedfd[MAXGED];
static int g_nged;

/* Plain write(2): L() can run inside interposed open()/close() from stdio. */
static void L(const char* fmt, ...) {
    char buf[512];
    int n;
    va_list ap;

    if (g_logfd < 0) return;
    va_start(ap, fmt);
    n = vsnprintf(buf, sizeof(buf) - 1, fmt, ap);
    va_end(ap);
    if (n > 0) {
        buf[n++] = '\n';
        (void)write(g_logfd, buf, n);
    }
}

static void init(void) {
    const char* p;

    /* g_inited is set before anything that can re-enter: dlsym() allocates and
     * open() is interposed, so the flag has to be up first. */
    if (g_inited) return;
    g_inited = 1;
    real_open = dlsym(RTLD_NEXT, "open");
    real_openat = dlsym(RTLD_NEXT, "openat");
    real_close = dlsym(RTLD_NEXT, "close");
    real_ioctl = dlsym(RTLD_NEXT, "ioctl");
    p = getenv("T5_LOG");
    if (p && real_openat) g_logfd = real_openat(AT_FDCWD, p, O_WRONLY | O_CREAT | O_APPEND, 0644);
}

__attribute__((constructor)) static void emul_ctor(void) {
    init();
}

/* A printable copy of an in-buffer field, for the log only. */
static void quote(char* dst, size_t n, const char* s, int maxlen) {
    int i;

    if (!s) {
        snprintf(dst, n, "(null)");
        return;
    }
    for (i = 0; i < maxlen && i < (int)n - 1 && s[i]; i++) {
        unsigned char c = (unsigned char)s[i];
        dst[i] = (c >= 32 && c < 127) ? (char)c : '.';
    }
    dst[i] = 0;
}

static int is_ged_path(const char* p) {
    return p && strcmp(p, GED_PROC_DEVICE_PATH) == 0;
}

static int is_ged_fd(int fd) {
    int i;

    for (i = 0; i < g_nged; i++)
        if (g_gedfd[i] == fd) return 1;
    return 0;
}

static void drop_ged_fd(int fd) {
    int i;

    for (i = 0; i < g_nged; i++) {
        if (g_gedfd[i] == fd) {
            g_gedfd[i] = g_gedfd[--g_nged];
            return;
        }
    }
}

static int open_ged(void) {
    int fd = real_open("/dev/null", O_RDWR);

    if (fd >= 0 && g_nged < MAXGED) {
        g_gedfd[g_nged++] = fd;
        L("open /proc/ged -> ok");
    } else {
        L("open /proc/ged -> failed");
    }
    return fd;
}

int open(const char* path, int flags, ...) {
    mode_t m = 0;
    va_list ap;

    init();
    va_start(ap, flags);
    m = va_arg(ap, int);
    va_end(ap);
    if (is_ged_path(path)) return open_ged();
    return real_open(path, flags, m);
}

int open64(const char* path, int flags, ...) {
    mode_t m = 0;
    va_list ap;

    init();
    va_start(ap, flags);
    m = va_arg(ap, int);
    va_end(ap);
    if (is_ged_path(path)) return open_ged();
    return real_open(path, flags, m);
}

int openat(int dirfd, const char* path, int flags, ...) {
    mode_t m = 0;
    va_list ap;

    init();
    va_start(ap, flags);
    m = va_arg(ap, int);
    va_end(ap);
    if (is_ged_path(path)) return open_ged();
    return real_openat(dirfd, path, flags, m);
}

/* bionic's two-argument open() goes through the fortified helpers. */
int t5_open_2(const char* path, int flags) __asm__("__open_2");
int t5_open_2(const char* path, int flags) {
    init();
    if (is_ged_path(path)) return open_ged();
    return real_open(path, flags, 0);
}

int t5_openat_2(int dirfd, const char* path, int flags) __asm__("__openat_2");
int t5_openat_2(int dirfd, const char* path, int flags) {
    init();
    if (is_ged_path(path)) return open_ged();
    return real_openat(dirfd, path, flags, 0);
}

int close(int fd) {
    init();
    if (is_ged_fd(fd)) {
        L("close /proc/ged");
        drop_ged_fd(fd);
    }
    return real_close(fd);
}

int t5_ioctl(int fd, int req, ...) __asm__("ioctl");
int t5_ioctl(int fd, int req, ...) {
    va_list ap;
    ged_pkg* p = NULL;
    char text[80];
    unsigned int fn = GED_MAGIC_NR(req);

    init();
    va_start(ap, req);
    p = va_arg(ap, ged_pkg*);
    va_end(ap);

    /* GED_IOWR(nr) == _IOWR('g', nr, 0x18) == 0xc01867nn */
    if (!is_ged_fd(fd) || ((unsigned int)req & 0xffffff00U) != 0xc0186700U)
        return real_ioctl(fd, req, p);

    if (!p) {
        L("ioctl cmd=%08x fn=%u bad-package", (unsigned)req, fn);
        return -1;
    }

    switch (fn) {
        case GED_CMD_LOG_BUF_GET:
            quote(text, sizeof(text), (const char*)p->in, p->in_size);
            L("ioctl LOG_BUF_GET insz=%d outsz=%d name=\"%s\"", p->in_size, p->out_size, text);
            if (p->out && p->out_size >= 8) {
                int* o = (int*)p->out;
                o[0] = 0;              /* eError = GED_OK */
                o[1] = EMU_LOG_HANDLE; /* hLogBuf, non-NULL */
            }
            break;
        case GED_CMD_LOG_BUF_WRITE: {
            const struct ged_bridge_in_logbufwrite* w =
                    (const struct ged_bridge_in_logbufwrite*)p->in;
            quote(text, sizeof(text), w->text, (int)sizeof(w->text));
            L("ioctl LOG_BUF_WRITE insz=%d outsz=%d handle=%d attrs=%d text=\"%s\"", p->in_size,
              p->out_size, w->handle, w->attrs, text);
            if (p->out && p->out_size >= 4) *(int*)p->out = 0; /* eError = GED_OK */
            break;
        }
        case GED_CMD_LOG_BUF_RESET:
            L("ioctl LOG_BUF_RESET insz=%d outsz=%d handle=%d", p->in_size, p->out_size,
              p->in ? *(int*)p->in : -1);
            if (p->out && p->out_size >= 4) *(int*)p->out = 0;
            break;
        case GED_CMD_QUERY_INFO: {
            int info = p->in ? *(int*)p->in : -1;
            /* Any deterministic value exercises the caller. */
            int val = info >= 0 ? (7 * info + 300) : -1;
            L("ioctl QUERY_INFO insz=%d outsz=%d info=%d -> %d", p->in_size, p->out_size, info,
              val);
            if (p->out && p->out_size >= 4) *(int*)p->out = val;
            break;
        }
        case GED_CMD_DVFS_PROBE:
            L("ioctl DVFS_PROBE insz=%d outsz=%d pid-positive=%d", p->in_size, p->out_size,
              (p->in && *(int*)p->in > 0) ? 1 : 0);
            if (p->out && p->out_size >= 4) *(int*)p->out = 0; /* eError = GED_OK */
            break;
        default:
            L("ioctl cmd=%08x fn=%u (not modelled) insz=%d outsz=%d", (unsigned)req, fn, p->in_size,
              p->out_size);
            return -1;
    }
    return 0;
}

/*
 * t5_mark - the probe writes a marker line into the same log before each case,
 * so the comparison can say which case produced which kernel calls.
 */
void t5_mark(const char* what) {
    init();
    L("== %s", what);
}

/* The stock libgpu_aux needs __pthread_gettid from a newer bionic; provide it. */
int __pthread_gettid(void* t) __asm__("__pthread_gettid");
int __pthread_gettid(void* t) {
    (void)t;
    return (int)gettid();
}
