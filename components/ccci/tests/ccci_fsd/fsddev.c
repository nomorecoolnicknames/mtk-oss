// SPDX-License-Identifier: Apache-2.0
/*
 * fsddev - a fake world for the CCCI file-system daemon.
 *
 * The daemon under test is either the stock /system/bin/ccci_fsd or our
 * replacement.  Both talk to /dev/ccci_fs, read and write the NVRAM trees and
 * poll a property; none of that exists on a build machine, so this preloaded
 * library supplies it:
 *
 *   /dev/ccci_fs   a stream socket carrying one frame per read() and one frame
 *                  per write(), with a 32-bit length in front of each frame on
 *                  the socket (CCCI_FS_FD).  A read() returns at most one frame
 *                  and may stop short when the caller asks for less, which is
 *                  the kernel's PARTIAL_READ (port_char.c:202).  The socket is
 *                  a socket, so mmap() of the descriptor fails with ENODEV just
 *                  as it does on the phone's character device.
 *
 *   CCCI_FS_MAP       "prefix=dir;prefix=dir" rewrites absolute paths, longest
 *                  prefix first, for every path-taking call the daemon makes:
 *                  open, creat, stat, lstat, access, mkdir, rmdir, unlink,
 *                  rename, opendir, statfs.  Without the stat family the
 *                  daemon's own existence and read-only probes would look at
 *                  the build machine's root and lie.
 *
 *   properties     served from the environment, looked up by name, so
 *                  mtk.md1.status=ready releases the daemon's boot gate.
 *                  CCCI_FS_STATUS_FILE points at a file whose first line is the
 *                  value of mtk.md<N>.status; a case uses it to move that
 *                  property the way ccci_mdinit does (init -> init_done ->
 *                  bootup -> ready) while the daemon is already running.  The
 *                  environment value is the fallback when the file is absent.
 *
 *   CCCI_FS_JOURNAL   append a line per interesting call: OPEN, STAT, ACCESS,
 *                  MKDIR, RMDIR, UNLINK, RENAME, OPENDIR, READ, WRITE, FSYNC,
 *                  IOCTL, GETPROP, SETPROP, FAULT.
 *
 *   CCCI_FS_FAKE_IOCTL  answer ioctl 0x4b01 with this value instead of ENOTTY, and
 *                  accept 0x80044b02 as a no-op.  That emulates the MediaTek
 *                  *dual_ccci* ccci_fs (dual_ccci/include/ccci_fs.h) which the
 *                  stock daemon prefers when /sys/kernel/ccci/version is below
 *                  3; it exists here to show what that path does without the
 *                  driver's shared memory.
 *
 * Wrappers go through dlsym(RTLD_NEXT, ...): bionic resolves it correctly for
 * this toolchain, and unlike a raw syscall() it can pass a DIR* or a
 * struct stat * of libc's own size.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <ucontext.h>
#include <unistd.h>

#define FS_DEV "/dev/ccci_fs"

static int fake_fd = -1;
static int journal_fd = -1;
static unsigned char pending[70000];
static size_t pending_len;
static size_t partial_left;   /* bytes of a partly read frame still queued */
static int fault_installed;

static void open_journal(void) {
    const char* p;

    if (journal_fd >= 0) return;
    p = getenv("CCCI_FS_JOURNAL");
    if (!p) return;
    /* raw syscalls: this runs from inside the wrappers below, and jrnl()
     * is reachable from open(), so going through our own open() here
     * would recurse. */
    journal_fd = (int)syscall(SYS_openat, AT_FDCWD, p, O_WRONLY | O_CREAT | O_APPEND, 0644);
}

static void jrnl(const char* fmt, ...) {
    va_list ap;
    char buf[1200];
    int n;

    open_journal();
    if (journal_fd < 0) return;
    va_start(ap, fmt);
    n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n > 0)
        (void)syscall(SYS_write, journal_fd, buf,
                      (size_t)(n < (int)sizeof(buf) ? n : (int)sizeof(buf)));
}

static void jrnl_hex(const char* tag, const void* buf, size_t n) {
    const unsigned char* p = buf;
    size_t i;

    if (journal_fd < 0) return;
    jrnl("%s %zu:", tag, n);
    for (i = 0; i < n; i++) jrnl(" %02x", p[i]);
    jrnl("\n");
}

static int env_int(const char* name) {
    const char* v = getenv(name);

    return v ? (int)strtol(v, NULL, 0) : -1;
}

/* ---- fault reporting: a SIGSEGV inside a stock blob is data, not noise ---- */

static void fault_handler(int sig, siginfo_t* si, void* uc) {
    ucontext_t* c = uc;

    open_journal();
    jrnl("FAULT sig=%d addr=%p pc=%08x lr=%08x r0=%08x r1=%08x r2=%08x r3=%08x\n", sig, si->si_addr,
         (unsigned)c->uc_mcontext.arm_pc, (unsigned)c->uc_mcontext.arm_lr,
         (unsigned)c->uc_mcontext.arm_r0, (unsigned)c->uc_mcontext.arm_r1,
         (unsigned)c->uc_mcontext.arm_r2, (unsigned)c->uc_mcontext.arm_r3);
    _exit(90);
}

static void install_fault_handler(void) {
    struct sigaction sa;

    if (fault_installed) return;
    fault_installed = 1;
    if (!getenv("CCCI_FS_FAULT")) return;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = fault_handler;
    sa.sa_flags = SA_SIGINFO;
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);
}

/* ---- path mapping ---- */

static const char* map_path(const char* path, char* buf, size_t bufsz) {
    const char* map = getenv("CCCI_FS_MAP");
    const char *p, *best = NULL;
    size_t best_len = 0, dir_len = 0;

    if (!map || !path || path[0] != '/') return path;
    for (p = map; *p;) {
        const char* eq = strchr(p, '=');
        const char* sep;
        size_t plen, dlen;

        if (!eq) break;
        sep = strchr(eq + 1, ';');
        if (!sep) sep = eq + 1 + strlen(eq + 1);
        plen = (size_t)(eq - p);
        dlen = (size_t)(sep - eq - 1);
        if (plen && plen <= strlen(path) && !strncmp(path, p, plen) &&
            (path[plen] == '\0' || path[plen] == '/') && plen > best_len) {
            best_len = plen;
            best = eq + 1;
            dir_len = dlen;
        }
        p = *sep ? sep + 1 : sep;
    }
    if (!best) return path;
    if ((size_t)snprintf(buf, bufsz, "%.*s%s", (int)dir_len, best, path + best_len) >= bufsz)
        return path;
    return buf;
}

#define MAPPED(call, path, ...)                           \
    char _mb[4096];                                       \
    const char* _mp = map_path((path), _mb, sizeof(_mb)); \
    return call(_mp, __VA_ARGS__)

/* ---- the frames on /dev/ccci_fs ---- */

static int is_dev(int fd) {
    return fake_fd >= 0 && fd == fake_fd;
}

static int queue_fill(int fd) {
    ssize_t got;

    if (pending_len >= sizeof(pending)) return 0;
    /* raw syscall: our own read() wrapper would recurse */
    got = (ssize_t)syscall(SYS_read, fd, pending + pending_len, sizeof(pending) - pending_len);
    if (got <= 0) return got < 0 ? -1 : 0;
    pending_len += (size_t)got;
    return 1;
}

/*
 * One frame per read, as dev_char_read() does (port_char.c:159-240): the
 * request at the head of the receive list is handed over whole, and the next
 * read returns the next one.  A reader whose buffer is shorter than the frame
 * gets count bytes now and the rest on the next read, without a header in
 * front of them (port_char.c:203-226, req->state = PARTIAL_READ).
 */
static ssize_t dev_read(int fd, void* buf, size_t n) {
    uint32_t flen;
    size_t want;
    int ret;

    if (partial_left) {
        /* the tail of a frame the reader did not have room for */
        want = n < partial_left ? n : partial_left;
        memcpy(buf, pending, want);
        memmove(pending, pending + want, pending_len - want);
        pending_len -= want;
        partial_left -= want;
        jrnl("PARTIAL %zu left=%zu\n", want, partial_left);
        return (ssize_t)want;
    }
    while (pending_len < 4) {
        ret = queue_fill(fd);
        if (ret <= 0) return ret;
    }
    flen = (uint32_t)pending[0] | (uint32_t)pending[1] << 8 | (uint32_t)pending[2] << 16 |
           (uint32_t)pending[3] << 24;
    want = n < flen ? n : flen;
    while (pending_len - 4 < want) {
        ret = queue_fill(fd);
        if (ret <= 0) return ret;
    }
    jrnl("FRAME len=%u want=%zu queued=%zu\n", flen, want, pending_len);
    if (want) memcpy(buf, pending + 4, want);
    /* drop this frame's length prefix and the bytes handed over; whatever
     * follows in the stream is the next frame, prefix and all */
    memmove(pending, pending + 4 + want, pending_len - 4 - want);
    pending_len -= 4 + want;
    if (want < flen) partial_left = flen - want;
    return (ssize_t)want;
}

/* ---- wrapped libc ---- */

int open(const char* path, int flags, ...) {
    va_list ap;
    mode_t mode = 0;
    char mb[4096];
    const char* use;
    int fd;
    int (*real)(const char*, int, ...) = dlsym(RTLD_NEXT, "open");

    install_fault_handler();
    if (flags & (O_CREAT | O_TMPFILE)) {
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    if (path && !strcmp(path, FS_DEV)) {
        int src = env_int("CCCI_FS_FD");

        if (src < 0) {
            errno = ENODEV;
            return -1;
        }
        fd = dup(src);
        if (fd >= 0) fake_fd = fd;
        jrnl("DEVPATH %s -> fd %d\n", FS_DEV, fd);
        return fd;
    }
    use = map_path(path, mb, sizeof(mb));
    /*
     * /sys/power/wake_lock is a sysfs attribute: a write replaces its value,
     * it does not append.  The mapped file is a normal file, so truncate it
     * to keep two daemons comparable.
     */
    if (!strcmp(use, "/sys/power/wake_lock") || !strcmp(use, "/sys/power/wake_unlock"))
        flags |= O_TRUNC;
    fd = real(use, flags, mode);
    jrnl("OPEN %s%s%s flags=0x%x -> %d\n", path ? path : "(null)",
         strcmp(use, path ? path : "") ? " via " : "", strcmp(use, path ? path : "") ? use : "",
         flags, fd);
    return fd;
}

int open64(const char* path, int flags, ...) {
    va_list ap;
    mode_t mode;

    va_start(ap, flags);
    mode = (mode_t)va_arg(ap, int);
    va_end(ap);
    return open(path, flags, mode);
}

int __open_2(const char* path, int flags) {
    return open(path, flags);
}

int creat(const char* path, mode_t mode) {
    return open(path, O_CREAT | O_WRONLY | O_TRUNC, mode);
}

int stat(const char* path, struct stat* st) {
    int (*real)(const char*, struct stat*) = dlsym(RTLD_NEXT, "stat");
    char mb[4096];
    const char* use = map_path(path, mb, sizeof(mb));
    int r = real(use, st);

    jrnl("STAT %s -> %d\n", path ? path : "(null)", r);
    return r;
}

int lstat(const char* path, struct stat* st) {
    int (*real)(const char*, struct stat*) = dlsym(RTLD_NEXT, "lstat");
    char mb[4096];
    const char* use = map_path(path, mb, sizeof(mb));

    return real(use, st);
}

int access(const char* path, int mode) {
    int (*real)(const char*, int) = dlsym(RTLD_NEXT, "access");
    char mb[4096];
    const char* use = map_path(path, mb, sizeof(mb));
    int r = real(use, mode);

    jrnl("ACCESS %s mode=%d -> %d\n", path ? path : "(null)", mode, r);
    return r;
}

int mkdir(const char* path, mode_t mode) {
    int (*real)(const char*, mode_t) = dlsym(RTLD_NEXT, "mkdir");
    char mb[4096];
    const char* use = map_path(path, mb, sizeof(mb));
    int r = real(use, mode);

    jrnl("MKDIR %s 0%o -> %d\n", path ? path : "(null)", (unsigned)mode, r);
    return r;
}

int rmdir(const char* path) {
    int (*real)(const char*) = dlsym(RTLD_NEXT, "rmdir");
    char mb[4096];
    const char* use = map_path(path, mb, sizeof(mb));
    int r = real(use);

    jrnl("RMDIR %s -> %d\n", path ? path : "(null)", r);
    return r;
}

int unlink(const char* path) {
    int (*real)(const char*) = dlsym(RTLD_NEXT, "unlink");
    char mb[4096];
    const char* use = map_path(path, mb, sizeof(mb));
    int r = real(use);

    jrnl("UNLINK %s -> %d\n", path ? path : "(null)", r);
    return r;
}

int rename(const char* old, const char* new) {
    int (*real)(const char*, const char*) = dlsym(RTLD_NEXT, "rename");
    char mb1[4096], mb2[4096];
    const char* a = map_path(old, mb1, sizeof(mb1));
    const char* b = map_path(new, mb2, sizeof(mb2));
    int r = real(a, b);

    jrnl("RENAME %s -> %s : %d\n", old ? old : "(null)", new ? new : "(null)", r);
    return r;
}

DIR* opendir(const char* path) {
    DIR* (*real)(const char*) = dlsym(RTLD_NEXT, "opendir");
    char mb[4096];
    const char* use = map_path(path, mb, sizeof(mb));
    DIR* d = real(use);

    jrnl("OPENDIR %s -> %s\n", path ? path : "(null)", d ? "ok" : "fail");
    return d;
}

int statfs(const char* path, struct statfs* st) {
    int (*real)(const char*, struct statfs*) = dlsym(RTLD_NEXT, "statfs");
    char mb[4096];
    const char* use = map_path(path, mb, sizeof(mb));
    int r = real(use, st);

    jrnl("STATFS %s -> %d\n", path ? path : "(null)", r);
    return r;
}

ssize_t read(int fd, void* buf, size_t n) {
    ssize_t (*real)(int, void*, size_t) = dlsym(RTLD_NEXT, "read");
    ssize_t r;

    if (!is_dev(fd)) return real(fd, buf, n);
    r = dev_read(fd, buf, n);
    jrnl("READ %zd (asked %zu)\n", r, n);
    return r;
}

ssize_t write(int fd, const void* buf, size_t n) {
    ssize_t (*real)(int, const void*, size_t) = dlsym(RTLD_NEXT, "write");
    unsigned char hdr[4];
    ssize_t r;

    if (!is_dev(fd)) return real(fd, buf, n);

    /*
     * port_char.c:413-420 computes header_len as sizeof(struct ccci_header)
     * plus four bytes on the FS port and rejects a longer frame with ENOMEM:
     * CCCI_MTU + 20 = 3492 bytes.  ccci_bm.h:9-15 says the same from the other
     * side ("both ccci_header and op_id as header").
     */
    if (n > 3472 + 20) {
        errno = ENOMEM;
        jrnl("WRITE-TOO-BIG %zu\n", n);
        return -1;
    }
    hdr[0] = (unsigned char)(n & 0xff);
    hdr[1] = (unsigned char)((n >> 8) & 0xff);
    hdr[2] = (unsigned char)((n >> 16) & 0xff);
    hdr[3] = (unsigned char)((n >> 24) & 0xff);
    r = real(fd, hdr, 4);
    if (r != 4) return -1;
    r = real(fd, buf, n);
    if (r != (ssize_t)n) return -1;
    jrnl_hex("WRITE", buf, n);
    return (ssize_t)n;
}

/*
 * The kernel driver knows only the CCCI_IOC_* requests of its own port
 * (port_char.c:506); anything else is -ENOTTY, which is what the vendor
 * daemon gets for the dual_ccci requests 0x4b01 / 0x80044b02 on this kernel.
 */
int ioctl(int fd, int request, ...) {
    va_list ap;
    void* arg;
    int (*real)(int, int, ...) = dlsym(RTLD_NEXT, "ioctl");

    va_start(ap, request);
    arg = va_arg(ap, void*);
    va_end(ap);

    if (is_dev(fd)) {
        const char* fake = getenv("CCCI_FS_FAKE_IOCTL");

        if (fake && (unsigned)request == 0x4b01u) {
            jrnl("IOCTL %s 0x4b01 (GET_INDEX) -> %s\n", FS_DEV, fake);
            return (int)strtol(fake, NULL, 0);
        }
        if (fake && (unsigned)request == 0x80044b02u) {
            jrnl("IOCTL %s 0x80044b02 (SEND) -> 0\n", FS_DEV);
            return 0;
        }
        /*
         * CCCI_IOC_GET_EXT_MD_POST_FIX, _IOR('C', 34, unsigned int) --
         * mt_ccci_common.h:363.  The kernel ignores the declared size and
         * copies IMG_POSTFIX_LEN = 16 bytes of md->post_fix into the caller's
         * buffer (port_char.c:771-777, mt_ccci_common.h:780).  CCCI_FS_POSTFIX
         * is that string; without it the request is ENOTTY, which is what an
         * emulated kernel without the node would answer.
         */
        if ((unsigned)request == 0x80044322u) {
            const char* post = getenv("CCCI_FS_POSTFIX");

            if (!post) {
                jrnl("IOCTL %s 0x80044322 (GET_EXT_MD_POST_FIX) -> ENOTTY\n", FS_DEV);
                errno = ENOTTY;
                return -1;
            }
            memset(arg, 0, 16);
            strncpy(arg, post, 15);
            jrnl("IOCTL %s 0x80044322 (GET_EXT_MD_POST_FIX) -> 0, postfix %s\n", FS_DEV, post);
            return 0;
        }
        jrnl("IOCTL %s 0x%x -> ENOTTY\n", FS_DEV, (unsigned)request);
        errno = ENOTTY;
        return -1;
    }
    return real(fd, request, arg);
}

/*
 * The daemon flushes the file it wrote before closing it.  Journal it so a case
 * can compare when a daemon flushes: the stock daemon's 31 closes (phone trace)
 * carry 29 fsyncs, and the two without are the NVRAM directory and the DSP
 * image, both opened read-only.
 */
int fsync(int fd) {
    int (*real)(int) = dlsym(RTLD_NEXT, "fsync");

    if (!is_dev(fd)) jrnl("FSYNC %d\n", fd);
    return real(fd);
}

int fdatasync(int fd) {
    int (*real)(int) = dlsym(RTLD_NEXT, "fdatasync");

    if (!is_dev(fd)) jrnl("FDATASYNC %d\n", fd);
    return real(fd);
}

int close(int fd) {
    int (*real)(int) = dlsym(RTLD_NEXT, "close");

    if (is_dev(fd)) {
        jrnl("CLOSE %d (device)\n", fd);
        fake_fd = -1;
    }
    return real(fd);
}

/* ---- properties ---- */

/* Read the first line of the status file, if one is configured. */
static const char* status_file_value(const char* name) {
    static char buf[96];
    const char* path = getenv("CCCI_FS_STATUS_FILE");
    FILE* f;
    size_t n;

    if (!path || !path[0] || !name) return NULL;
    if (strncmp(name, "mtk.md", 6) != 0) return NULL;
    if (strlen(name) < 7 || strcmp(name + strlen(name) - 7, ".status") != 0) return NULL;
    f = fopen(path, "r");
    if (!f) return NULL;
    /* Not fgets: the compiler makes it fgets_unlocked, which Android 7's libc lacks. */
    if (fscanf(f, "%95[^\n]", buf) != 1) buf[0] = '\0';
    fclose(f);
    n = strlen(buf);
    while (n && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = '\0';
    return buf[0] ? buf : NULL;
}

static const char* prop_value(const char* name) {
    const char* v;

    if (!name) return "";
    v = status_file_value(name);
    if (!v) v = getenv(name);
    if (!v) v = "";
    jrnl("GETPROP %s = '%s'\n", name, v);
    return v;
}

static void copy_prop(char* dst, const char* src) {
    size_t n = strlen(src);

    if (n > 91) n = 91;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

int __system_property_get(const char* name, char* value) {
    copy_prop(value, prop_value(name));
    return (int)strlen(value);
}

int property_get(const char* key, char* value, const char* def) {
    const char* v = prop_value(key);

    copy_prop(value, (!v[0] && def) ? def : v);
    return (int)strlen(value);
}

int property_set(const char* key, const char* value) {
    jrnl("SETPROP %s = '%s'\n", key, value ? value : "(null)");
    return 0;
}

int __system_property_set(const char* key, const char* value) {
    return property_set(key, value);
}
