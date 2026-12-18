// SPDX-License-Identifier: Apache-2.0
/*
 * LD_PRELOAD emulator for the sensors HAL differential test.
 *
 * It turns the process into a virtual device tree described by a fixture and
 * records every kernel-boundary call so the stock blob and the replacement
 * can be driven over the same inputs and compared.
 *
 * Fixture lines (TAB separated):
 *     rw   <path>   <initial text>   writable sysfs-like file
 *     ro   <path>   <initial text>   exists, writes refused with EACCES
 *     ev   <path>   <file>           evdev device backed by a real pipe
 *     chr  <path>   -                character device; read answers EAGAIN
 * A path with no line does not exist: under /dev, /sys, /data or /proc the
 * answer is ENOENT, so the build host's files cannot leak into the test world.
 *
 * Recorded in $TRACE_OUT:
 *     OPEN <path> flags=<n> => fd|ENOENT|EACCES
 *     READ <path> want=<n> got=<n> <hex>
 *     WRITE <path> <text>
 *     IOCTL <path> req=<hex> arg=<hex> => ENOTTY
 *     CLOSE <path>
 *     ACCESS <path> mode=<n> => ok|ENOENT|EACCES
 *     POLL <n> timeout=<ms> => ...
 *     LOG <prio> <tag> <message>
 *     FILE <path> content=<final text>
 */

#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define FAKE_FD_BASE 0x40000000
#define MAX_FILES 128
#define MAX_CONTENT 512
#define MAX_PATH 256
#define MAX_EVDATA 65536
#define MAX_POLLFDS 64

enum file_type { F_TEXT, F_EVDEV, F_CHR };

struct vfile {
    char path[MAX_PATH];
    char content[MAX_CONTENT];
    enum file_type type;
    int writable;
    int touched;
    size_t pos;
    unsigned char ev[MAX_EVDATA];
    size_t ev_len;
    int ev_rfd;
    int ev_wfd;
};

static struct vfile files[MAX_FILES];
static int nfiles;
static int loaded;
static int trace_fd = -1;

static int (*real_open)(const char*, int, ...);
static int (*real_close)(int);
static ssize_t (*real_read)(int, void*, size_t);
static ssize_t (*real_write)(int, const void*, size_t);
static int (*real_access)(const char*, int);
static int (*real_ioctl)(int, int, ...);
static int (*real_poll)(struct pollfd*, nfds_t, int);

static void load_reals(void) {
    if (!real_open) real_open = (int (*)(const char*, int, ...))dlsym(RTLD_NEXT, "open");
    if (!real_close) real_close = (int (*)(int))dlsym(RTLD_NEXT, "close");
    if (!real_read) real_read = (ssize_t(*)(int, void*, size_t))dlsym(RTLD_NEXT, "read");
    if (!real_write) real_write = (ssize_t(*)(int, const void*, size_t))dlsym(RTLD_NEXT, "write");
    if (!real_access) real_access = (int (*)(const char*, int))dlsym(RTLD_NEXT, "access");
    if (!real_ioctl) real_ioctl = (int (*)(int, int, ...))dlsym(RTLD_NEXT, "ioctl");
    if (!real_poll) real_poll = (int (*)(struct pollfd*, nfds_t, int))dlsym(RTLD_NEXT, "poll");
}

static void open_trace(void) {
    const char* p;

    if (trace_fd >= 0) return;
    load_reals();
    p = getenv("TRACE_OUT");
    if (!p) return;
    trace_fd = real_open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644);
}

static void emit(const char* fmt, ...) {
    char line[4096];
    va_list ap;
    int n;

    open_trace();
    if (trace_fd < 0) return;
    va_start(ap, fmt);
    n = vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (n > 0) real_write(trace_fd, line, (size_t)n);
}

static void emit_hex(const unsigned char* p, size_t n) {
    static const char digits[] = "0123456789abcdef";
    char out[3 * 1024 + 1];
    size_t i, o = 0;
    size_t lim = n < 1024 ? n : 1024;

    for (i = 0; i < lim; i++) {
        out[o++] = digits[p[i] >> 4];
        out[o++] = digits[p[i] & 15];
    }
    out[o] = '\0';
    emit(" %s\n", out);
}

static int is_device_path(const char* path) {
    return path && (!strncmp(path, "/dev/", 5) || !strncmp(path, "/sys/", 5) ||
                    !strncmp(path, "/data/", 6) || !strncmp(path, "/proc/", 6));
}

static void load_fixture(void) {
    const char* path = getenv("TRACE_FIXTURE");
    FILE* fp;
    char buf[1024];

    if (!path) return;
    loaded = 1;
    fp = fopen(path, "r");
    while (fp && fgets(buf, sizeof(buf), fp) && nfiles < MAX_FILES) {
        char* type = buf;
        char* col = strchr(buf, '\t');
        char* extra;
        size_t len;

        if (!col) continue;
        *col++ = '\0';
        extra = strchr(col, '\t');
        if (extra) *extra++ = '\0';
        len = extra ? strlen(extra) : 0;
        if (extra) {
            while (len && (extra[len - 1] == '\n' || extra[len - 1] == '\r')) extra[--len] = '\0';
        }

        snprintf(files[nfiles].path, MAX_PATH, "%s", col);
        files[nfiles].touched = 0;
        files[nfiles].pos = 0;
        files[nfiles].ev_len = 0;
        files[nfiles].ev_rfd = -1;
        files[nfiles].ev_wfd = -1;

        if (!strcmp(type, "ev")) {
            FILE* bf;
            files[nfiles].type = F_EVDEV;
            files[nfiles].writable = 0;
            bf = fopen(extra ? extra : "", "rb");
            if (bf) {
                files[nfiles].ev_len = fread(files[nfiles].ev, 1, MAX_EVDATA, bf);
                fclose(bf);
            }
        } else if (!strcmp(type, "chr")) {
            files[nfiles].type = F_CHR;
            files[nfiles].content[0] = '\0';
            files[nfiles].writable = 1;
        } else {
            files[nfiles].type = F_TEXT;
            snprintf(files[nfiles].content, MAX_CONTENT, "%s", extra ? extra : "");
            files[nfiles].writable = !strcmp(type, "rw");
        }
        nfiles++;
    }
    if (fp) fclose(fp);
    emit("FIXTURE %s lines=%d\n", path ? path : "(unset)", nfiles);
}

static struct vfile* find_path(const char* path) {
    int i;

    if (!loaded) load_fixture();
    if (!path) return NULL;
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
    f = find_path(path);
    if (!f) {
        if (is_device_path(path)) {
            emit("OPEN %s flags=%d => ENOENT\n", path, flags);
            errno = ENOENT;
            return -1;
        }
        return real_open(path, flags, 0);
    }

    if ((flags & O_ACCMODE) != O_RDONLY && !f->writable) {
        emit("OPEN %s flags=%d => EACCES\n", path, flags);
        errno = EACCES;
        return -1;
    }
    f->touched = 1;
    f->pos = 0;

    if (f->type == F_EVDEV) {
        int p[2];
        size_t off = 0;

        if (f->ev_rfd >= 0) {
            emit("OPEN %s flags=%d => EBUSY\n", path, flags);
            errno = EBUSY;
            return -1;
        }
        if (pipe(p) < 0) {
            emit("OPEN %s flags=%d => ENFILE\n", path, flags);
            return -1;
        }
        while (off < f->ev_len) {
            ssize_t n = real_write(p[1], f->ev + off, f->ev_len - off);
            if (n <= 0) break;
            off += (size_t)n;
        }
        f->ev_rfd = p[0];
        f->ev_wfd = p[1];
        emit("OPEN %s flags=%d => fd evdev bytes=%u queued=%u\n", path, flags, (unsigned)f->ev_len,
             (unsigned)off);
    } else {
        emit("OPEN %s flags=%d => fd\n", path, flags);
    }
    return FAKE_FD_BASE + (int)(f - files);
}

static int sim_access(const char* path, int amode) {
    struct vfile* f;

    load_reals();
    f = find_path(path);
    if (!f) {
        if (is_device_path(path)) {
            emit("ACCESS %s mode=%d => ENOENT\n", path, amode);
            errno = ENOENT;
            return -1;
        }
        return real_access(path, amode);
    }
    if ((amode & W_OK) && !f->writable) {
        emit("ACCESS %s mode=%d => EACCES\n", path, amode);
        errno = EACCES;
        return -1;
    }
    emit("ACCESS %s mode=%d => ok\n", path, amode);
    return 0;
}

static ssize_t sim_read(int fd, void* buf, size_t count) {
    struct vfile* f = find_fd(fd);
    size_t want;

    load_reals();
    if (!f) return real_read(fd, buf, count);

    if (f->type == F_TEXT) {
        size_t len = strlen(f->content);

        if (f->pos >= len) {
            emit("READ %s => EOF\n", f->path);
            return 0;
        }
        want = len - f->pos;
        if (want > count) want = count;
        memcpy(buf, f->content + f->pos, want);
        f->pos += want;
        emit("READ %s", f->path);
        emit_hex((const unsigned char*)buf, want);
        return (ssize_t)want;
    }

    if (f->type != F_EVDEV) {
        emit("READ %s => EAGAIN\n", f->path);
        errno = EAGAIN;
        return -1;
    }

    if (f->ev_rfd < 0) {
        emit("READ %s => EBADF\n", f->path);
        errno = EBADF;
        return -1;
    }
    want = (size_t)real_read(f->ev_rfd, buf, count);
    if ((ssize_t)want < 0) {
        emit("READ %s want=%u => errno=%d\n", f->path, (unsigned)count, errno);
        return -1;
    }
    emit("READ %s want=%u got=%u", f->path, (unsigned)count, (unsigned)want);
    emit_hex((const unsigned char*)buf, want);
    return (ssize_t)want;
}

static ssize_t sim_write(int fd, const void* buf, size_t count) {
    struct vfile* f = find_fd(fd);
    size_t used;

    load_reals();
    if (!f) return real_write(fd, buf, count);

    used = strlen(f->content);
    if (f->type == F_TEXT && used + count < MAX_CONTENT) {
        memcpy(f->content + used, buf, count);
        f->content[used + count] = '\0';
    }
    emit("WRITE %s [%.*s]\n", f->path, (int)count, (const char*)buf);
    return (ssize_t)count;
}

static int sim_ioctl(int fd, int req, void* arg) {
    struct vfile* f = find_fd(fd);

    load_reals();
    if (!f) return real_ioctl(fd, req, arg);

    emit("IOCTL %s req=%x arg=%p => ENOTTY\n", f->path, (unsigned)req, arg);
    errno = ENOTTY;
    return -1;
}

static int sim_poll(struct pollfd* fds, nfds_t n, int timeout) {
    struct pollfd real[MAX_POLLFDS];
    struct vfile* f;
    nfds_t i;
    int ready, nreal = 0;
    int host_ready = 0;

    load_reals();
    if (n > MAX_POLLFDS) n = MAX_POLLFDS;
    for (i = 0; i < n; i++) {
        real[i].fd = fds[i].fd;
        real[i].events = fds[i].events;
        real[i].revents = 0;
        fds[i].revents = 0;
        f = find_fd(fds[i].fd);
        if (f) {
            if (f->type == F_EVDEV) {
                real[i].fd = (f->ev_rfd >= 0) ? f->ev_rfd : -1;
                if (real[i].fd >= 0) nreal++;
            } else {
                real[i].fd = -1;
                host_ready = 1;
            }
        } else if (fds[i].fd >= 0) {
            nreal++;
        }
    }

    if (host_ready) {
        for (i = 0; i < n; i++) {
            f = find_fd(fds[i].fd);
            if (f && f->type != F_EVDEV)
                fds[i].revents = POLLIN | POLLOUT | POLLRDNORM | POLLWRNORM;
        }
    }

    ready = 0;
    for (i = 0; i < n; i++)
        if (fds[i].revents) ready++;

    if (nreal == 0 && ready == 0) {
        if (timeout != 0) {
            if (real_poll(NULL, 0, timeout) < 0) {
                emit("POLL %u timeout=%d => errno=%d\n", (unsigned)n, timeout, errno);
                return -1;
            }
        }
        emit("POLL %u timeout=%d => none ready\n", (unsigned)n, timeout);
        return 0;
    }

    if (nreal > 0) {
        int r = real_poll(real, n, ready > 0 ? 0 : timeout);

        if (r < 0) {
            emit("POLL %u timeout=%d => errno=%d\n", (unsigned)n, timeout, errno);
            return -1;
        }
        for (i = 0; i < n; i++)
            if (real[i].fd >= 0) fds[i].revents = real[i].revents;
    }

    ready = 0;
    for (i = 0; i < n; i++)
        if (fds[i].revents) ready++;
    if (ready) {
        emit("POLL %u timeout=%d =>", (unsigned)n, timeout);
        for (i = 0; i < n; i++)
            if (fds[i].revents) emit(" [%d fd=%d]=%d", (int)i, fds[i].fd, (int)fds[i].revents);
        emit("\n");
        return ready;
    }
    emit("POLL %u timeout=%d => none ready\n", (unsigned)n, timeout);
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

ssize_t read(int fd, void* buf, size_t count) {
    return sim_read(fd, buf, count);
}

ssize_t write(int fd, const void* buf, size_t count) {
    return sim_write(fd, buf, count);
}

int close(int fd) {
    struct vfile* f = find_fd(fd);

    load_reals();
    if (!f) return real_close(fd);
    emit("CLOSE %s\n", f->path);
    if (f->type == F_EVDEV && f->ev_rfd >= 0) {
        real_close(f->ev_rfd);
        f->ev_rfd = -1;
    }
    return 0;
}

int ioctl(int fd, int req, ...) {
    va_list ap;
    void* arg;

    va_start(ap, req);
    arg = va_arg(ap, void*);
    va_end(ap);
    return sim_ioctl(fd, req, arg);
}

int poll(struct pollfd* fds, nfds_t n, int timeout) {
    return sim_poll(fds, n, timeout);
}

int ppoll(struct pollfd* fds, nfds_t n, const struct timespec* ts, const sigset_t* sigmask) {
    int timeout = -1;

    (void)sigmask;
    if (ts) timeout = (int)(ts->tv_sec * 1000 + ts->tv_nsec / 1000000);
    return sim_poll(fds, n, timeout);
}

int __android_log_print(int prio, const char* tag, const char* fmt, ...) {
    char msg[1024];
    va_list ap;
    int n;

    va_start(ap, fmt);
    n = vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    emit("LOG %d %s %s", prio, tag ? tag : "(null)", msg);
    if (n <= 0 || msg[n - 1] != '\n') emit("\n");
    return 1;
}

int __android_log_vprint(int prio, const char* tag, const char* fmt, va_list ap) {
    char msg[1024];
    int n;

    n = vsnprintf(msg, sizeof(msg), fmt, ap);
    emit("LOG %d %s %s", prio, tag ? tag : "(null)", msg);
    if (n <= 0 || msg[n - 1] != '\n') emit("\n");
    return 1;
}

__attribute__((destructor)) static void dump_files(void) {
    int i;

    for (i = 0; i < nfiles; i++)
        if (files[i].touched && files[i].type == F_TEXT)
            emit("FILE %s content=[%s]\n", files[i].path, files[i].content);
}
