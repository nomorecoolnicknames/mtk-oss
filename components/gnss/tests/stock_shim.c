// SPDX-License-Identifier: Apache-2.0
//
// Emulated kernel and chip for the differential test (tests/mnld_diff.sh):
// preloaded into the stock mnld + libmnl.so and into the open daemon under
// run32, so both talk to the same synthetic chip.  /dev/stpgps is a socketpair
// answered by that chip, /dev/gps a capture, /data and the gps sysfs knobs live
// under SHIM_DIR/root, NVRAM lid 0x32 is the synthetic record SHIM_DIR/GPS, the
// wall clock starts at SHIM_DIR/epoch.  Every frame written to the chip is
// logged to SHIM_DIR/tx.log as "ms tx cmd/len hex".

#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include "chip_stream.h"

static char g_dir[160];
static int g_chip_fd = -1, g_nmea_fd = -1;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static struct timespec g_t0;
static int g_obf;

static void init_once(void)
{
    static int done;
    if (done)
        return;
    done = 1;
    /* compiled in: the stock daemon does not pass the environment on */
    snprintf(g_dir, sizeof(g_dir), "%s", SHIM_DIR);
    clock_gettime(CLOCK_MONOTONIC, &g_t0);
}

static long ms_now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (t.tv_sec - g_t0.tv_sec) * 1000 + (t.tv_nsec - g_t0.tv_nsec) / 1000000;
}

static ssize_t rwrite(int fd, const void *b, size_t n)
{
    static ssize_t (*w)(int, const void *, size_t);
    if (!w)
        w = dlsym(RTLD_NEXT, "write");
    return w(fd, b, n);
}

static int ropen(const char *p, int f, mode_t m)
{
    static int (*o)(const char *, int, ...);
    if (!o)
        o = dlsym(RTLD_NEXT, "open");
    return o(p, f, m);
}

static void logto(const char *name, const char *fmt, ...)
{
    char line[4096];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (n <= 0)
        return;
    if (n >= (int)sizeof(line))
        n = sizeof(line) - 1;
    char path[256];
    snprintf(path, sizeof(path), "%s/%s", g_dir, name);
    pthread_mutex_lock(&g_lock);
    int fd = ropen(path, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd >= 0) {
        rwrite(fd, line, (size_t)n);
        close(fd);
    }
    pthread_mutex_unlock(&g_lock);
}

static const char *rewrite(const char *p, char *buf, size_t n)
{
    if (!p)
        return p;
    init_once();
    if (strncmp(p, "/data/", 6) == 0 || strncmp(p, "/sys/class/gpsdrv/", 18) == 0 ||
        strcmp(p, "/sbin/mnl.prop") == 0 || strncmp(p, "/sys/class/BOOT/", 16) == 0) {
        snprintf(buf, n, "%s/root%s", g_dir, p);
        return buf;
    }
    return p;
}

/* ---- synthetic chip ---- */

static pthread_mutex_t g_tx_lock = PTHREAD_MUTEX_INITIALIZER;
static void chip_send(int fd, uint8_t cmd, const uint8_t *p, size_t len)
{
    pthread_mutex_lock(&g_tx_lock);
    uint8_t body[1024], wire[2100];
    memcpy(body, p, len);
    if (g_obf)
        chip_deobfuscate(body, len);
    int n = chip_encode_frame(cmd, body, len, wire, sizeof(wire));
    if (n > 0)
        rwrite(fd, wire, (size_t)n);
    logto("rx.log", "%ld rx %02x/%zu\n", ms_now(), cmd, len);
    pthread_mutex_unlock(&g_tx_lock);
}

static void epoch(int fd, uint32_t tick)
{
    uint8_t b28[8] = {0};
    chip_wr_split32(b28 + 1, tick);
    chip_send(fd, 0x28, b28, sizeof(b28));
    uint8_t b30[57] = {0};
    chip_send(fd, 0x30, b30, sizeof(b30));
    uint8_t b2c[44] = {0};
    chip_wr_split32(b2c, tick);
    chip_send(fd, 0x2c, b2c, sizeof(b2c));
}

static uint32_t g_tick0; /* receiver tick in the answer to the first 05/5 */

/* The chip's own 1 Hz epoch clock, started by the first 0x1c. */
static void *epoch_thread(void *arg)
{
    int fd = (int)(intptr_t)arg;
    uint32_t tick = g_tick0;
    long next = ms_now() + 5;
    for (;;) {
        long now = ms_now();
        if (now < next) {
            usleep((useconds_t)(next - now) * 1000);
            continue;
        }
        tick += 1000;
        epoch(fd, tick);
        next += 1000;
    }
    return NULL;
}

/* Optional setting from a file in the work dir (name, length). */
static void file_payload(const char *name, uint8_t *p, size_t len)
{
    char path[256];
    snprintf(path, sizeof(path), "%s/%s", g_dir, name);
    int fd = ropen(path, O_RDONLY, 0);
    if (fd < 0)
        return;
    (void)!read(fd, p, len);
    close(fd);
}

static void *chip_thread(void *arg)
{
    int fd = (int)(intptr_t)arg;
    static uint8_t raw[16384], pay[CHIP_SPLITTER_PAYLOAD_MAX];
    chip_splitter_t sp;
    chip_splitter_init(&sp, raw, sizeof(raw), pay, sizeof(pay));
    uint32_t tick = 0;
    int got05 = 0;
    for (;;) {
        uint8_t buf[4096];
        ssize_t n = read(fd, buf, sizeof(buf));
        if (n <= 0)
            break;
        if (chip_splitter_push(&sp, buf, (size_t)n) != 0)
            continue;
        chip_frame_view_t v;
        size_t wire;
        while (chip_splitter_pop(&sp, &v, &wire) == 1) {
            char hex[2 * 1500 + 1];
            size_t k = v.payload_len > 1500 ? 1500 : v.payload_len;
            for (size_t i = 0; i < k; i++)
                snprintf(hex + 2 * i, 3, "%02x", v.payload[i]);
            hex[2 * k] = 0;
            logto("tx.log", "%ld tx %02x/%u %s\n", ms_now(), v.cmd, v.payload_len,
                  hex);
            if (v.cmd == 0x08 && v.payload_len == 106) {
                uint8_t r[10] = {0};
                chip_send(fd, 0x31, r, sizeof(r));
            } else if (v.cmd == 0x0c && v.payload_len >= 2) {
                uint8_t r[2] = {v.payload[0], v.payload[1]};
                chip_send(fd, 0x32, r, sizeof(r));
            } else if (v.cmd == 0x05 && v.payload_len == 5 && !got05) {
                got05 = 1;
                g_obf = 1;
                char b[16] = {0};
                file_payload("tick0", (uint8_t *)b, sizeof(b) - 1);
                g_tick0 = (uint32_t)strtoul(b, NULL, 0);
                uint8_t r[44] = {0};
                chip_wr_split32(r, g_tick0);
                chip_send(fd, 0x2c, r, sizeof(r));
            } else if (v.cmd == 0x1c && !tick) {
                tick = 1;
                pthread_t th;
                pthread_create(&th, NULL, epoch_thread, (void *)(intptr_t)fd);
                pthread_detach(th);
            } else if (v.cmd == 0x08 && v.payload_len == 2) {
                uint8_t r[4] = {0};
                chip_send(fd, 0x14, r, sizeof(r));
            }
        }
    }
    return NULL;
}

static void *nmea_thread(void *arg)
{
    int fd = (int)(intptr_t)arg;
    char path[256];
    snprintf(path, sizeof(path), "%s/nmea.txt", g_dir);
    int out = ropen(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    for (;;) {
        char buf[1024];
        ssize_t n = read(fd, buf, sizeof(buf));
        if (n <= 0)
            break;
        if (out >= 0)
            rwrite(out, buf, (size_t)n);
    }
    return NULL;
}


static int fake_dev(int chip)
{
    int sv[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0)
        return -1;
    pthread_t th;
    pthread_create(&th, NULL, chip ? chip_thread : nmea_thread, (void *)(intptr_t)sv[1]);
    pthread_detach(th);
    if (chip) {
        g_chip_fd = sv[0];
        clock_gettime(CLOCK_MONOTONIC, &g_t0);
    } else {
        g_nmea_fd = sv[0];
    }
    logto("calls.log", "%ld open %s -> %d\n", ms_now(), chip ? "chip" : "nmea", sv[0]);
    return sv[0];
}

static int maybe_dev(const char *p)
{
    init_once();
    if (p && strcmp(p, "/dev/stpgps") == 0)
        return fake_dev(1);
    if (p && strcmp(p, "/dev/gps") == 0)
        return fake_dev(0);
    return -2;
}

int open(const char *p, int f, ...)
{
    mode_t m = 0;
    if (f & O_CREAT) {
        va_list ap;
        va_start(ap, f);
        m = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    int d = maybe_dev(p);
    if (d != -2)
        return d;
    char b[320];
    const char *q = rewrite(p, b, sizeof(b));
    int r = ropen(q, f, m);
    if (q != p)
        logto("calls.log", "%ld open %s = %d\n", ms_now(), p, r);
    return r;
}

int openat(int dfd, const char *p, int f, ...)
{
    static int (*o)(int, const char *, int, ...);
    if (!o)
        o = dlsym(RTLD_NEXT, "openat");
    mode_t m = 0;
    if (f & O_CREAT) {
        va_list ap;
        va_start(ap, f);
        m = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    int d = maybe_dev(p);
    if (d != -2)
        return d;
    char b[320];
    const char *q = rewrite(p, b, sizeof(b));
    int r = o(dfd, q, f, m);
    if (q != p)
        logto("calls.log", "%ld openat %s = %d\n", ms_now(), p, r);
    return r;
}

FILE *fopen(const char *p, const char *mode)
{
    static FILE *(*o)(const char *, const char *);
    if (!o)
        o = dlsym(RTLD_NEXT, "fopen");
    char b[320];
    const char *q = rewrite(p, b, sizeof(b));
    FILE *r = o(q, mode);
    if (q != p)
        logto("calls.log", "%ld fopen %s %s = %p\n", ms_now(), p, mode, (void *)r);
    return r;
}

int access(const char *p, int m)
{
    static int (*o)(const char *, int);
    if (!o)
        o = dlsym(RTLD_NEXT, "access");
    char b[320];
    return o(rewrite(p, b, sizeof(b)), m);
}

int stat(const char *p, struct stat *s)
{
    static int (*o)(const char *, struct stat *);
    if (!o)
        o = dlsym(RTLD_NEXT, "stat");
    char b[320];
    return o(rewrite(p, b, sizeof(b)), s);
}

int mkdir(const char *p, mode_t m)
{
    static int (*o)(const char *, mode_t);
    if (!o)
        o = dlsym(RTLD_NEXT, "mkdir");
    char b[320];
    return o(rewrite(p, b, sizeof(b)), m);
}

int unlink(const char *p)
{
    static int (*o)(const char *);
    if (!o)
        o = dlsym(RTLD_NEXT, "unlink");
    char b[320];
    return o(rewrite(p, b, sizeof(b)));
}

int chmod(const char *p, mode_t m)
{
    static int (*o)(const char *, mode_t);
    if (!o)
        o = dlsym(RTLD_NEXT, "chmod");
    char b[320];
    return o(rewrite(p, b, sizeof(b)), m);
}

int chown(const char *p, uid_t u, gid_t g)
{
    (void)p; (void)u; (void)g;
    return 0;
}

static const struct sockaddr *rw_sun(const struct sockaddr *sa, socklen_t *len,
                                     struct sockaddr_un *tmp)
{
    if (!sa || sa->sa_family != AF_UNIX)
        return sa;
    const struct sockaddr_un *su = (const struct sockaddr_un *)sa;
    /* Abstract names are shared by every process of the host: give each run its own,
     * as the file SHIM_DIR/root/data/gps_mnl/<name>, with '_' for '/'. */
    int abstract = !su->sun_path[0] && su->sun_path[1];
    if (!abstract && strncmp(su->sun_path, "/data/", 6) != 0)
        return sa;
    memset(tmp, 0, sizeof(*tmp));
    tmp->sun_family = AF_UNIX;
    if (abstract) {
        init_once();
        snprintf(tmp->sun_path, sizeof(tmp->sun_path), "%s/root/data/gps_mnl/%.31s", g_dir,
                 su->sun_path + 1);
        for (char *c = strrchr(tmp->sun_path, 0) - strnlen(su->sun_path + 1, 31); *c; c++)
            if (*c == '/')
                *c = '_';
        *len = sizeof(*tmp);
        return (const struct sockaddr *)tmp;
    }
    char b[320];
    snprintf(tmp->sun_path, sizeof(tmp->sun_path), "%s", rewrite(su->sun_path, b, sizeof(b)));
    *len = sizeof(*tmp);
    return (const struct sockaddr *)tmp;
}

int bind(int fd, const struct sockaddr *sa, socklen_t len)
{
    static int (*o)(int, const struct sockaddr *, socklen_t);
    if (!o)
        o = dlsym(RTLD_NEXT, "bind");
    struct sockaddr_un t;
    sa = rw_sun(sa, &len, &t);
    return o(fd, sa, len);
}

int connect(int fd, const struct sockaddr *sa, socklen_t len)
{
    static int (*o)(int, const struct sockaddr *, socklen_t);
    if (!o)
        o = dlsym(RTLD_NEXT, "connect");
    struct sockaddr_un t;
    sa = rw_sun(sa, &len, &t);
    return o(fd, sa, len);
}

ssize_t sendto(int fd, const void *b, size_t n, int fl, const struct sockaddr *sa, socklen_t len)
{
    static ssize_t (*o)(int, const void *, size_t, int, const struct sockaddr *, socklen_t);
    if (!o)
        o = dlsym(RTLD_NEXT, "sendto");
    struct sockaddr_un t;
    sa = rw_sun(sa, &len, &t);
    return o(fd, b, n, fl, sa, len);
}

/* NVRAM record of lid 0x32 (F_ID returned through the hidden pointer). */
int NVM_GetFileDesc(void *out, int lid, int *recsize, int *recnum, int isread)
{
    static int (*o)(void *, int, int *, int *, int);
    if (lid == 0x32) {
        char path[256];
        init_once();
        snprintf(path, sizeof(path), "%s/GPS", g_dir);
        int fd = ropen(path, O_RDONLY, 0);
        memset(out, 0, 12);
        *(int *)out = fd;
        *recsize = 52;
        *recnum = 1;
        logto("calls.log", "%ld nvram lid 0x32 -> %d\n", ms_now(), fd);
        return 0;
    }
    if (!o)
        o = dlsym(RTLD_NEXT, "NVM_GetFileDesc");
    return o ? o(out, lid, recsize, recnum, isread) : -1;
}

int NVM_CloseFileDesc(int fd, int a, int b)
{
    (void)a; (void)b;
    if (fd >= 0)
        close(fd);
    return 1;
}

int property_get(const char *k, char *v, const char *def)
{
    init_once();
    const char *val = NULL;
    static char chip[16];
    if (!chip[0]) {
        snprintf(chip, sizeof(chip), "0x6735");
        file_payload("chipid", (uint8_t *)chip, 6);
    }
    if (strcmp(k, "persist.mtk.wcn.combo.chipid") == 0)
        val = chip;
    else if (strcmp(k, "service.nvram_init") == 0)
        val = "Ready";
    else
        val = def ? def : "";
    snprintf(v, 92, "%s", val);
    logto("calls.log", "%ld getprop %s -> %s\n", ms_now(), k, v);
    return (int)strlen(v);
}

int property_set(const char *k, const char *v)
{
    logto("calls.log", "%ld setprop %s=%s\n", ms_now(), k, v);
    return 0;
}

int ioctl(int fd, int req, ...)
{
    static int (*o)(int, int, ...);
    if (!o)
        o = dlsym(RTLD_NEXT, "ioctl");
    va_list ap;
    va_start(ap, req);
    void *arg = va_arg(ap, void *);
    va_end(ap);
    if (fd >= 0 && fd == g_chip_fd) {
        logto("calls.log", "%ld ioctl chip %#x\n", ms_now(), req);
        switch (req) {
        case 11: return 3;
        case 10: return 0;
        case 9: return 1;
        default: errno = (req & 0xff00) == 0x5400 ? ENOTTY : EFAULT; return -1;
        }
    }
    return o(fd, req, arg);
}

/* Logs of mnld/libmnl go to logcat; collect them here. */
int __android_log_write(int prio, const char *tag, const char *msg)
{
    init_once();
    logto("log.txt", "%ld %d %s: %s\n", ms_now(), prio, tag ? tag : "", msg ? msg : "");
    return 1;
}

int __android_log_buf_write(int buf, int prio, const char *tag, const char *msg)
{
    (void)buf;
    return __android_log_write(prio, tag, msg);
}

int __android_log_vprint(int prio, const char *tag, const char *fmt, va_list ap)
{
    char m[2048];
    vsnprintf(m, sizeof(m), fmt, ap);
    return __android_log_write(prio, tag, m);
}

int __android_log_print(int prio, const char *tag, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = __android_log_vprint(prio, tag, fmt, ap);
    va_end(ap);
    return r;
}

int __android_log_buf_print(int buf, int prio, const char *tag, const char *fmt, ...)
{
    (void)buf;
    va_list ap;
    va_start(ap, fmt);
    int r = __android_log_vprint(prio, tag, fmt, ap);
    va_end(ap);
    return r;
}

struct xlog_rec {
    const char *tag;
    const char *fmt;
    int prio;
};

int __xlog_buf_printf(int bufid, const struct xlog_rec *rec, ...)
{
    (void)bufid;
    char m[2048];
    va_list ap;
    va_start(ap, rec);
    vsnprintf(m, sizeof(m), rec && rec->fmt ? rec->fmt : "?", ap);
    va_end(ap);
    return __android_log_write(rec ? rec->prio : 0, rec && rec->tag ? rec->tag : "xlog", m);
}

/* Wall clock: SHIM_DIR/epoch (seconds since 1970) plus the time since start,
 * so both daemons see the same date. */
#include <sys/time.h>
static long long g_epoch = -1;
static struct timespec g_mono0;
static int real_clock(clockid_t id, struct timespec *ts)
{
    static int (*o)(clockid_t, struct timespec *);
    if (!o)
        o = dlsym(RTLD_NEXT, "clock_gettime");
    return o(id, ts);
}

static int fixed_now(struct timespec *ts)
{
    if (g_epoch == -1) {
        init_once();
        char b[32] = {0};
        file_payload("epoch", (uint8_t *)b, sizeof(b) - 1);
        g_epoch = b[0] ? atoll(b) : -2;
        real_clock(CLOCK_MONOTONIC, &g_mono0);
    }
    if (g_epoch < 0)
        return -1;
    struct timespec m;
    real_clock(CLOCK_MONOTONIC, &m);
    long long ns = (m.tv_sec - g_mono0.tv_sec) * 1000000000LL + (m.tv_nsec - g_mono0.tv_nsec);
    ts->tv_sec = (time_t)(g_epoch + ns / 1000000000LL);
    ts->tv_nsec = (long)(ns % 1000000000LL);
    return 0;
}

int clock_gettime(clockid_t id, struct timespec *ts)
{
    if ((id == CLOCK_REALTIME || id == CLOCK_REALTIME_COARSE) && fixed_now(ts) == 0)
        return 0;
    return real_clock(id, ts);
}

int gettimeofday(struct timeval *tv, struct timezone *tz)
{
    struct timespec ts;
    if (tv && fixed_now(&ts) == 0) {
        tv->tv_sec = ts.tv_sec;
        tv->tv_usec = ts.tv_nsec / 1000;
        return 0;
    }
    static int (*o)(struct timeval *, void *);
    if (!o)
        o = dlsym(RTLD_NEXT, "gettimeofday");
    return o(tv, tz);
}

time_t time(time_t *t)
{
    struct timespec ts;
    if (fixed_now(&ts) != 0)
        real_clock(CLOCK_REALTIME, &ts);
    if (t)
        *t = ts.tv_sec;
    return ts.tv_sec;
}

/* Absolute timeouts come from the shifted clock: move them to the real one. */
int pthread_cond_timedwait(pthread_cond_t *c, pthread_mutex_t *m, const struct timespec *abs)
{
    static int (*o)(pthread_cond_t *, pthread_mutex_t *, const struct timespec *);
    if (!o)
        o = dlsym(RTLD_NEXT, "pthread_cond_timedwait");
    struct timespec f, r, a;
    if (abs && fixed_now(&f) == 0) {
        real_clock(CLOCK_REALTIME, &r);
        long long d = (abs->tv_sec - f.tv_sec) * 1000000000LL + (abs->tv_nsec - f.tv_nsec);
        long long t = r.tv_sec * 1000000000LL + r.tv_nsec + d;
        a.tv_sec = t / 1000000000LL;
        a.tv_nsec = t % 1000000000LL;
        return o(c, m, &a);
    }
    return o(c, m, abs);
}
