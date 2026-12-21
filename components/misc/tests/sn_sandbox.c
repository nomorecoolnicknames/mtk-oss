// SPDX-License-Identifier: Apache-2.0
/*
 * Emulated kernel and filesystem for the bin/sn test (components/misc).
 *
 * sn touches exactly six paths; each is redirected under $SN_ROOT and every
 * operation is appended to $SN_LOG so the run can be checked against the
 * behavior SPEC.md documents.  The two sysfs attributes answer with the
 * semantics of their kernel drivers, cited in AUDIT.md:
 *
 *   /sys/class/android_usb/android0/iSerial
 *       drivers/usb/gadget/android.c:2324 (DESCRIPTOR_STRING_ATTR(iSerial,
 *       serial_string)); store at :2303-2315: count >= 256 -> -EINVAL,
 *       sscanf(buf, "%s", buffer) == 1 -> store the token, return count,
 *       else return -1.  Default contents "0123456789ABCDEF" (:2478).
 *   /sys/devices/platform/mt_usb/cmode and
 *   /sys/class/udc/musb-hdrc/device/cmode
 *       both resolve to the same attribute of the "mt_usb" platform device
 *       (drivers/misc/mediatek/usb20/mt6735/usb20.c:136, :809, :1359; the
 *       udc "musb-hdrc" /device symlink points at that device).  Store at
 *       usb20.c:740-: kstrtol(buf, 10) fails -> return count, no change;
 *       value >= CABLE_MODE_MAX (3, usb20.h:60-64) -> CABLE_MODE_NORMAL;
 *       on change the driver disconnects/reconnects the gadget; returns
 *       count.  Initial value CABLE_MODE_NORMAL (usb20.c:66).
 *   Both stores sit behind sysfs_kf_write (fs/sysfs/file.c:106-116), which
 *       returns 0 for a zero-length write without calling the store and
 *       passes the store's return value through to write(2).
 *
 * sleep() is interposed to keep the retry loop fast; the requested seconds
 * are logged, so the timing the binary asks for is still checked.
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
#include <unistd.h>

struct xlog_record {
    const char* tag_str;
    const char* fmt_str;
    int prio;
};

static const char* g_root;
static int g_log = -1;
static int g_ready;

/* Real libc entry points, resolved once; the constructor uses them so the
 * seeding below does not recurse into the interposed wrappers. */
static int (*real_access)(const char*, int);
static FILE* (*real_fopen)(const char*, const char*);
static int (*real_open)(const char*, int, ...);
static ssize_t (*real_write)(int, const void*, size_t);
static ssize_t (*real_read)(int, void*, size_t);
static int (*real_close)(int);
static int (*real_fclose)(FILE*);
static size_t (*real_fread)(void*, size_t, size_t, FILE*);

/* Emulated gadget state, initialized like the kernel drivers do. */
static char g_serial[256] = "0123456789ABCDEF"; /* android.c:2478 */
static long g_cmode = 1;                        /* CABLE_MODE_NORMAL, usb20.c:66 */

enum sysfs_kind { SYSFS_NONE, SYSFS_ISERIAL, SYSFS_CMODE };

struct fd_entry {
    int fd;
    enum sysfs_kind kind;
};
static struct fd_entry g_fds[16];

static void resolve_real(void) {
    if (real_open) return;
    real_access = dlsym(RTLD_NEXT, "access");
    real_fopen = dlsym(RTLD_NEXT, "fopen");
    real_open = dlsym(RTLD_NEXT, "open");
    real_write = dlsym(RTLD_NEXT, "write");
    real_read = dlsym(RTLD_NEXT, "read");
    real_close = dlsym(RTLD_NEXT, "close");
    real_fclose = dlsym(RTLD_NEXT, "fclose");
    real_fread = dlsym(RTLD_NEXT, "fread");
}

static void log_line(const char* fmt, ...) {
    char buf[512];
    va_list ap;
    int n;

    if (!g_ready) return;
    va_start(ap, fmt);
    n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    if (n > (int)sizeof(buf)) n = sizeof(buf);
    if (g_log < 0) {
        const char* p = getenv("SN_LOG");
        if (!p) return;
        g_log = real_open(p, O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (g_log < 0) return;
    }
    real_write(g_log, buf, n);
    real_write(g_log, "\n", 1);
}

/* Map one of the six paths to its backing file under $SN_ROOT. */
static const char* redirect(const char* path, char* out, size_t outlen,
                            enum sysfs_kind* kind) {
    struct map {
        const char* from;
        const char* to;
        enum sysfs_kind k;
    };
    static const struct map kMap[] = {
        {"/sdcard/opensesame", "sdcard/opensesame", SYSFS_NONE},
        {"/storage/sdcard0/opensesame", "storage/sdcard0/opensesame", SYSFS_NONE},
        {"/storage/sdcard1/opensesame", "storage/sdcard1/opensesame", SYSFS_NONE},
        {"/sys/class/android_usb/android0/iSerial", "sys/iSerial", SYSFS_ISERIAL},
        {"/sys/devices/platform/mt_usb/cmode", "sys/cmode", SYSFS_CMODE},
        {"/sys/class/udc/musb-hdrc/device/cmode", "sys/cmode", SYSFS_CMODE},
    };
    size_t i;

    *kind = SYSFS_NONE;
    for (i = 0; i < sizeof(kMap) / sizeof(kMap[0]); i++) {
        if (strcmp(path, kMap[i].from) == 0) {
            *kind = kMap[i].k;
            snprintf(out, outlen, "%s/%s", g_root, kMap[i].to);
            return out;
        }
    }
    return path;
}

static void remember_fd(int fd, enum sysfs_kind kind) {
    size_t i;

    if (kind == SYSFS_NONE || fd < 0) return;
    for (i = 0; i < sizeof(g_fds) / sizeof(g_fds[0]); i++) {
        if (g_fds[i].fd == 0) {
            g_fds[i].fd = fd;
            g_fds[i].kind = kind;
            return;
        }
    }
}

static struct fd_entry* find_fd(int fd) {
    size_t i;

    for (i = 0; i < sizeof(g_fds) / sizeof(g_fds[0]); i++)
        if (g_fds[i].fd == fd) return &g_fds[i];
    return NULL;
}

static void forget_fd(int fd) {
    struct fd_entry* e = find_fd(fd);
    if (e) e->fd = 0;
}

/* Write the emulated state to the backing file so the test can read the end
 * state back from $SN_ROOT. */
static void sync_backing(const char* rel, const char* data, size_t len) {
    char path[512];
    int fd;

    snprintf(path, sizeof(path), "%s/%s", g_root, rel);
    fd = real_open(path, O_WRONLY | O_TRUNC, 0);
    if (fd < 0) return;
    real_write(fd, data, len);
    real_close(fd);
}

/* iSerial store, drivers/usb/gadget/android.c:2303-2315.  A zero-length
 * write never reaches the store: sysfs_kf_write returns 0 first
 * (fs/sysfs/file.c:112-113). */
static ssize_t iserial_store(const char* buf, size_t count) {
    char token[256];
    size_t i = 0, start;

    if (count == 0) {
        log_line("store iSerial len=0 ret=0 (sysfs_kf_write short-circuits, fs/sysfs/file.c:112)");
        return 0;
    }
    if (count >= sizeof(g_serial)) {
        log_line("store iSerial len=%zu ret=-1 errno=EINVAL (count >= 256)", count);
        errno = EINVAL;
        return -1;
    }
    /* sscanf(buf, "%s", buffer): skip leading whitespace, take one token. */
    while (i < count && (buf[i] == ' ' || buf[i] == '\t' || buf[i] == '\n' ||
                         buf[i] == '\r' || buf[i] == '\f' || buf[i] == '\v'))
        i++;
    start = i;
    while (i < count && !(buf[i] == ' ' || buf[i] == '\t' || buf[i] == '\n' ||
                          buf[i] == '\r' || buf[i] == '\f' || buf[i] == '\v'))
        i++;
    if (i == start) {
        log_line("store iSerial len=%zu ret=-1 errno=EPERM (sscanf found no token)", count);
        errno = EPERM; /* the kernel store returned -1 */
        return -1;
    }
    if (i - start >= sizeof(token)) i = start + sizeof(token) - 1;
    memcpy(token, buf + start, i - start);
    token[i - start] = '\0';
    snprintf(g_serial, sizeof(g_serial), "%s", token);
    sync_backing("sys/iSerial", g_serial, strlen(g_serial));
    log_line("store iSerial len=%zu token=\"%s\" ret=%zu state=\"%s\"", count, token, count,
             g_serial);
    return (ssize_t)count;
}

/* cmode store, drivers/misc/mediatek/usb20/mt6735/usb20.c:740- (kstrtol base
 * 10; parse failure returns count with no state change; >= CABLE_MODE_MAX
 * clamps to CABLE_MODE_NORMAL; a change disconnects/reconnects the gadget). */
static ssize_t cmode_store(const char* buf, size_t count) {
    char tmp[64];
    char num[16];
    char* end;
    long v;
    int n;

    if (count == 0) {
        log_line("store cmode len=0 ret=0 (sysfs_kf_write short-circuits, fs/sysfs/file.c:112)");
        return 0;
    }
    if (count >= sizeof(tmp)) {
        log_line("store cmode len=%zu ret=%zu (no change: value too long)", count, count);
        return (ssize_t)count;
    }
    memcpy(tmp, buf, count);
    tmp[count] = '\0';
    errno = 0;
    v = strtol(tmp, &end, 10);
    /* kstrtol: digits then at most one trailing newline, then end of string. */
    if (end == tmp || errno != 0 || (*end != '\0' && !(*end == '\n' && end[1] == '\0'))) {
        log_line("store cmode len=%zu ret=%zu (no change: kstrtol parse failure)", count,
                 count);
        return (ssize_t)count;
    }
    if (v >= 3 /* CABLE_MODE_MAX, usb20.h:64 */) v = 1 /* CABLE_MODE_NORMAL */;
    if (v != g_cmode) {
        log_line("store cmode len=%zu value=%ld ret=%zu state=%ld->%ld (gadget "
                 "disconnect/connect)",
                 count, v, count, g_cmode, v);
        g_cmode = v;
    } else {
        log_line("store cmode len=%zu value=%ld ret=%zu state=%ld (unchanged)", count, v,
                 count, g_cmode);
    }
    n = snprintf(num, sizeof(num), "%ld\n", g_cmode);
    sync_backing("sys/cmode", num, n);
    return (ssize_t)count;
}

int access(const char* path, int mode) {
    char out[512];
    enum sysfs_kind kind;
    const char* p;
    int ret, err;

    resolve_real();
    if (!g_root) g_root = getenv("SN_ROOT");
    p = (g_root && g_ready) ? redirect(path, out, sizeof(out), &kind) : path;
    ret = real_access(p, mode);
    err = errno;
    if (p != path) log_line("access %s mode=%d ret=%d errno=%d", path, mode, ret, ret ? err : 0);
    errno = err;
    return ret;
}

FILE* fopen(const char* path, const char* mode) {
    char out[512];
    enum sysfs_kind kind;
    const char* p;
    FILE* ret;
    int err;

    resolve_real();
    if (!g_root) g_root = getenv("SN_ROOT");
    p = (g_root && g_ready) ? redirect(path, out, sizeof(out), &kind) : path;
    errno = 0;
    ret = real_fopen(p, mode);
    err = errno;
    if (p != path)
        log_line("fopen %s mode=%s ret=%s errno=%d", path, mode, ret ? "ok" : "null",
                 ret ? 0 : err);
    errno = err;
    return ret;
}

int open(const char* path, int flags, ...) {
    char out[512];
    enum sysfs_kind kind;
    const char* p;
    int ret, err;
    mode_t mode = 0;

    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, int); /* mode_t promotes to int in varargs */
        va_end(ap);
    }
    resolve_real();
    if (!g_root) g_root = getenv("SN_ROOT");
    p = (g_root && g_ready) ? redirect(path, out, sizeof(out), &kind) : path;
    ret = real_open(p, flags, mode);
    err = errno;
    if (p != path) {
        log_line("open %s flags=%d ret=%d errno=%d", path, flags, ret, ret < 0 ? err : 0);
        remember_fd(ret, kind);
    }
    errno = err;
    return ret;
}

size_t fread(void* ptr, size_t size, size_t nmemb, FILE* stream) {
    size_t ret;

    resolve_real();
    ret = real_fread(ptr, size, nmemb, stream);
    log_line("fread size=%zu nmemb=%zu ret=%zu", size, nmemb, ret);
    return ret;
}

ssize_t write(int fd, const void* buf, size_t count) {
    struct fd_entry* e;

    resolve_real();
    if (fd == g_log) return real_write(fd, buf, count);
    e = find_fd(fd);
    if (e && e->kind == SYSFS_ISERIAL) return iserial_store(buf, count);
    if (e && e->kind == SYSFS_CMODE) return cmode_store(buf, count);
    return real_write(fd, buf, count);
}

ssize_t read(int fd, void* buf, size_t count) {
    struct fd_entry* e;

    resolve_real();
    e = find_fd(fd);
    if (e && e->kind == SYSFS_ISERIAL) {
        /* show: sprintf(buf, "%s", buffer), android.c:2299-2302. */
        int n = snprintf(buf, count, "%s", g_serial);
        log_line("show iSerial ret=%d state=\"%s\"", n, g_serial);
        return n;
    }
    if (e && e->kind == SYSFS_CMODE) {
        /* show: scnprintf(buf, PAGE_SIZE, "%d\n", cable_mode), usb20.c:733-737. */
        int n = snprintf(buf, count, "%ld\n", g_cmode);
        log_line("show cmode ret=%d state=%ld", n, g_cmode);
        return n;
    }
    return real_read(fd, buf, count);
}

int close(int fd) {
    resolve_real();
    if (fd == g_log) return real_close(fd);
    if (find_fd(fd)) log_line("close fd=%d", fd);
    forget_fd(fd);
    return real_close(fd);
}

int fclose(FILE* stream) {
    resolve_real();
    log_line("fclose");
    return real_fclose(stream);
}

unsigned int sleep(unsigned int seconds) {
    log_line("sleep %u", seconds);
    return 0;
}

int __xlog_buf_printf(int log_id, const struct xlog_record* rec, ...) {
    char msg[256];
    va_list ap;

    va_start(ap, rec);
    vsnprintf(msg, sizeof(msg), rec->fmt_str ? rec->fmt_str : "", ap);
    va_end(ap);
    log_line("xlog id=%d tag=%s prio=%d msg=\"%s\"", log_id,
             rec->tag_str ? rec->tag_str : "", rec->prio, msg);
    return 0;
}

__attribute__((constructor)) static void sandbox_init(void) {
    const char* root = getenv("SN_ROOT");
    char path[512];
    int fd;

    resolve_real();
    g_root = root;
    if (!root) return;
    /* Seed the sysfs backing files so access()/open() see them existing,
     * like the registered gadget driver's attributes do. */
    snprintf(path, sizeof(path), "%s/sys", root);
    mkdir(path, 0755);
    snprintf(path, sizeof(path), "%s/sys/iSerial", root);
    if (real_access(path, F_OK) != 0) {
        fd = real_open(path, O_WRONLY | O_CREAT, 0664);
        if (fd >= 0) {
            real_write(fd, g_serial, strlen(g_serial));
            real_close(fd);
        }
    }
    snprintf(path, sizeof(path), "%s/sys/cmode", root);
    if (real_access(path, F_OK) != 0) {
        char b[16];
        int n = snprintf(b, sizeof(b), "%ld\n", g_cmode);
        fd = real_open(path, O_WRONLY | O_CREAT, 0664);
        if (fd >= 0) {
            real_write(fd, b, n);
            real_close(fd);
        }
    }
    g_ready = 1;
}
