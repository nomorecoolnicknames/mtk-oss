// SPDX-License-Identifier: Apache-2.0
/*
 * LD_PRELOAD shim for the GPS differential tests: routes the HAL's /dev/gps
 * and /data files into a per-run temporary directory, models the kernel's
 * single-buffer read semantics with a pipe, and records the calls the HAL
 * makes so the tests can check the emulated answers.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <unistd.h>

#include "gps_framework.h"

static int gps_r = -1;
static int gps_w = -1;
static int trace_fd = -1;
static int trace_opened;

static int (*real_open)(const char*, int, ...);
static int (*real_openat)(int, const char*, int, ...);
static ssize_t (*real_read)(int, void*, size_t);
static ssize_t (*real_write)(int, const void*, size_t);
static int (*real_bind)(int, const struct sockaddr*, socklen_t);
static ssize_t (*real_sendto)(int, const void*, size_t, int, const struct sockaddr*, socklen_t);
static int (*real_access)(const char*, int);
static int (*real_property_get)(const char*, char*, const char*);
static int (*real_unlink)(const char*);

static void init_real(void) {
    if (!real_open) real_open = (int (*)(const char*, int, ...))dlsym(RTLD_NEXT, "open");
    if (!real_openat) real_openat = (int (*)(int, const char*, int, ...))dlsym(RTLD_NEXT, "openat");
    if (!real_read) real_read = (ssize_t(*)(int, void*, size_t))dlsym(RTLD_NEXT, "read");
    if (!real_write) real_write = (ssize_t(*)(int, const void*, size_t))dlsym(RTLD_NEXT, "write");
    if (!real_bind)
        real_bind = (int (*)(int, const struct sockaddr*, socklen_t))dlsym(RTLD_NEXT, "bind");
    if (!real_sendto)
        real_sendto = (ssize_t(*)(int, const void*, size_t, int, const struct sockaddr*,
                                  socklen_t))dlsym(RTLD_NEXT, "sendto");
    if (!real_access) real_access = (int (*)(const char*, int))dlsym(RTLD_NEXT, "access");
    if (!real_property_get)
        real_property_get =
                (int (*)(const char*, char*, const char*))dlsym(RTLD_NEXT, "property_get");
    if (!real_unlink) real_unlink = (int (*)(const char*))dlsym(RTLD_NEXT, "unlink");
}

static const char* sim_root(void) {
    const char* r = getenv("GPSSIM_ROOT");
    return (r && *r) ? r : "/tmp/mtkoss-gps";
}

static void emit(const char* fmt, ...) {
    char line[2048];
    va_list ap;
    int n;

    init_real();
    if (!trace_opened) {
        const char* p = getenv("GPSSIM_TRACE");
        trace_opened = 1;
        if (p && *p) trace_fd = real_open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    }
    if (trace_fd < 0) return;
    va_start(ap, fmt);
    n = vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (n > 0) {
        if (n > (int)sizeof(line)) n = (int)sizeof(line);
        (void)real_write(trace_fd, line, (size_t)n);
    }
}

static void rewrite_data_path(const char* path, char* out, size_t outsz) {
    const char* root = sim_root();
    if (!strncmp(path, "/data/gps_mnl/", 14))
        snprintf(out, outsz, "%s/%s", root, path + 14);
    else if (!strncmp(path, "/data/misc/gps/", 15))
        snprintf(out, outsz, "%s/%s", root, path + 15);
    else if (!strcmp(path, "/data/misc/codec_sock"))
        snprintf(out, outsz, "%s/codec_sock", root);
    else
        snprintf(out, outsz, "%s", path);
}

static void rewrite_sockaddr_path(const char* path, char* out, size_t outsz) {
    rewrite_data_path(path, out, outsz);
}

static int sim_open(const char* path, int flags, mode_t mode) {
    init_real();
    if (!strcmp(path, "/dev/gps")) {
        int p[2];
        if (pipe(p) != 0) {
            int e = errno;
            emit("OPEN /dev/gps flags=%d => -1 errno=%d\n", flags, e);
            errno = e;
            return -1;
        }
        gps_r = p[0];
        gps_w = p[1];
        emit("OPEN /dev/gps flags=%d => fd\n", flags);
        return p[0];
    }
    if (!strncmp(path, "/data/gps_mnl/", 14) || !strncmp(path, "/data/misc/gps/", 15) ||
        !strcmp(path, "/data/misc/codec_sock")) {
        char tmp[512];
        rewrite_data_path(path, tmp, sizeof(tmp));
        return real_open(tmp, flags, mode);
    }
    return real_open(path, flags, mode);
}

int open(const char* path, int flags, ...) {
    va_list ap;
    mode_t mode = 0;
    if (flags & O_CREAT) {
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    return sim_open(path, flags, mode);
}

int openat(int dirfd, const char* path, int flags, ...) {
    va_list ap;
    mode_t mode = 0;
    init_real();
    if (flags & O_CREAT) {
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    if (!strcmp(path, "/dev/gps") || !strncmp(path, "/data/gps_mnl/", 14) ||
        !strncmp(path, "/data/misc/gps/", 15) || !strcmp(path, "/data/misc/codec_sock"))
        return sim_open(path, flags, mode);
    return real_openat(dirfd, path, flags, mode);
}

int access(const char* path, int mode) {
    char tmp[512];
    init_real();
    if (!strncmp(path, "/data/gps_mnl/", 14) || !strncmp(path, "/data/misc/gps/", 15) ||
        !strcmp(path, "/data/misc/codec_sock")) {
        rewrite_data_path(path, tmp, sizeof(tmp));
        return real_access(tmp, mode);
    }
    return real_access(path, mode);
}

int unlink(const char* path) {
    char tmp[512];
    init_real();
    if (!strncmp(path, "/data/gps_mnl/", 14) || !strncmp(path, "/data/misc/gps/", 15) ||
        !strcmp(path, "/data/misc/codec_sock")) {
        rewrite_data_path(path, tmp, sizeof(tmp));
        return real_unlink(tmp);
    }
    return real_unlink(path);
}

int property_get(const char* name, char* value, const char* def) {
    const char* v;
    int len = 0;

    init_real();
    v = getenv(name);
    if (v) {
        snprintf(value, 92, "%s", v);
        len = (int)strlen(value);
    } else if (!strcmp(name, GPS_PROP_CHIPID)) {
        snprintf(value, 92, "%s", "0x6735");
        len = (int)strlen(value);
    } else if (!strcmp(name, GPS_PROP_MNL)) {
        snprintf(value, 92, "%s", "000");
        len = (int)strlen(value);
    } else if (def) {
        snprintf(value, 92, "%s", def);
        len = (int)strlen(value);
    } else {
        value[0] = 0;
        len = 0;
    }
    emit("PROPERTY %s => %s len=%d\n", name, value, len);
    return len;
}

int bind(int fd, const struct sockaddr* sa, socklen_t len) {
    init_real();
    if (sa && sa->sa_family == AF_UNIX) {
        const struct sockaddr_un* un = (const struct sockaddr_un*)sa;
        if (un->sun_path[0]) {
            struct sockaddr_un u;
            char path[512];
            memset(&u, 0, sizeof(u));
            u.sun_family = AF_UNIX;
            rewrite_sockaddr_path(un->sun_path, path, sizeof(path));
            snprintf(u.sun_path, sizeof(u.sun_path), "%s", path);
            return real_bind(fd, (struct sockaddr*)&u,
                             (socklen_t)(sizeof(sa_family_t) + strlen(u.sun_path) + 1));
        }
    }
    return real_bind(fd, sa, len);
}

ssize_t sendto(int fd, const void* buf, size_t n, int flags, const struct sockaddr* sa,
               socklen_t len) {
    init_real();
    if (sa && sa->sa_family == AF_UNIX) {
        const struct sockaddr_un* un = (const struct sockaddr_un*)sa;
        if (un->sun_path[0]) {
            struct sockaddr_un u;
            char path[512];
            memset(&u, 0, sizeof(u));
            u.sun_family = AF_UNIX;
            rewrite_sockaddr_path(un->sun_path, path, sizeof(path));
            snprintf(u.sun_path, sizeof(u.sun_path), "%s", path);
            return real_sendto(fd, buf, n, flags, (struct sockaddr*)&u,
                               (socklen_t)(sizeof(sa_family_t) + strlen(u.sun_path) + 1));
        }
    }
    return real_sendto(fd, buf, n, flags, sa, len);
}

ssize_t read(int fd, void* buf, size_t n) {
    ssize_t r;
    int e;

    init_real();
    r = real_read(fd, buf, n);
    if (fd == gps_r) {
        e = errno;
        if (r < 0)
            emit("READ /dev/gps len=%zu => -1 errno=%d\n", n, e);
        else
            emit("READ /dev/gps len=%zu => %zd\n", n, r);
        errno = e;
    }
    return r;
}

/* Helper for the test driver: write an NMEA fixture into the pipe. */
int sim_gps_write(const char* data, size_t n) {
    return gps_w >= 0 ? (int)write(gps_w, data, n) : -1;
}
