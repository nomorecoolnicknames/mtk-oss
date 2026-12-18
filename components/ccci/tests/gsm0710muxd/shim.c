// SPDX-License-Identifier: Apache-2.0
/*
 * LD_PRELOAD shim for the gsm0710muxd differential test.
 *
 * The daemon expects three host paths that cannot exist in the test
 * environment and reads properties, which have no backing store here. The
 * shim maps the paths, fakes the property service and records every device
 * operation in a trace file. Both binaries (stock and replacement) run under
 * the same shim, so their traces are comparable.
 *
 *   /sys/kernel/ccci/version -> $SHIM_CCCI_VERSION
 *   /dev/ttyC0               -> $SHIM_TTYC0       (the fake modem pty slave)
 *   /dev/radio/<name>        -> $SHIM_RADIO/<name>
 *
 * Property values: $SHIM_PROP_<NAME> with the name upper-cased and every
 * character outside [A-Z0-9] replaced by '_'.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <unistd.h>

static char trace_buf[4096];

static void trace(const char* fmt, ...) {
    const char* path = getenv("SHIM_TRACE");
    int fd;
    int n;
    va_list ap;

    if (!path || !*path) return;
    n = snprintf(trace_buf, sizeof(trace_buf), "%d ", (int)getpid());
    va_start(ap, fmt);
    n += vsnprintf(trace_buf + n, sizeof(trace_buf) - n, fmt, ap);
    va_end(ap);
    if (n < (int)sizeof(trace_buf) - 1) trace_buf[n++] = '\n';
    fd = (int)syscall(SYS_openat, AT_FDCWD, path, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0) return;
    syscall(SYS_write, fd, trace_buf, n);
    syscall(SYS_close, fd);
}

static const char* radio_map(const char* path) {
    static char buf[512];
    const char* dir = getenv("SHIM_RADIO");

    if (!dir || !*dir || strncmp(path, "/dev/radio/", 11) != 0) return path;
    snprintf(buf, sizeof(buf), "%s/%s", dir, path + 11);
    return buf;
}

static const char* map_path(const char* path) {
    if (!path) return path;
    if (strcmp(path, "/sys/kernel/ccci/version") == 0) {
        const char* v = getenv("SHIM_CCCI_VERSION");
        return (v && *v) ? v : "/dev/null";
    }
    if (strcmp(path, "/dev/ttyC0") == 0) {
        const char* t = getenv("SHIM_TTYC0");
        if (t && *t) return t;
        return path;
    }
    return radio_map(path);
}

static int (*real_open)(const char*, int, ...);
static int (*real_openat)(int, const char*, int, ...);

static int do_open(const char* path, int flags, int mode) {
    const char* m = map_path(path);
    int fd;

    if (!real_open) real_open = dlsym(RTLD_NEXT, "open");
    fd = real_open(m, flags, mode);
    if (strcmp(m, path) != 0)
        trace("open %s -> %s flags=0x%x fd=%d errno=%d", path, m, flags, fd, fd < 0 ? errno : 0);
    return fd;
}

int open(const char* path, int flags, ...) {
    va_list ap;
    int mode;

    va_start(ap, flags);
    mode = va_arg(ap, int);
    va_end(ap);
    return do_open(path, flags, mode);
}

int __open(const char* path, int flags, ...) {
    va_list ap;
    int mode;

    va_start(ap, flags);
    mode = va_arg(ap, int);
    va_end(ap);
    return do_open(path, flags, mode);
}

int __open_2(const char* path, int flags) {
    return do_open(path, flags, 0);
}

int openat(int dirfd, const char* path, int flags, ...) {
    va_list ap;
    int mode;
    const char* m;
    int fd;

    va_start(ap, flags);
    mode = va_arg(ap, int);
    va_end(ap);
    m = map_path(path);
    if (!real_openat) real_openat = dlsym(RTLD_NEXT, "openat");
    fd = real_openat(dirfd, m, flags, mode);
    if (strcmp(m, path) != 0)
        trace("openat %s -> %s flags=0x%x fd=%d errno=%d", path, m, flags, fd, fd < 0 ? errno : 0);
    return fd;
}

int symlink(const char* target, const char* linkpath) {
    static int (*real)(const char*, const char*);
    const char* m = map_path(linkpath);
    int r;

    if (!real) real = dlsym(RTLD_NEXT, "symlink");
    r = real(target, m);
    trace("symlink %s -> %s ret=%d", target, m, r);
    return r;
}

int chown(const char* path, uid_t owner, gid_t group) {
    static int (*real)(const char*, uid_t, gid_t);
    const char* m = map_path(path);
    int r;

    if (!real) real = dlsym(RTLD_NEXT, "chown");
    r = real(m, owner, group);
    trace("chown %s %d %d ret=%d", m, (int)owner, (int)group, r);
    return r;
}

int chmod(const char* path, mode_t mode) {
    static int (*real)(const char*, mode_t);
    const char* m = map_path(path);
    int r;

    if (!real) real = dlsym(RTLD_NEXT, "chmod");
    r = real(m, mode);
    trace("chmod %s %o ret=%d", m, (unsigned)mode, r);
    return r;
}

int unlink(const char* path) {
    static int (*real)(const char*);
    const char* m = map_path(path);
    int r;

    if (!real) real = dlsym(RTLD_NEXT, "unlink");
    r = real(m);
    trace("unlink %s ret=%d", m, r);
    return r;
}

#define MAXPROP 64
static char prop_names[MAXPROP][96];
static char prop_vals[MAXPROP][96];
static int prop_count;

static void prop_key(const char* name, char* out, size_t n) {
    size_t i;
    size_t j = 0;
    static const char prefix[] = "SHIM_PROP_";

    for (i = 0; prefix[i] && j + 1 < n; i++) out[j++] = prefix[i];
    for (i = 0; name[i] && j + 1 < n; i++) {
        char c = name[i];

        out[j++] = (c >= 'a' && c <= 'z')
                           ? (char)(c - 'a' + 'A')
                           : (c >= 'A' && c <= 'Z') ? c : (c >= '0' && c <= '9') ? c : '_';
    }
    out[j] = 0;
}

int __system_property_get(const char* name, char* value) {
    char key[96];
    const char* v = NULL;
    int i;

    for (i = 0; i < prop_count; i++) {
        if (strcmp(prop_names[i], name) == 0) {
            v = prop_vals[i];
            break;
        }
    }
    if (!v) {
        prop_key(name, key, sizeof(key));
        v = getenv(key);
    }
    if (!v || !*v) {
        value[0] = 0;
        trace("propget %s=(unset)", name);
        return 0;
    }
    strncpy(value, v, 91);
    value[91] = 0;
    trace("propget %s=%s", name, value);
    return (int)strlen(value);
}

int __system_property_set(const char* name, const char* value) {
    int i;

    trace("propset %s=%s", name, value ? value : "(null)");
    for (i = 0; i < prop_count; i++) {
        if (strcmp(prop_names[i], name) == 0) {
            strncpy(prop_vals[i], value ? value : "", 95);
            return 0;
        }
    }
    if (prop_count < MAXPROP) {
        strncpy(prop_names[prop_count], name, 95);
        strncpy(prop_vals[prop_count], value ? value : "", 95);
        prop_count++;
    }
    return 0;
}

int property_get(const char* name, char* value, const char* default_value) {
    char tmp[92];
    int n = __system_property_get(name, tmp);

    if (n <= 0) {
        if (default_value) {
            strncpy(value, default_value, 91);
            value[91] = 0;
            return (int)strlen(value);
        }
        value[0] = 0;
        return 0;
    }
    strncpy(value, tmp, 91);
    value[91] = 0;
    return n;
}

int property_set(const char* name, const char* value) {
    return __system_property_set(name, value);
}

int __system_property_find(const char* name) {
    (void)name;
    return 0;
}
