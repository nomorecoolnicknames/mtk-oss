// SPDX-License-Identifier: Apache-2.0
/*
 * Emulated kernel interfaces for the fgauge differential test.
 *
 * Models only what the fuel-gauge daemon and library touch:
 *   the kmsg device and the battery_meter sysfs attributes from $FGAUGE_FIXTURE
 *   (a battery_meter attribute with no fixture line does not exist, as in the
 *   kernel when battery_meter_fg_20 is not built); socket(AF_NETLINK, ...,
 *   NETLINK_FGD) fails with EPROTONOSUPPORT because no kernel handler is
 *   registered for protocol 26.
 *
 * Events go to $FGAUGE_TRACE.  Fixture format, one line per path:
 *     <state><TAB><path><TAB><initial content>
 * where <state> is "rw" or "ro".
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
#include <unistd.h>

#include "fgauge_kernel.h"

#define FAKE_FD_BASE 0x40000000
#define MAX_FILES 32
#define MAX_FDS 32
#define MAX_CONTENT 512
#define MAX_PATH 256

static int sim_open(const char* path, int flags, ...);
static int sim_openat(int dirfd, const char* path, int flags, ...);
static int sim_access(const char* path, int amode);
static ssize_t sim_write(int fd, const void* buf, size_t count);
static int sim_close(int fd);

struct vfile {
    char path[MAX_PATH];
    char content[MAX_CONTENT];
    int writable;
    int touched;
};

struct open_file {
    int used;
    struct vfile* file;
};

static struct vfile files[MAX_FILES];
static struct open_file open_files[MAX_FDS];
static int nfiles;
static int loaded;
static int trace_fd = -1;

static int (*real_open)(const char*, int, ...);
static int (*real_close)(int);
static ssize_t (*real_write)(int, const void*, size_t);
static int (*real_access)(const char*, int);
static int (*real_socket)(int, int, int);
static int (*real_bind)(int, const struct sockaddr*, socklen_t);
static ssize_t (*real_sendmsg)(int, const struct msghdr*, int);
static ssize_t (*real_recvmsg)(int, struct msghdr*, int);

static void load_reals(void) {
    if (!real_open) real_open = (int (*)(const char*, int, ...))dlsym(RTLD_NEXT, "open");
    if (!real_close) real_close = (int (*)(int))dlsym(RTLD_NEXT, "close");
    if (!real_write) real_write = (ssize_t(*)(int, const void*, size_t))dlsym(RTLD_NEXT, "write");
    if (!real_access) real_access = (int (*)(const char*, int))dlsym(RTLD_NEXT, "access");
    if (!real_socket) real_socket = (int (*)(int, int, int))dlsym(RTLD_NEXT, "socket");
    if (!real_bind)
        real_bind = (int (*)(int, const struct sockaddr*, socklen_t))dlsym(RTLD_NEXT, "bind");
    if (!real_sendmsg)
        real_sendmsg = (ssize_t(*)(int, const struct msghdr*, int))dlsym(RTLD_NEXT, "sendmsg");
    if (!real_recvmsg)
        real_recvmsg = (ssize_t(*)(int, struct msghdr*, int))dlsym(RTLD_NEXT, "recvmsg");
}

static void open_trace(void) {
    const char* p;

    if (trace_fd >= 0) return;
    load_reals();
    p = getenv("FGAUGE_TRACE");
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
    const char* path = getenv("FGAUGE_FIXTURE");
    FILE* fp;
    char buf[1024];

    if (!path) return;
    loaded = 1;
    fp = fopen(path, "r");
    while (fp && fgets(buf, sizeof(buf), fp) && nfiles < MAX_FILES) {
        char* state = buf;
        char* col;
        char* content;
        size_t len;

        if (buf[0] == '#') continue;
        col = strchr(buf, '\t');
        if (!col) continue;
        *col++ = '\0';
        content = strchr(col, '\t');
        if (content) {
            *content++ = '\0';
            len = strlen(content);
            while (len && (content[len - 1] == '\n' || content[len - 1] == '\r'))
                content[--len] = '\0';
            if (!strcmp(content, "-")) content = "";
        }
        snprintf(files[nfiles].path, MAX_PATH, "%s", col);
        snprintf(files[nfiles].content, MAX_CONTENT, "%s", content ? content : "");
        files[nfiles].writable = !strcmp(state, "rw");
        files[nfiles].touched = 0;
        nfiles++;
    }
    if (fp) fclose(fp);
}

static int is_virtual(const char* path) {
    if (!path) return 0;
    if (!strcmp(path, FGAUGE_KMSG_DEVICE)) return 1;
    return !strncmp(path, FGAUGE_BATTERY_METER_DIR, strlen(FGAUGE_BATTERY_METER_DIR));
}

static struct vfile* find_path(const char* path) {
    int i;

    if (!loaded) load_fixture();
    if (!path) return NULL;
    for (i = 0; i < nfiles; i++)
        if (!strcmp(files[i].path, path)) return &files[i];
    return NULL;
}

static struct open_file* find_fd(int fd) {
    int idx = fd - FAKE_FD_BASE;
    if (idx < 0 || idx >= MAX_FDS || !open_files[idx].used) return NULL;
    return &open_files[idx];
}

static int alloc_fd(struct vfile* file) {
    int i;
    for (i = 0; i < MAX_FDS; i++) {
        if (!open_files[i].used) {
            open_files[i].used = 1;
            open_files[i].file = file;
            return FAKE_FD_BASE + i;
        }
    }
    errno = EMFILE;
    return -1;
}

static int sim_open(const char* path, int flags, ...) {
    struct vfile* f;
    mode_t mode = 0;
    int fd;

    load_reals();
    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    if (!is_virtual(path)) return real_open(path, flags, mode);

    f = find_path(path);
    if (!f) {
        emit("OPEN %s flags=%d => ENOENT\n", path, flags);
        errno = ENOENT;
        return -1;
    }
    if ((flags & O_ACCMODE) != O_RDONLY && !f->writable) {
        emit("OPEN %s flags=%d => EACCES\n", path, flags);
        errno = EACCES;
        return -1;
    }
    fd = alloc_fd(f);
    if (fd < 0) {
        emit("OPEN %s flags=%d => EMFILE\n", path, flags);
        return -1;
    }
    f->touched = 1;
    emit("OPEN %s flags=%d => fd\n", path, flags);
    return fd;
}

static int sim_openat(int dirfd, const char* path, int flags, ...) {
    mode_t mode = 0;
    (void)dirfd;

    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    if (!is_virtual(path)) {
        load_reals();
        return real_open(path, flags, mode);
    }
    return sim_open(path, flags, mode);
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
    struct open_file* of;
    struct vfile* f;
    char text[MAX_CONTENT];
    size_t used, i, show;

    load_reals();
    of = find_fd(fd);
    if (!of) return real_write(fd, buf, count);
    f = of->file;

    used = strlen(f->content);
    if (used + count < MAX_CONTENT) {
        memcpy(f->content + used, buf, count);
        f->content[used + count] = '\0';
    }
    show = count < sizeof(text) - 1 ? count : sizeof(text) - 1;
    memcpy(text, buf, show);
    for (i = 0; i < show; i++)
        if (text[i] == '\n' || text[i] == '\r') text[i] = ' ';
    text[show] = '\0';
    emit("WRITE %s [%s]\n", f->path, text);
    return (ssize_t)count;
}

static int sim_close(int fd) {
    struct open_file* of;

    load_reals();
    of = find_fd(fd);
    if (!of) return real_close(fd);
    emit("CLOSE %s\n", of->file->path);
    of->used = 0;
    of->file = NULL;
    return 0;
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

    if (flags & O_CREAT) {
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    return sim_openat(dirfd, path, flags, mode);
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

/*
 * netlink_create() looks up the protocol in nl_table and returns
 * -EPROTONOSUPPORT when no kernel handler is registered
 * (net/netlink/af_netlink.c:614-638).  NETLINK_FGD has no handler unless
 * battery_meter_fg_20.c is built, so the socket creation itself fails.
 */
int socket(int domain, int type, int protocol) {
    load_reals();
    if (domain == AF_NETLINK && protocol == FGAUGE_NETLINK_PROTOCOL) {
        if (type != SOCK_DGRAM && type != SOCK_RAW) {
            emit("SOCKET af=%d type=%d proto=%d => ESOCKTNOSUPPORT\n", domain, type, protocol);
            errno = ESOCKTNOSUPPORT;
            return -1;
        }
        emit("SOCKET af=%d type=%d proto=%d => EPROTONOSUPPORT\n", domain, type, protocol);
        errno = EPROTONOSUPPORT;
        return -1;
    }
    return real_socket(domain, type, protocol);
}

/*
 * Reachable only if a socket somehow succeeded; record the attempt so the test
 * fails instead of silently forwarding a kernel-bound call to the host.
 */
int bind(int fd, const struct sockaddr* addr, socklen_t len) {
    load_reals();
    emit("BIND fd=%d len=%u\n", fd, (unsigned)len);
    return real_bind(fd, addr, len);
}

ssize_t sendmsg(int fd, const struct msghdr* msg, int flags) {
    load_reals();
    emit("SENDMSG fd=%d iov=%u flags=%d\n", fd, msg ? (unsigned)msg->msg_iovlen : 0u, flags);
    return real_sendmsg(fd, msg, flags);
}

ssize_t recvmsg(int fd, struct msghdr* msg, int flags) {
    load_reals();
    emit("RECVMSG fd=%d flags=%d\n", fd, flags);
    return real_recvmsg(fd, msg, flags);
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
