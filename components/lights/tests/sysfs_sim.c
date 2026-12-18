// SPDX-License-Identifier: Apache-2.0
/*
 * LD_PRELOAD shim that turns the process into a virtual sysfs for the lights
 * HAL, so the stock blob and the replacement can be driven over identical
 * inputs and their kernel-visible behaviour compared byte for byte.
 *
 * Everything under /sys/class/leds is virtualised:
 *   open()      - succeeds only for paths listed in $LEDSIM_FIXTURE and returns
 *                 a synthetic fd (no host fd is consumed, so fd numbers - and
 *                 therefore the logged fd numbers - are identical across runs).
 *   write()     - appends to the virtual file's content.
 *   close()     - recorded.
 *   access()    - F_OK answers "is this path in the fixture", R_OK|W_OK answers
 *                 whether the fixture marks the path writable.
 *   nanosleep() - recorded and *not* slept, so a 300 ms blink delay costs
 *                 nothing while the trace still carries the requested duration.
 *   __android_log_print() - recorded fully formatted.
 *
 * Fixture format, one line per path:
 *     <state><TAB><path><TAB><initial content>
 * where <state> is "rw" (exists, writable) or "ro" (exists, open() for
 * writing fails with EACCES).  A path with no line does not exist.
 *
 * Events go to $LEDSIM_TRACE.  At exit the final content of every virtual file
 * that was opened is appended as FILE lines.
 */

#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define FAKE_FD_BASE 0x40000000
#define MAX_FILES 64
#define MAX_CONTENT 256
#define MAX_PATH 256

static int sim_open(const char* path, int flags, ...);
static int sim_access(const char* path, int amode);
static ssize_t sim_write(int fd, const void* buf, size_t count);
static int sim_close(int fd);

struct vfile {
    char path[MAX_PATH];
    char content[MAX_CONTENT];
    int writable;
    int touched;
};

static struct vfile files[MAX_FILES];
static int nfiles;
static int loaded;
static int trace_fd = -1;

static int (*real_open)(const char*, int, ...);
static int (*real_close)(int);
static ssize_t (*real_write)(int, const void*, size_t);
static int (*real_access)(const char*, int);

static void load_reals(void) {
    if (!real_open) real_open = (int (*)(const char*, int, ...))dlsym(RTLD_NEXT, "open");
    if (!real_close) real_close = (int (*)(int))dlsym(RTLD_NEXT, "close");
    if (!real_write) real_write = (ssize_t(*)(int, const void*, size_t))dlsym(RTLD_NEXT, "write");
    if (!real_access) real_access = (int (*)(const char*, int))dlsym(RTLD_NEXT, "access");
}

static int is_virtual(const char* path) {
    return path && strncmp(path, "/sys/class/leds/", 16) == 0;
}

static void open_trace(void) {
    const char* p;

    if (trace_fd >= 0) return;
    load_reals();
    p = getenv("LEDSIM_TRACE");
    if (!p) return;
    trace_fd = real_open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644);
}

static void emit(const char* fmt, ...) {
    char line[1024];
    va_list ap;
    int n;

    open_trace();
    if (trace_fd < 0) return;
    va_start(ap, fmt);
    n = vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (n > 0) real_write(trace_fd, line, (size_t)n);
}

static void load_fixture(void) {
    const char* path = getenv("LEDSIM_FIXTURE");
    FILE* fp = path ? fopen(path, "r") : NULL;
    char buf[1024];

    loaded = 1;
    while (fp && fgets(buf, sizeof(buf), fp) && nfiles < MAX_FILES) {
        char* state = buf;
        char* col = strchr(buf, '\t');
        char* content;
        size_t len;

        if (!col) continue;
        *col++ = '\0';
        content = strchr(col, '\t');
        if (!content) continue;
        *content++ = '\0';
        len = strlen(content);
        while (len && (content[len - 1] == '\n' || content[len - 1] == '\r')) content[--len] = '\0';

        snprintf(files[nfiles].path, MAX_PATH, "%s", col);
        snprintf(files[nfiles].content, MAX_CONTENT, "%s", content);
        files[nfiles].writable = (strcmp(state, "rw") == 0);
        files[nfiles].touched = 0;
        nfiles++;
    }
    if (fp) fclose(fp);
}

static struct vfile* find_path(const char* path) {
    int i;

    if (!loaded) load_fixture();
    for (i = 0; i < nfiles; i++)
        if (!strcmp(files[i].path, path)) return &files[i];
    return NULL;
}

static struct vfile* find_fd(int fd) {
    int idx = fd - FAKE_FD_BASE;

    if (fd < FAKE_FD_BASE || idx < 0 || idx >= nfiles) return NULL;
    return &files[idx];
}

static int sim_open(const char* path, int flags, ...) {
    struct vfile* f;

    load_reals();
    if (!is_virtual(path)) return real_open(path, flags, 0);

    f = find_path(path);
    if (!f) {
        emit("OPEN %s => ENOENT\n", path);
        errno = ENOENT;
        return -1;
    }
    if ((flags & O_ACCMODE) != O_RDONLY && !f->writable) {
        emit("OPEN %s flags=%d => EACCES\n", path, flags);
        errno = EACCES;
        return -1;
    }
    f->touched = 1;
    emit("OPEN %s flags=%d => fd\n", path, flags);
    return FAKE_FD_BASE + (int)(f - files);
}

static int sim_access(const char* path, int amode) {
    struct vfile* f;

    load_reals();
    if (!is_virtual(path)) return real_access(path, amode);

    f = find_path(path);
    if (!f) {
        emit("ACCESS %s mode=%d => ENOENT\n", path, amode);
        errno = ENOENT;
        return -1;
    }
    if ((amode & W_OK) && !f->writable) {
        emit("ACCESS %s mode=%d => EACCES\n", path, amode);
        errno = EACCES;
        return -1;
    }
    emit("ACCESS %s mode=%d => ok\n", path, amode);
    return 0;
}

static ssize_t sim_write(int fd, const void* buf, size_t count) {
    struct vfile* f = find_fd(fd);
    size_t used;

    load_reals();
    if (!f) return real_write(fd, buf, count);

    used = strlen(f->content);
    if (used + count < MAX_CONTENT) {
        memcpy(f->content + used, buf, count);
        f->content[used + count] = '\0';
    }
    emit("WRITE %s [%.*s]\n", f->path, (int)count, (const char*)buf);
    return (ssize_t)count;
}

static int sim_close(int fd) {
    struct vfile* f = find_fd(fd);

    load_reals();
    if (!f) return real_close(fd);

    emit("CLOSE %s\n", f->path);
    return 0;
}

int open(const char* path, int flags, ...) {
    return sim_open(path, flags, 0);
}

int openat(int dirfd, const char* path, int flags, ...) {
    (void)dirfd;
    return sim_open(path, flags, 0);
}

int access(const char* path, int amode) {
    return sim_access(path, amode);
}

ssize_t write(int fd, const void* buf, size_t count) {
    return sim_write(fd, buf, count);
}

int close(int fd) {
    return sim_close(fd);
}

int nanosleep(const struct timespec* req, struct timespec* rem) {
    (void)rem;
    emit("NANOSLEEP %ld.%09ld\n", (long)req->tv_sec, (long)req->tv_nsec);
    return 0;
}

int __android_log_print(int prio, const char* tag, const char* fmt, ...) {
    char msg[1024];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    emit("LOG %d %s %s", prio, tag ? tag : "(null)", msg);
    return 1;
}

int __android_log_vprint(int prio, const char* tag, const char* fmt, va_list ap) {
    char msg[1024];

    vsnprintf(msg, sizeof(msg), fmt, ap);
    emit("LOG %d %s %s", prio, tag ? tag : "(null)", msg);
    return 1;
}

__attribute__((destructor)) static void dump_files(void) {
    int i;

    for (i = 0; i < nfiles; i++)
        if (files[i].touched) emit("FILE %s content=[%s]\n", files[i].path, files[i].content);
}
