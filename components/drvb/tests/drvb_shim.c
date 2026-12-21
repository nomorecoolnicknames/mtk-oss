// SPDX-License-Identifier: Apache-2.0
/*
 * Emulated kernel for the libmtk_drvb tests (components/drvb).
 *
 * LD_PRELOAD interposer that answers the file, property and log calls
 * libmtk_drvb.so makes, and logs every one of them to stdout so the
 * differential test can compare the stock library against the open
 * replacement line by line.
 *
 * The scenario file (env DRVB_SCEN) declares what the emulated kernel
 * knows, one directive per line:
 *
 *   file <path> <hex>        emulated file with raw byte content
 *   devinfo48 <hwhex>        /sys/bus/platform/drivers/dev_info/dev_info
 *                            holding a u32 count of 48 followed by 48
 *                            little-endian u32 entries, entry 20 = <hwhex>
 *                            (the record drivers/misc/mediatek/devinfo/
 *                            devinfosys.c devinfo_show() produces)
 *   devinfo <count>          same node with a u32 count of <count> and
 *                            <count> zero entries
 *   entry <idx> <hexval>     set devinfo entry <idx> to <hexval>
 *                            (creates a count-48 record if none exists)
 *   prop <name>=<value>      answer for property_get(<name>)
 *
 * Any open() under /sys or /proc that the scenario does not declare is
 * answered ENOENT: no kernel here would answer it, and the host's own
 * /sys and /proc must never leak into a run (qemu-arm -L would otherwise
 * pass the path through to the host).  Everything else goes to the real
 * open, so /system/... resolves into the phone tree as usual.
 *
 * Log lines (stdout, prefixed SHIM):
 *   SHIM open("<path>", 0x<flags>) = <fd> | -1 <errno-name>
 *   SHIM read(<fd>, <count>) = <ret> [hex of the bytes returned]
 *   SHIM close(<fd>)
 *   SHIM property_get("<key>") = "<value>"
 *   SHIM log <tag>: <message>          (__android_log_print)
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

#define MAX_FILES 32
#define MAX_PROPS 32
#define MAX_FDS 32
#define FAKE_FD_BASE 100
#define MAX_CONTENT 4096

struct efile {
    int used;
    char path[160];
    unsigned char data[MAX_CONTENT];
    size_t len;
};

struct eprop {
    int used;
    char name[96];
    char value[256];
};

struct efd {
    int used;
    int fd;
    struct efile* f;
    size_t pos;
};

static struct efile g_files[MAX_FILES];
static struct eprop g_props[MAX_PROPS];
static struct efd g_fds[MAX_FDS];

static int (*real_open)(const char*, int, ...);
static ssize_t (*real_read)(int, void*, size_t);
static int (*real_close)(int);
static ssize_t (*real_write)(int, const void*, size_t);

static void resolve_real(void) {
    if (real_open) return;
    real_open = dlsym(RTLD_NEXT, "open");
    real_read = dlsym(RTLD_NEXT, "read");
    real_close = dlsym(RTLD_NEXT, "close");
    real_write = dlsym(RTLD_NEXT, "write");
}

static void log_line(const char* fmt, ...) {
    char buf[640];
    va_list ap;
    int n;

    resolve_real();
    va_start(ap, fmt);
    n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    if (n > (int)sizeof(buf) - 2) n = sizeof(buf) - 2;
    buf[n] = '\n';
    real_write(1, buf, n + 1);
}

static int hexval(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static size_t unhex(const char* hex, unsigned char* out, size_t cap) {
    size_t n = 0;
    while (hex[0] && hex[1] && n < cap) {
        int hi = hexval(hex[0]), lo = hexval(hex[1]);
        if (hi < 0 || lo < 0) break;
        out[n++] = (unsigned char)((hi << 4) | lo);
        hex += 2;
    }
    return n;
}

static struct efile* file_slot(void) {
    size_t i;
    for (i = 0; i < MAX_FILES; i++)
        if (!g_files[i].used) return &g_files[i];
    return NULL;
}

static struct efile* find_file(const char* path) {
    size_t i;
    for (i = 0; i < MAX_FILES; i++)
        if (g_files[i].used && !strcmp(g_files[i].path, path))
            return &g_files[i];
    return NULL;
}

static void add_file(const char* path, const unsigned char* data, size_t len) {
    struct efile* f = find_file(path);
    if (!f) f = file_slot();
    if (!f) return;
    memset(f, 0, sizeof(*f));
    f->used = 1;
    snprintf(f->path, sizeof(f->path), "%s", path);
    if (len > sizeof(f->data)) len = sizeof(f->data);
    memcpy(f->data, data, len);
    f->len = len;
}

static void add_prop(const char* name, const char* value) {
    size_t i;
    for (i = 0; i < MAX_PROPS; i++) {
        if (g_props[i].used && !strcmp(g_props[i].name, name)) {
            snprintf(g_props[i].value, sizeof(g_props[i].value), "%s", value);
            return;
        }
    }
    for (i = 0; i < MAX_PROPS; i++) {
        if (!g_props[i].used) {
            g_props[i].used = 1;
            snprintf(g_props[i].name, sizeof(g_props[i].name), "%s", name);
            snprintf(g_props[i].value, sizeof(g_props[i].value), "%s", value);
            return;
        }
    }
}

/* devinfo_show() record, drivers/misc/mediatek/devinfo/devinfosys.c:
 * a u32 entry count followed by that many u32 entries. */
#define DEVINFO_PATH "/sys/bus/platform/drivers/dev_info/dev_info"
#define DEVINFO_MAX 64

static void devinfo_record(unsigned int count, unsigned int* entries,
                           unsigned char* rec, size_t* rec_len) {
    size_t i;

    if (count > DEVINFO_MAX) count = DEVINFO_MAX;
    memset(rec, 0, 4 + DEVINFO_MAX * 4);
    rec[0] = (unsigned char)(count);
    rec[1] = (unsigned char)(count >> 8);
    rec[2] = (unsigned char)(count >> 16);
    rec[3] = (unsigned char)(count >> 24);
    for (i = 0; i < count; i++) {
        unsigned int v = entries ? entries[i] : 0;
        size_t o = 4 + i * 4;
        rec[o + 0] = (unsigned char)(v);
        rec[o + 1] = (unsigned char)(v >> 8);
        rec[o + 2] = (unsigned char)(v >> 16);
        rec[o + 3] = (unsigned char)(v >> 24);
    }
    *rec_len = 4 + count * 4;
}

static unsigned int g_devinfo_count;
static unsigned int g_devinfo_entries[DEVINFO_MAX];
static int g_devinfo_defined;

static void devinfo_flush(void) {
    unsigned char rec[4 + DEVINFO_MAX * 4];
    size_t len;

    if (!g_devinfo_defined) return;
    devinfo_record(g_devinfo_count, g_devinfo_entries, rec, &len);
    add_file(DEVINFO_PATH, rec, len);
}

static void add_devinfo48(unsigned int hw) {
    memset(g_devinfo_entries, 0, sizeof(g_devinfo_entries));
    g_devinfo_count = 48;
    g_devinfo_entries[20] = hw;
    g_devinfo_defined = 1;
    devinfo_flush();
}

static void devinfo_set_count(unsigned int count) {
    if (!g_devinfo_defined) {
        memset(g_devinfo_entries, 0, sizeof(g_devinfo_entries));
        g_devinfo_defined = 1;
    }
    g_devinfo_count = count;
    devinfo_flush();
}

static void devinfo_set_entry(unsigned int idx, unsigned int val) {
    if (!g_devinfo_defined) {
        memset(g_devinfo_entries, 0, sizeof(g_devinfo_entries));
        g_devinfo_count = 48;
        g_devinfo_defined = 1;
    }
    if (idx < DEVINFO_MAX)
        g_devinfo_entries[idx] = val;
    if (idx >= g_devinfo_count)
        g_devinfo_count = idx + 1;
    devinfo_flush();
}

static void load_scenario(const char* path) {
    int fd;
    char buf[4096];
    ssize_t n;
    size_t len = 0;

    resolve_real();
    fd = real_open(path, O_RDONLY);
    if (fd < 0) {
        log_line("SHIM scenario %s: open failed, empty world", path);
        return;
    }
    while (len < sizeof(buf) - 1 &&
           (n = real_read(fd, buf + len, sizeof(buf) - 1 - len)) > 0)
        len += (size_t)n;
    real_close(fd);
    buf[len] = 0;

    char* save = NULL;
    char* line = strtok_r(buf, "\n", &save);
    while (line) {
        char* sp = strchr(line, ' ');
        if (sp) {
            *sp++ = 0;
            while (*sp == ' ') sp++;
            if (!strcmp(line, "file") && sp) {
                char* hex = strchr(sp, ' ');
                if (hex) {
                    *hex++ = 0;
                    while (*hex == ' ') hex++;
                    unsigned char data[MAX_CONTENT];
                    size_t n2 = unhex(hex, data, sizeof(data));
                    add_file(sp, data, n2);
                }
            } else if (!strcmp(line, "devinfo48") && sp) {
                add_devinfo48((unsigned int)strtoul(sp, NULL, 16));
            } else if (!strcmp(line, "devinfo") && sp) {
                devinfo_set_count((unsigned int)strtoul(sp, NULL, 0));
            } else if (!strcmp(line, "entry") && sp) {
                char* sp2 = strchr(sp, ' ');
                if (sp2) {
                    *sp2++ = 0;
                    while (*sp2 == ' ') sp2++;
                    devinfo_set_entry((unsigned int)strtoul(sp, NULL, 0),
                                      (unsigned int)strtoul(sp2, NULL, 16));
                }
            } else if (!strcmp(line, "prop") && sp) {
                char* eq = strchr(sp, '=');
                if (eq) {
                    *eq++ = 0;
                    add_prop(sp, eq);
                }
            }
        }
        line = strtok_r(NULL, "\n", &save);
    }
}

static int g_scen_loaded;

/* The scenario must be ready before the first interposed call, not just
 * before main: bionic's own start-up (sysconf(_SC_NPROCESSORS_ONLN))
 * opens /sys/devices/system/cpu/online before any constructor runs. */
static void ensure_scenario(void) {
    const char* scen;
    if (g_scen_loaded) return;
    g_scen_loaded = 1;
    scen = getenv("DRVB_SCEN");
    if (scen) load_scenario(scen);
}

__attribute__((constructor)) static void shim_init(void) {
    size_t i;
    resolve_real();
    ensure_scenario();
    if (getenv("DRVB_DEBUG")) {
        for (i = 0; i < MAX_FILES; i++)
            if (g_files[i].used)
                log_line("SHIM debug: file \"%s\" len=%zu", g_files[i].path, g_files[i].len);
    }
}

static int blocked_prefix(const char* path) {
    return !strncmp(path, "/sys/", 5) || !strncmp(path, "/proc/", 6) ||
           !strcmp(path, "/sys") || !strcmp(path, "/proc");
}

static struct efd* fd_slot(void) {
    size_t i;
    for (i = 0; i < MAX_FDS; i++)
        if (!g_fds[i].used) return &g_fds[i];
    return NULL;
}

static struct efd* find_fd(int fd) {
    size_t i;
    for (i = 0; i < MAX_FDS; i++)
        if (g_fds[i].used && g_fds[i].fd == fd) return &g_fds[i];
    return NULL;
}

static const char* errno_name(int e) {
    switch (e) {
    case ENOENT: return "ENOENT";
    case EACCES: return "EACCES";
    case EINVAL: return "EINVAL";
    default: return "errno";
    }
}

static int handle_open(const char* path, int flags) {
    struct efile* f;
    struct efd* e;

    resolve_real();
    ensure_scenario();
    f = find_file(path);
    if (f) {
        e = fd_slot();
        if (!e) {
            log_line("SHIM open(\"%s\", 0x%x) = -1 EMFILE (shim table full)", path, flags);
            errno = EMFILE;
            return -1;
        }
        memset(e, 0, sizeof(*e));
        e->used = 1;
        e->fd = FAKE_FD_BASE + (int)(e - g_fds);
        e->f = f;
        e->pos = 0;
        log_line("SHIM open(\"%s\", 0x%x) = %d (emulated)", path, flags, e->fd);
        return e->fd;
    }
    if (blocked_prefix(path)) {
        log_line("SHIM open(\"%s\", 0x%x) = -1 ENOENT (not emulated)", path, flags);
        errno = ENOENT;
        return -1;
    }
    int fd = real_open(path, flags);
    log_line("SHIM open(\"%s\", 0x%x) = %d%s", path, flags, fd,
             fd < 0 ? errno_name(errno) : "");
    return fd;
}

int open(const char* path, int flags, ...) {
    return handle_open(path, flags);
}

ssize_t read(int fd, void* buf, size_t count) {
    struct efd* e = find_fd(fd);
    ssize_t ret;
    size_t want = count;

    resolve_real();
    if (!e) return real_read(fd, buf, count);
    size_t avail = e->f->len - e->pos;
    if (count > avail) count = avail;
    memcpy(buf, e->f->data + e->pos, count);
    e->pos += count;
    ret = (ssize_t)count;
    char hex[80];
    size_t h = count < 32 ? count : 32;
    size_t i;
    for (i = 0; i < h; i++)
        snprintf(hex + i * 2, 3, "%02x", ((unsigned char*)buf)[i]);
    hex[h * 2] = 0;
    log_line("SHIM read(%d, want=%zu) = %zd %s", fd, want, ret, hex);
    return ret;
}

int close(int fd) {
    struct efd* e = find_fd(fd);

    resolve_real();
    if (!e) return real_close(fd);
    log_line("SHIM close(%d)", fd);
    e->used = 0;
    return 0;
}

int property_get(const char* key, char* value, const char* default_value) {
    size_t i;
    const char* v = NULL;

    ensure_scenario();
    for (i = 0; i < MAX_PROPS; i++)
        if (g_props[i].used && !strcmp(g_props[i].name, key)) {
            v = g_props[i].value;
            break;
        }
    if (!v) v = default_value ? default_value : "";
    if (value) strcpy(value, v);
    log_line("SHIM property_get(\"%s\") = \"%s\"", key, v);
    return (int)strlen(v);
}

int __android_log_print(int prio, const char* tag, const char* fmt, ...) {
    char msg[512];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    log_line("SHIM log prio=%d tag=%s: %s", prio, tag ? tag : "?", msg);
    return (int)strlen(msg);
}
