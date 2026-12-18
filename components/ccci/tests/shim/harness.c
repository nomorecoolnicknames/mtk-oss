// SPDX-License-Identifier: Apache-2.0
/*
 * Differential-test harness for the CCCI modem binaries.
 *
 * Built as an LD_PRELOAD shared object.  It replaces the parts of the system the
 * blobs talk to - device nodes, sysfs files, the property service and liblog -
 * with a scripted, journalled environment, so the stock binary and our
 * replacement can be run on identical input and the two journals compared.
 *
 * Environment:
 *   SHIM_JOURNAL   file the journal is appended to (default: stderr with "J ")
 *   SHIM_PROPS     "name=value;name=value"
 *   SHIM_FILES     "path=content;path=content"   (\n \r \t \0 escapes)
 *   SHIM_OPEN_FAIL "path;path"                   open() fails with ENOENT
 *   SHIM_IOCTL_RET integer returned by every ioctl (default 0)
 *   SHIM_EXEC_RET  integer returned by android_fork_execvp_ext (default 0)
 *
 * Descriptors are journalled by open order as "f<N>", never by their real
 * number, so the two runs produce comparable lines.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/uio.h>
#include <unistd.h>

#define MAX_PROPS 64
#define MAX_FILES 16
#define MAX_FAIL 16
#define MAX_FAKE 32
#define VALUE_MAX 128
#define FILE_MAX 8192
#define FAKE_BASE 0x500

#define K_FILE 1
#define K_DEV 2

struct shim_prop {
    char name[VALUE_MAX];
    char value[VALUE_MAX];
};

struct shim_file {
    char path[256];
    char data[FILE_MAX];
    int len;
    int off;
};

struct shim_fd {
    int used;
    int kind;
    int slot;
    int index;
};

static struct shim_prop props[MAX_PROPS];
static int nprops;
static struct shim_file files[MAX_FILES];
static int nfiles;
static char open_fail[MAX_FAIL][256];
static int nfail;
static struct shim_fd fake[MAX_FAKE];
static int ioctl_ret;
static int exec_ret;
static int next_index;
static int journal_fd = -1;
static int initialised;

static int (*real_open)(const char*, int, ...);
static int (*real_close)(int);
static ssize_t (*real_read)(int, void*, size_t);
static ssize_t (*real_write)(int, const void*, size_t);
static int (*real_ioctl)(int, unsigned long, void*);
static int (*real_prop_get)(const char*, char*);

static void jnl(const char* fmt, ...) {
    char line[2048];
    va_list ap;
    int n;

    va_start(ap, fmt);
    n = vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    if (real_write && journal_fd >= 0) {
        real_write(journal_fd, line, (size_t)n);
        return;
    }
    fprintf(stderr, "J %s", line);
}

static void escape(const void* data, int len, char* out, int max) {
    const unsigned char* p = data;
    int i;
    int o = 0;

    for (i = 0; i < len && o < max - 5; i++) {
        switch (p[i]) {
            case '\n':
                out[o++] = '\\';
                out[o++] = 'n';
                break;
            case '\r':
                out[o++] = '\\';
                out[o++] = 'r';
                break;
            case '\t':
                out[o++] = '\\';
                out[o++] = 't';
                break;
            case '\\':
                out[o++] = '\\';
                out[o++] = '\\';
                break;
            default:
                if (p[i] >= 32 && p[i] < 127) {
                    out[o++] = (char)p[i];
                } else {
                    o += snprintf(out + o, max - o, "\\x%02x", p[i]);
                }
                break;
        }
    }
    out[o] = '\0';
}

static void unescape(const char* src, char* dst, int max) {
    int i = 0;

    while (*src && i < max - 1) {
        if (*src == '\\' && src[1]) {
            src++;
            switch (*src) {
                case 'n':
                    dst[i++] = '\n';
                    break;
                case 'r':
                    dst[i++] = '\r';
                    break;
                case 't':
                    dst[i++] = '\t';
                    break;
                default:
                    dst[i++] = *src;
                    break;
            }
            src++;
            continue;
        }
        dst[i++] = *src++;
    }
    dst[i] = '\0';
}

static int split(char* s, char items[][256], int max) {
    int n = 0;
    char* p = s;

    while (p && *p && n < max) {
        char* sep = strchr(p, ';');
        if (sep) *sep = '\0';
        snprintf(items[n], 256, "%s", p);
        n++;
        p = sep ? sep + 1 : NULL;
    }
    return n;
}

static void shim_init(void) {
    static char buf[8192];
    static char items[MAX_FILES][256];
    const char* e;
    int n;
    int i;

    if (initialised) return;
    initialised = 1;

    real_open = (int (*)(const char*, int, ...))dlsym(RTLD_NEXT, "open");
    real_close = (int (*)(int))dlsym(RTLD_NEXT, "close");
    real_read = (ssize_t(*)(int, void*, size_t))dlsym(RTLD_NEXT, "read");
    real_write = (ssize_t(*)(int, const void*, size_t))dlsym(RTLD_NEXT, "write");
    real_ioctl = (int (*)(int, unsigned long, void*))dlsym(RTLD_NEXT, "ioctl");
    real_prop_get = (int (*)(const char*, char*))dlsym(RTLD_NEXT, "__system_property_get");

    e = getenv("SHIM_IOCTL_RET");
    ioctl_ret = e ? atoi(e) : 0;
    e = getenv("SHIM_EXEC_RET");
    exec_ret = e ? atoi(e) : 0;

    e = getenv("SHIM_JOURNAL");
    if (e && real_open) {
        journal_fd = real_open(e, O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (journal_fd < 0) journal_fd = -1;
    }

    e = getenv("SHIM_PROPS");
    if (e) {
        snprintf(buf, sizeof(buf), "%s", e);
        {
            char* p = buf;
            while (p && *p && nprops < MAX_PROPS) {
                char* sep = strchr(p, ';');
                char* eq;
                if (sep) *sep = '\0';
                eq = strchr(p, '=');
                if (eq) {
                    *eq = '\0';
                    snprintf(props[nprops].name, VALUE_MAX, "%s", p);
                    snprintf(props[nprops].value, VALUE_MAX, "%s", eq + 1);
                    nprops++;
                }
                p = sep ? sep + 1 : NULL;
            }
        }
    }

    e = getenv("SHIM_FILES");
    if (e) {
        static char copy[8192];
        snprintf(copy, sizeof(copy), "%s", e);
        n = split(copy, items, MAX_FILES);
        for (i = 0; i < n && nfiles < MAX_FILES; i++) {
            char* eq = strchr(items[i], '=');
            if (!eq) continue;
            *eq = '\0';
            snprintf(files[nfiles].path, sizeof(files[nfiles].path), "%s", items[i]);
            unescape(eq + 1, files[nfiles].data, FILE_MAX);
            files[nfiles].len = (int)strlen(files[nfiles].data);
            files[nfiles].off = 0;
            nfiles++;
        }
    }

    e = getenv("SHIM_OPEN_FAIL");
    if (e) {
        snprintf(buf, sizeof(buf), "%s", e);
        n = split(buf, items, MAX_FAIL);
        for (i = 0; i < n && nfail < MAX_FAIL; i++)
            snprintf(open_fail[nfail++], 256, "%s", items[i]);
    }
}

static int find_prop(const char* name) {
    int i;

    for (i = 0; i < nprops; i++)
        if (!strcmp(props[i].name, name)) return i;
    return -1;
}

static void set_prop(const char* name, const char* value) {
    int i = find_prop(name);

    if (i >= 0) {
        snprintf(props[i].value, VALUE_MAX, "%s", value);
        return;
    }
    if (nprops < MAX_PROPS) {
        snprintf(props[nprops].name, VALUE_MAX, "%s", name);
        snprintf(props[nprops].value, VALUE_MAX, "%s", value);
        nprops++;
    }
}

static struct shim_fd* fake_of(int fd) {
    if (fd < FAKE_BASE || fd >= FAKE_BASE + MAX_FAKE) return NULL;
    if (!fake[fd - FAKE_BASE].used) return NULL;
    return &fake[fd - FAKE_BASE];
}

/*
 * /dev and /sys are the device interface the blobs use; /proc is deliberately
 * left alone so that a missing file (e.g. /proc/xlog/setfil on this kernel)
 * really is missing, both for the blob and for our replacement.
 */
static int is_interesting(const char* path) {
    return !strncmp(path, "/dev/", 5) || !strncmp(path, "/sys/", 5);
}

int open(const char* path, int flags, ...) {
    mode_t mode = 0;
    va_list ap;
    int i;
    int slot;

    shim_init();

    if (flags & O_CREAT) {
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }

    if (!path) {
        errno = EFAULT;
        return -1;
    }

    for (i = 0; i < nfail; i++) {
        if (!strcmp(path, open_fail[i])) {
            jnl("OPEN %s flags=0x%x -> -1 (scripted)\n", path, flags);
            errno = ENOENT;
            return -1;
        }
    }

    for (slot = 0; slot < nfiles; slot++) {
        if (!strcmp(path, files[slot].path)) {
            for (i = 0; i < MAX_FAKE; i++) {
                if (!fake[i].used) {
                    fake[i].used = 1;
                    fake[i].kind = K_FILE;
                    fake[i].slot = slot;
                    fake[i].index = next_index++;
                    files[slot].off = 0;
                    jnl("OPEN %s flags=0x%x -> f%d\n", path, flags, fake[i].index);
                    return FAKE_BASE + i;
                }
            }
            errno = EMFILE;
            return -1;
        }
    }

    if (is_interesting(path)) {
        for (i = 0; i < MAX_FAKE; i++) {
            if (!fake[i].used) {
                fake[i].used = 1;
                fake[i].kind = K_DEV;
                fake[i].slot = -1;
                fake[i].index = next_index++;
                jnl("OPEN %s flags=0x%x -> f%d\n", path, flags, fake[i].index);
                return FAKE_BASE + i;
            }
        }
        errno = EMFILE;
        return -1;
    }

    {
        int fd = real_open(path, flags, mode);

        if (is_interesting(path))
            jnl("OPEN %s flags=0x%x -> real %d\n", path, flags, fd < 0 ? -1 : 0);
        return fd;
    }
}

ssize_t read(int fd, void* buf, size_t count) {
    struct shim_fd* f;
    struct shim_file* sf;
    int n;

    shim_init();

    f = fake_of(fd);
    if (!f) return real_read(fd, buf, count);

    if (f->kind != K_FILE) {
        jnl("READ f%d n=%u -> 0\n", f->index, (unsigned)count);
        return 0;
    }

    sf = &files[f->slot];
    n = sf->len - sf->off;
    if (n < 0) n = 0;
    if ((size_t)n > count) n = (int)count;
    if (n > 0) {
        memcpy(buf, sf->data + sf->off, (size_t)n);
        sf->off += n;
    }
    {
        char esc[512];

        escape(sf->data + sf->off - n, n, esc, sizeof(esc));
        jnl("READ f%d n=%u -> %d '%s'\n", f->index, (unsigned)count, n, esc);
    }
    return n;
}

ssize_t write(int fd, const void* buf, size_t count) {
    struct shim_fd* f;

    shim_init();

    f = fake_of(fd);
    if (!f) return real_write(fd, buf, count);

    {
        char esc[512];

        escape(buf, (int)count, esc, sizeof(esc));
        jnl("WRITE f%d n=%u '%s'\n", f->index, (unsigned)count, esc);
    }
    return (ssize_t)count;
}

int close(int fd) {
    struct shim_fd* f;

    shim_init();

    f = fake_of(fd);
    if (!f) return real_close(fd);

    jnl("CLOSE f%d\n", f->index);
    f->used = 0;
    return 0;
}

ssize_t writev(int fd, const struct iovec* iov, int iovcnt) {
    static ssize_t (*real_writev)(int, const struct iovec*, int);
    struct shim_fd* f;
    char esc[512];
    ssize_t total = 0;
    int i;

    shim_init();
    if (!real_writev)
        real_writev = (ssize_t(*)(int, const struct iovec*, int))dlsym(RTLD_NEXT, "writev");
    f = fake_of(fd);
    if (!f) return real_writev(fd, iov, iovcnt);
    for (i = 0; i < iovcnt; i++) {
        escape(iov[i].iov_base, (int)iov[i].iov_len, esc, sizeof(esc));
        jnl("WRITEV f%d n=%u '%s'\n", f->index, (unsigned)iov[i].iov_len, esc);
        total += (ssize_t)iov[i].iov_len;
    }
    return total;
}

int ioctl(int fd, int req, ...) {
    struct shim_fd* f;
    va_list ap;
    void* arg;
    unsigned int before = 0;
    unsigned int after = 0;
    int have_word = 0;
    int ret;

    shim_init();

    va_start(ap, req);
    arg = va_arg(ap, void*);
    va_end(ap);

    f = fake_of(fd);
    if (!f) {
        ret = real_ioctl(fd, (unsigned long)req, arg);
        jnl("IOCTL real req=0x%x -> %d\n", req, ret);
        return ret;
    }

    if (arg && ((uintptr_t)arg & 3) == 0) {
        memcpy(&before, arg, sizeof(before));
        have_word = 1;
    }

    ret = ioctl_ret;

    if (have_word) {
        memcpy(&after, arg, sizeof(after));
        jnl("IOCTL f%d req=0x%x arg=%d/%d -> %d\n", f->index, req, (int)before, (int)after, ret);
    } else {
        jnl("IOCTL f%d req=0x%x arg=none -> %d\n", f->index, req, ret);
    }
    return ret;
}

/* ---------------- properties ---------------- */

int __system_property_get(const char* name, char* value) {
    int i;

    shim_init();
    jnl("PROPGET %s\n", name ? name : "(null)");
    i = name ? find_prop(name) : -1;
    if (i < 0) {
        if (value) value[0] = '\0';
        return 0;
    }
    if (value) strcpy(value, props[i].value);
    return (int)strlen(props[i].value);
}

int __system_property_set(const char* name, const char* value) {
    shim_init();
    jnl("PROPSET %s=%s\n", name ? name : "(null)", value ? value : "(null)");
    if (name && value) set_prop(name, value);
    return 0;
}

int property_get(const char* key, char* value, const char* default_value) {
    int len;

    len = __system_property_get(key, value);
    if (len > 0) return len;
    if (default_value) {
        len = (int)strlen(default_value);
        if (len >= 91) len = 91;
        memcpy(value, default_value, (size_t)len);
        value[len] = '\0';
    }
    return len;
}

int property_set(const char* key, const char* value) {
    return __system_property_set(key, value);
}

int __property_get_bool(const char* key, int default_value) {
    char v[VALUE_MAX];

    memset(v, 0, sizeof(v));
    if (!key) return default_value;
    if (__system_property_get(key, v) == 1) {
        if (v[0] == '0' || v[0] == 'n') return 0;
        if (v[0] == '1' || v[0] == 'y') return 1;
    } else {
        if (!strcmp(v, "no") || !strcmp(v, "false") || !strcmp(v, "off")) return 0;
        if (!strcmp(v, "yes") || !strcmp(v, "true") || !strcmp(v, "on")) return 1;
    }
    return default_value;
}

int property_get_bool(const char* key, int default_value) {
    return __property_get_bool(key, default_value);
}

/* ---------------- logging ---------------- */

static void log_journal(int id, int prio, const char* tag, const char* fmt, va_list ap) {
    char msg[2048];
    char esc[4096];

    vsnprintf(msg, sizeof(msg), fmt ? fmt : "", ap);
    escape(msg, (int)strlen(msg), esc, sizeof(esc));
    jnl("LOG id=%d prio=%d tag=%s msg='%s'\n", id, prio, tag ? tag : "(null)", esc);
}

int __android_log_print(int prio, const char* tag, const char* fmt, ...) {
    va_list ap;

    shim_init();
    va_start(ap, fmt);
    log_journal(0, prio, tag, fmt, ap);
    va_end(ap);
    return 1;
}

int __android_log_buf_print(int id, int prio, const char* tag, const char* fmt, ...) {
    va_list ap;

    shim_init();
    va_start(ap, fmt);
    log_journal(id, prio, tag, fmt, ap);
    va_end(ap);
    return 1;
}

/*
 * __android_log_write / __android_log_buf_write are NOT replaced: they are the
 * real liblog entry points, and __xlog_buf_printf() in our library calls them
 * where the stock library calls its own private copy.  Both therefore reach the
 * logger through the same code and the same faked /dev/socket/logdw.
 */

void __android_log_assert(const char* cond, const char* tag, const char* fmt, ...) {
    char msg[1024];
    va_list ap;

    shim_init();
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt ? fmt : "", ap);
    va_end(ap);
    jnl("ASSERT cond=%s tag=%s msg='%s'\n", cond ? cond : "(null)", tag ? tag : "(null)", msg);
    if (!cond) {
        jnl("ABORT\n");
        abort();
    }
}

/* ---------------- exec ---------------- */

int android_fork_execvp_ext(int argc, char* argv[], int* status, int forward_signals,
                            int log_target, int abbreviated, const char* file_path) {
    int i;

    shim_init();
    jnl("EXEC argc=%d argv=[", argc);
    for (i = 0; i < argc; i++) jnl("%s%s", i ? "," : "", argv[i] ? argv[i] : "(null)");
    jnl("] forward_signals=%d log_target=%d abbreviated=%d file_path=%s\n", forward_signals,
        log_target, abbreviated, file_path ? file_path : "(null)");
    if (status) *status = 0;
    return exec_ret;
}
