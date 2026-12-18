// SPDX-License-Identifier: Apache-2.0
/*
 * LD_PRELOAD shim that turns the process into the RIL test world: it redirects
 * the multiplexer pty nodes listed in RIL_EMU_CHAN to ptys owned by the
 * harness, serves the CCCI sysfs attributes and Android properties, fakes the
 * binder device, reports the framework's peer credentials and records every
 * open, property, log and ioctl event to RIL_EMU_CHAN_LOG.
 *
 * The hooks use raw syscalls and a re-entrancy guard: they run while the
 * dynamic loader and libc hold their own locks, and stdio from inside them
 * would deadlock.
 *
 * Environment:
 *   RIL_EMU_CHAN=name=/dev/pts/N;name=/dev/pts/M;...   channel -> pty slave
 *   RIL_EMU_CHAN_LOG=/path/to/file                     open()/property/log trace
 *   RIL_EMU_PROPS=/path/to/props                       key=value property table
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <unistd.h>

#include "ril_kernel.h"

#define PROP_NAME_MAX 32
#define PROP_VALUE_MAX 92

/* property_get copies the value and one NUL and never pads with NULs; callers
 * may pass a buffer only as large as the value. */
static void copy_val(char* dst, const char* src) {
    int n = 0;
    if (src)
        while (src[n] && n < PROP_VALUE_MAX - 1) {
            dst[n] = src[n];
            n++;
        }
    dst[n] = 0;
}

#define MAXCH 32
struct chan {
    char name[64];
    char path[128];
};
static struct chan gChan[MAXCH];
static int gChanFd[MAXCH] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
static int gChanN;
static int gLogFd = -1;
static int gInited;
static __thread int gInLog;
/* Logging stays off until the harness calls ril_shim_enable(). The dynamic
 * loader logs through liblog while holding its own locks, and doing real work
 * there deadlocks the process before main() runs. */
static int gEnable;

#define MAXPROP 64
static struct prop {
    char key[PROP_NAME_MAX + 1];
    char val[PROP_VALUE_MAX + 1];
} gProp[MAXPROP];
static int gPropN;

static int real_open(const char* path, int flags, int mode) {
    return (int)syscall(__NR_openat, AT_FDCWD, path, flags, mode);
}

static void raw_write(const char* p, size_t n) {
    ssize_t r;
    do {
        r = syscall(__NR_write, gLogFd, p, n);
    } while (r < 0 && errno == EINTR);
}

static void logf_(const char* fmt, ...) {
    char buf[1200];
    int n;
    va_list ap;
    if (gLogFd < 0 || gInLog || !gEnable) return;
    gInLog = 1;
    va_start(ap, fmt);
    n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n > 0) raw_write(buf, (size_t)n < sizeof(buf) ? (size_t)n : sizeof(buf) - 1);
    gInLog = 0;
}

/* read a whole file through raw syscalls */
static int slurp(const char* path, char* dst, int cap) {
    int fd, n, off = 0;
    fd = real_open(path, O_RDONLY, 0);
    if (fd < 0) return -1;
    while (off < cap - 1) {
        n = (int)syscall(__NR_read, fd, dst + off, (size_t)(cap - 1 - off));
        if (n <= 0) break;
        off += n;
    }
    syscall(__NR_close, fd);
    dst[off] = 0;
    return off;
}

static void store_prop(const char* key, int klen, const char* val, int vlen) {
    if (gPropN >= MAXPROP || klen <= 0 || klen > PROP_NAME_MAX) return;
    if (vlen > PROP_VALUE_MAX) vlen = PROP_VALUE_MAX;
    memcpy(gProp[gPropN].key, key, (size_t)klen);
    gProp[gPropN].key[klen] = 0;
    memcpy(gProp[gPropN].val, val, (size_t)vlen);
    gProp[gPropN].val[vlen] = 0;
    gPropN++;
}

static void load_props(const char* path) {
    static char buf[8192];
    int n, i, start = 0;
    if (slurp(path, buf, sizeof(buf)) <= 0) return;
    n = (int)strlen(buf);
    for (i = 0; i <= n; i++) {
        if (i == n || buf[i] == '\n') {
            int k = start, eq = -1, j;
            if (i > start && buf[start] != '#') {
                for (j = start; j < i; j++)
                    if (buf[j] == '=') {
                        eq = j;
                        break;
                    }
                if (eq > start) store_prop(buf + k, eq - start, buf + eq + 1, i - eq - 1);
            }
            start = i + 1;
        }
    }
}

static void init_once(void) {
    static char envbuf[4096];
    const char* env;
    char *p, *out;
    if (gInited) return;
    gInited = 1;
    env = getenv("RIL_EMU_CHAN_LOG");
    if (env) gLogFd = real_open(env, O_WRONLY | O_CREAT | O_APPEND, 0666);
    env = getenv("RIL_EMU_CHAN");
    if (env) {
        /* name=path;name=path;... parsed by hand: no strtok inside loader hooks */
        int len = (int)strlen(env);
        if (len > (int)sizeof(envbuf) - 1) len = (int)sizeof(envbuf) - 1;
        memcpy(envbuf, env, (size_t)len);
        envbuf[len] = 0;
        p = envbuf;
        while (*p && gChanN < MAXCH) {
            char* eq = strchr(p, '=');
            char* sc = strchr(p, ';');
            if (!eq) break;
            out = eq;
            *out++ = 0;
            if (sc) *sc = 0;
            if ((size_t)(eq - p) < sizeof(gChan[0].name) && strlen(out) < sizeof(gChan[0].path)) {
                strcpy(gChan[gChanN].name, p);
                strcpy(gChan[gChanN].path, out);
                gChanN++;
            }
            if (!sc) break;
            p = sc + 1;
        }
    }
    env = getenv("RIL_EMU_PROPS");
    if (env) load_props(env);
    logf_("SHIM init: %d channels, %d properties, log fd %d\n", gChanN, gPropN, gLogFd);
}

/* The harness calls this before it dlopens the library under test. Until then
 * every hook passes straight through: libc's own start-up reads properties and
 * logs while holding libc locks, and running this file's code there deadlocks
 * the process before main(). */
void ril_shim_enable(void) {
    init_once();
    gEnable = 1;
    logf_("SHIM enabled: %d channels, %d props\n", gChanN, gPropN);
    for (int i = 0; i < gChanN; i++)
        logf_("SHIM chan %d: %s -> %s\n", i, gChan[i].name, gChan[i].path);
}

/* libbinder's ProcessState fatal-exits when the binder device cannot be opened
 * (frameworks/native/libs/binder/ProcessState.cpp:411).  The test host has no
 * binder driver, so hand out /dev/zero and answer BINDER_VERSION with the
 * protocol version from ril_binder.h; no transaction can complete. */
static int gBinderFd[8] = {-1, -1, -1, -1, -1, -1, -1, -1};

static int fake_binder(const char* path, int flags, int mode) {
    const char* names[] = {RIL_BINDER_DEV, RIL_BINDER_HW_DEV, RIL_BINDER_VND_DEV};
    int i, k;
    for (i = 0; i < 3; i++) {
        if (strcmp(path, names[i]) != 0) continue;
        for (k = 0; k < 8; k++) {
            if (gBinderFd[k] < 0) {
                int fd = real_open("/dev/zero", O_RDWR, 0);
                gBinderFd[k] = fd;
                logf_("SHIM open %s -> /dev/zero = %d\n", path, fd);
                return fd;
            }
        }
    }
    return -2;
}

static int is_binder_fd(int fd) {
    int k;
    for (k = 0; k < 8; k++)
        if (fd == gBinderFd[k] && fd >= 0) return 1;
    return 0;
}

int ioctl(int fd, int req, ...) {
    va_list ap;
    void* arg;
    va_start(ap, req);
    arg = va_arg(ap, void*);
    va_end(ap);
    if (gEnable && is_binder_fd(fd) && (unsigned)req == (unsigned)RIL_BINDER_VERSION_IOCTL) {
        if (arg) *(int*)arg = RIL_BINDER_PROTOCOL_VERSION;
        logf_("SHIM ioctl BINDER_VERSION on %d -> %d\n", fd, RIL_BINDER_PROTOCOL_VERSION);
        return 0;
    }
    return (int)syscall(__NR_ioctl, fd, req, arg);
}

/* CCCI sysfs attributes from platform/mt6735-k3.18/ril_ccci.h.  The stock RIL
 * reads version to choose its CCCI control node.  kcfg_setting and the mdsys1
 * attributes are placeholders: their contents are not used by the tested
 * request paths. */
struct synth {
    const char* path;
    const char* text;
    int fd;
};
static struct synth gSynth[] = {{RIL_CCCI_ATTR_VERSION, RIL_CCCI_VERSION_TEXT, -1},
                                {RIL_CCCI_ATTR_BOOT, RIL_CCCI_BOOT_TEXT, -1},
                                {RIL_CCCI_ATTR_MD_EN, RIL_CCCI_MD_EN_TEXT, -1},
                                {RIL_CCCI_ATTR_DEBUG, RIL_CCCI_DEBUG_TEXT, -1},
                                {RIL_CCCI_ATTR_KCFG_SETTING, "\n", -1},
                                {RIL_CCCI_MDSYS_DUMP, "\n", -1},
                                {RIL_CCCI_MDSYS_CONTROL, "\n", -1},
                                {RIL_CCCI_MDSYS_PARAMETER, "\n", -1},
                                {RIL_CCCI_MDSYS_FILTER, "\n", -1},
                                {RIL_CCCI_MDSYS_MD_RXD, "\n", -1},
                                {NULL, NULL, -1}};

static int synth_fd(struct synth* sy) {
    char name[96];
    int fd;
    if (sy->fd >= 0) {
        lseek(sy->fd, 0, SEEK_SET);
        return dup(sy->fd);
    }
    snprintf(name, sizeof(name), "/tmp/rilshim-%d", (int)(sy - gSynth));
    unlink(name);
    fd = real_open(name, O_RDWR | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) return -1;
    if (sy->text && *sy->text) (void)syscall(__NR_write, fd, sy->text, strlen(sy->text));
    unlink(name);
    sy->fd = fd;
    lseek(fd, 0, SEEK_SET);
    return dup(fd);
}

static int synth_open(const char* path) {
    int i;
    for (i = 0; gSynth[i].path; i++) {
        if (strcmp(gSynth[i].path, path) == 0) {
            int fd = synth_fd(&gSynth[i]);
            if (fd >= 0) logf_("SHIM open %s -> %d (ccci sysfs fixture)\n", path, fd);
            return fd;
        }
    }
    return -1;
}

/* Redirect a multiplexer path listed in RIL_EMU_CHAN to its harness pty.
 * Returns -1 when the path is not ours. */
static int redirect(const char* path, int flags, int mode) {
    int k;
    init_once();
    for (k = 0; k < gChanN; k++) {
        if (strcmp(gChan[k].name, path) == 0) {
            int fd = real_open(gChan[k].path, flags, mode);
            gChanFd[k] = fd;
            logf_("SHIM open %s -> %s = %d\n", path, gChan[k].path, fd);
            return fd;
        }
    }
    return -1;
}

int open(const char* path, int flags, ...) {
    va_list ap;
    int mode = 0, fd;
    va_start(ap, flags);
    mode = va_arg(ap, int);
    va_end(ap);
    if (!gEnable) return real_open(path, flags, mode);
    fd = redirect(path, flags, mode);
    if (fd >= 0) return fd;
    if (path && (fd = fake_binder(path, flags, mode)) >= 0) return fd;
    if (path && (fd = synth_open(path)) >= 0) return fd;
    fd = real_open(path, flags, mode);
    if (path && strncmp(path, "/dev/", 5) == 0)
        logf_("SHIM open-pass %s -> %d (errno %d)\n", path, fd, errno);
    return fd;
}

int open64(const char* path, int flags, ...) {
    va_list ap;
    int mode = 0, fd;
    va_start(ap, flags);
    mode = va_arg(ap, int);
    va_end(ap);
    if (!gEnable) return real_open(path, flags, mode);
    fd = redirect(path, flags, mode);
    if (fd >= 0) return fd;
    if (path && (fd = fake_binder(path, flags, mode)) >= 0) return fd;
    if (path && (fd = synth_open(path)) >= 0) return fd;
    return real_open(path, flags, mode);
}

/* bionic's fortified entry points; the vendor RIL is built with
 * _FORTIFY_SOURCE and reaches open() through __open_2, which a plain `open`
 * interposition therefore never sees. */
int __open_2(const char* path, int flags) {
    int fd;
    if (!gEnable) return real_open(path, flags, 0);
    fd = redirect(path, flags, 0);
    if (fd >= 0) return fd;
    if (path && (fd = fake_binder(path, flags, 0)) >= 0) return fd;
    if (path && (fd = synth_open(path)) >= 0) return fd;
    return real_open(path, flags, 0);
}

int __openat_2(int dirfd, const char* path, int flags) {
    int fd;
    if (gEnable && dirfd == AT_FDCWD) {
        fd = redirect(path, flags, 0);
        if (fd >= 0) return fd;
        if (path && (fd = fake_binder(path, flags, 0)) >= 0) return fd;
        if (path && (fd = synth_open(path)) >= 0) return fd;
    }
    return (int)syscall(__NR_openat, dirfd, path, flags, 0);
}

/* libril checks who is on the other end of the rild socket with SO_PEERCRED
 * and refuses anything but the radio user:
 *
 *     RILD can't accept socket from process bluetooth
 *     RILD must accept socket from radio
 *
 * On the phone the client is the framework, which runs as radio (1001). Here
 * the harness client runs as whatever this container gives us (1002, which
 * libril classifies as bluetooth), so the credentials it sees are the
 * framework's. RIL_EMU_PEER_UID/RIL_EMU_PEER_GID override; the default is AID_RADIO.
 * A credential that is not asked for, or a different socket option, passes
 * through untouched. */
struct shim_ucred {
    int pid;
    unsigned int uid;
    unsigned int gid;
};

int getsockopt(int fd, int level, int optname, void* optval, socklen_t* optlen) {
    logf_("SHIM getsockopt entry fd=%d level=%d opt=%d\n", fd, level, optname);
    if (gEnable && level == SOL_SOCKET && optname == SO_PEERCRED && optval && optlen &&
        *optlen >= sizeof(struct shim_ucred)) {
        const char* u = getenv("RIL_EMU_PEER_UID");
        const char* g = getenv("RIL_EMU_PEER_GID");
        struct shim_ucred* cr = (struct shim_ucred*)optval;
        cr->pid = (int)getpid();
        cr->uid = u ? (unsigned int)atoi(u) : 1001;
        cr->gid = g ? (unsigned int)atoi(g) : 1001;
        *optlen = sizeof(struct shim_ucred);
        logf_("SHIM getsockopt SO_PEERCRED -> uid %u gid %u\n", cr->uid, cr->gid);
        return 0;
    }
    return (int)syscall(__NR_getsockopt, fd, level, optname, optval, optlen);
}

/* libril decides whether to accept a client on the rild socket by name:
 * it takes the peer's uid from SO_PEERCRED and compares getpwuid(uid)->pw_name
 * with "radio" ("RILD must accept socket from radio", librilmtk 0x13c1e).
 * The harness client is the framework, but this container runs it as uid
 * 1002, which the phone's account table calls "bluetooth". Report the name of
 * the framework's account instead; RIL_EMU_PEER_NAME overrides. */
static struct {
    char* pw_name;
    char* pw_passwd;
    unsigned int pw_uid;
    unsigned int pw_gid;
    char* pw_gecos;
    char* pw_dir;
    char* pw_shell;
} gPw;

void* getpwuid(unsigned int uid) {
    const char* nm = getenv("RIL_EMU_PEER_NAME");
    logf_("SHIM getpwuid(%u)\n", uid);
    gPw.pw_name = (char*)(nm ? nm : "radio");
    gPw.pw_passwd = (char*)"*";
    gPw.pw_uid = uid;
    gPw.pw_gid = uid;
    gPw.pw_gecos = (char*)"";
    gPw.pw_dir = (char*)"/";
    gPw.pw_shell = (char*)"/system/bin/sh";
    return &gPw;
}

int symlink(const char* oldpath, const char* newpath) {
    if (!gEnable) return (int)syscall(__NR_symlinkat, oldpath, AT_FDCWD, newpath);
    init_once();
    logf_("SHIM symlink %s -> %s\n", newpath, oldpath);
    return 0;
}

int property_get(const char* key, char* value, const char* default_value) {
    int i;
    if (!gEnable) {
        copy_val(value, default_value);
        return (int)strlen(value);
    }
    init_once();
    for (i = 0; i < gPropN; i++) {
        if (strcmp(gProp[i].key, key) == 0) {
            copy_val(value, gProp[i].val);
            logf_("SHIM property_get %s = \"%s\"\n", key, value);
            return (int)strlen(value);
        }
    }
    copy_val(value, default_value);
    logf_("SHIM property_get %s -> default \"%s\"\n", key, value);
    return (int)strlen(value);
}

int property_set(const char* key, const char* value) {
    int i;
    if (!gEnable) return 0;
    init_once();
    logf_("SHIM property_set %s = \"%s\"\n", key, value ? value : "(null)");
    for (i = 0; i < gPropN; i++) {
        if (strcmp(gProp[i].key, key) == 0) {
            strncpy(gProp[i].val, value ? value : "", PROP_VALUE_MAX - 1);
            gProp[i].val[PROP_VALUE_MAX - 1] = 0;
            return 0;
        }
    }
    if (gPropN < MAXPROP && strlen(key) <= PROP_NAME_MAX) {
        strncpy(gProp[gPropN].key, key, PROP_NAME_MAX);
        gProp[gPropN].key[PROP_NAME_MAX] = 0;
        strncpy(gProp[gPropN].val, value ? value : "", PROP_VALUE_MAX - 1);
        gProp[gPropN].val[PROP_VALUE_MAX - 1] = 0;
        gPropN++;
        return 0;
    }
    return -1;
}

int __system_property_get(const char* key, char* value) {
    return property_get(key, value, NULL);
}

/* Capture liblog output to the test trace. */
static int vlog(int prio, const char* tag, const char* fmt, va_list ap) {
    char msg[1024];
    if (!gEnable) return 0;
    init_once();
    if (gLogFd < 0 || gInLog) return 0;
    gInLog = 1;
    vsnprintf(msg, sizeof(msg), fmt, ap);
    gInLog = 0;
    logf_("LOG  %d [%s] %s\n", prio, tag ? tag : "?", msg);
    return 0;
}

int __android_log_buf_print(int bufID, int prio, const char* tag, const char* fmt, ...) {
    va_list ap;
    int r;
    (void)bufID;
    va_start(ap, fmt);
    r = vlog(prio, tag, fmt, ap);
    va_end(ap);
    return r;
}

int __android_log_print(int prio, const char* tag, const char* fmt, ...) {
    va_list ap;
    int r;
    va_start(ap, fmt);
    r = vlog(prio, tag, fmt, ap);
    va_end(ap);
    return r;
}
