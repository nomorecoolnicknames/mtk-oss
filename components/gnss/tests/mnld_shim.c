// SPDX-License-Identifier: Apache-2.0
//
// Emulated kernel for the mnld tests, preloaded into the guest with
// LD_PRELOAD.  It answers the two device nodes the daemon opens:
//
//   /dev/stpgps  a byte stream that behaves like the STP channel: writes are
//                captured and answered frame by frame with a synthetic chip
//                stream, reads return that stream.  The daemon's own reads and
//                writes are untouched, so the code under test is the real one.
//   /dev/gps     a stream that records the NMEA bytes the daemon writes.
//
// Both are socketpairs; every other syscall on those descriptors is the real
// one from bionic.  The sysfs knobs (/sys/class/gpsdrv/gps/*) are mapped to
// files in the test directory.  Nothing here is a recorded byte: the chip
// replies are generated from the layout in SPEC.md section 5.2 with counters
// and channel numbers, and AUDIT.md section 9 gives the kernel answers they
// stand for.
//
// Environment:
//   MNLD_SHIM_CHIP   device path to emulate (default /dev/stpgps)
//   MNLD_SHIM_NMEA   NMEA path to emulate (default /dev/gps)
//   MNLD_SHIM_DIR    directory for captured TX bytes, NMEA and the call log
//   MNLD_SHIM_TICKS  cycles to answer before the synthetic chip goes quiet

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
#include <unistd.h>

#include "chip_stream.h"
#include "sky.h"

/* The made-up receiver of the sky run (tests/mnld.sh checks the NMEA). */
#define SHIM_SKY_LAT 30.25
#define SHIM_SKY_LON 20.5
#define SHIM_SKY_H 100.0
#define SHIM_SKY_WEEK 2449
#define SHIM_SKY_TOW 380030.0

#define SHIM_MAX_FDS 256

/* Id the daemon uses for its 1 Hz tick frame (SPEC.md section 7.2). */
#define SHIM_TICK_CMD 0x1C
/* Payload size of the start-up configuration frame (SPEC.md section 7.2). */
#define SHIM_CFG_LEN 106
/* sysfs attributes of the legacy gps driver (SPEC.md section 1.6). */
#define SHIM_SYSFS_PREFIX "/sys/class/gpsdrv/"

static int (*real_open)(const char *, int, ...);
static int (*real_openat)(int, const char *, int, ...);
static ssize_t (*real_write)(int, const void *, size_t);
static int (*real_close)(int);
static int (*real_ioctl)(int, int, ...);

static char g_chip[128];
static char g_nmea[128];
static char g_dir[128];

static int g_log_fd = -1;
static int g_tx_fd = -1;
static int g_nmea_cap = -1;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

struct faked {
    int used;
    int kind; /* 1 = chip, 2 = nmea, 3 = sysfs */
    char name[128];
};
static struct faked g_fds[SHIM_MAX_FDS];

static void shim_init(void)
{
    static int done;
    if (done)
        return;
    done = 1;
    real_open = dlsym(RTLD_NEXT, "open");
    real_openat = dlsym(RTLD_NEXT, "openat");
    real_write = dlsym(RTLD_NEXT, "write");
    real_close = dlsym(RTLD_NEXT, "close");
    real_ioctl = dlsym(RTLD_NEXT, "ioctl");
    const char *p;
    p = getenv("MNLD_SHIM_CHIP");
    snprintf(g_chip, sizeof(g_chip), "%s", p ? p : "/dev/stpgps");
    p = getenv("MNLD_SHIM_NMEA");
    snprintf(g_nmea, sizeof(g_nmea), "%s", p ? p : "/dev/gps");
    p = getenv("MNLD_SHIM_DIR");
    snprintf(g_dir, sizeof(g_dir), "%s", p ? p : "/tmp");
}

static void logf_ioctl(int request);

static void shim_log(const char *fmt, ...)
{
    char line[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (n <= 0)
        return;
    pthread_mutex_lock(&g_lock);
    if (g_log_fd < 0) {
        char path[192];
        snprintf(path, sizeof(path), "%s/shim.log", g_dir);
        g_log_fd = real_open(path, O_WRONLY | O_CREAT | O_APPEND, 0644);
    }
    if (g_log_fd >= 0)
        (void)!real_write(g_log_fd, line, (size_t)n);
    pthread_mutex_unlock(&g_lock);
}

static int take_slot(int fd, int kind, const char *name)
{
    if (fd < 0 || fd >= SHIM_MAX_FDS)
        return -1;
    g_fds[fd].used = 1;
    g_fds[fd].kind = kind;
    snprintf(g_fds[fd].name, sizeof(g_fds[fd].name), "%s", name);
    return fd;
}

static void logf_ioctl(int request)
{
    shim_log("ioctl chip %d\n", request);
}

/* ---- synthetic chip -------------------------------------------------- */

/* After the post-download 0x05 the chip obfuscates its payloads (libmnl
 * func_958e undoes it); the synthetic chip does the same. */
static int g_obfuscate;

static void send_frame(int fd, uint8_t cmd, const uint8_t *payload, size_t len)
{
    uint8_t wire[CHIP_SPLITTER_PAYLOAD_MAX + 16];
    uint8_t body[CHIP_SPLITTER_PAYLOAD_MAX];
    if (len > sizeof(body))
        return;
    memcpy(body, payload, len);
    if (g_obfuscate)
        chip_deobfuscate(body, len);
    int n = chip_encode_frame(cmd, body, len, wire, sizeof(wire));
    if (n > 0)
        (void)!real_write(fd, wire, (size_t)n);
}

/* Measurements for the channels in the request: one 0x29 block per channel
 * slot with the fields filled from a counter, so a decode error shows up as a
 * mismatch instead of hiding in a zero payload. */
static void answer_measurements(int fd, uint32_t tick)
{
    uint8_t block[8];
    for (int i = 0; i < 8; i++)
        block[i] = (uint8_t)(tick + (uint32_t)i);
    send_frame(fd, 0x28, block, sizeof(block));

    for (int ch = 0; ch < 4; ch++) {
        uint8_t m[57];
        memset(m, 0, sizeof(m));
        m[0] = (uint8_t)ch;
        m[1] = 0;
        for (int i = 2; i < 57; i++)
            m[i] = (uint8_t)(tick * 3 + (uint32_t)ch * 7 + (uint32_t)i);
        send_frame(fd, 0x29, m, sizeof(m));
    }

    uint8_t status[57];
    memset(status, 0, sizeof(status));
    status[0] = (uint8_t)tick;
    send_frame(fd, 0x30, status, sizeof(status));

    uint8_t timefix[44];
    memset(timefix, 0, sizeof(timefix));
    timefix[0] = (uint8_t)tick;
    send_frame(fd, 0x2c, timefix, sizeof(timefix));
}

/* MNLD_SHIM_SKY set: the chip tracks the made-up sky of tests/sky.c instead
 * (all navigation words on the first epoch), so the daemon can fix. */
static void answer_sky(int fd, uint32_t tick)
{
    static sky_t sky;
    static int init;
    if (!init) {
        sky_init(&sky, SHIM_SKY_LAT, SHIM_SKY_LON, SHIM_SKY_H, SHIM_SKY_WEEK, SHIM_SKY_TOW);
        init = 1;
    }
    sky_frame_t f[SKY_MAX_FRAMES];
    int n = sky_epoch(&sky, tick, tick == 1 ? 2 : 0, f, SKY_MAX_FRAMES);
    for (int i = 0; i < n; i++)
        send_frame(fd, f[i].cmd, f[i].payload, f[i].len);
}

struct replay_arg {
    int fd; /* chip side of the socketpair */
};

static void *replay_thread(void *arg)
{
    struct replay_arg *ra = arg;
    int fd = ra->fd;
    static uint8_t raw[8192];
    static uint8_t payload[CHIP_SPLITTER_PAYLOAD_MAX];
    chip_splitter_t sp;
    chip_splitter_init(&sp, raw, sizeof(raw), payload, sizeof(payload));

    uint32_t tick = 0;

    for (;;) {
        uint8_t buf[512];
        ssize_t n = read(fd, buf, sizeof(buf));
        if (n <= 0)
            break;
        pthread_mutex_lock(&g_lock);
        if (g_tx_fd < 0) {
            char path[192];
            snprintf(path, sizeof(path), "%s/tx.bin", g_dir);
            g_tx_fd = real_open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        }
        if (g_tx_fd >= 0)
            (void)!real_write(g_tx_fd, buf, (size_t)n);
        pthread_mutex_unlock(&g_lock);

        if (chip_splitter_push(&sp, buf, (size_t)n) != 0)
            continue;
        chip_frame_view_t v;
        size_t wire = 0;
        while (chip_splitter_pop(&sp, &v, &wire) == 1) {
            shim_log("tx cmd=%02x plen=%u\n", v.cmd, v.payload_len);
            switch (v.cmd) {
            case 0x08:
                if (v.payload_len == SHIM_CFG_LEN) {
                    uint8_t reply[10];
                    memset(reply, 0, sizeof(reply));
                    send_frame(fd, 0x31, reply, sizeof(reply));
                }
                break;
            case 0x0C: {
                /* One 0x32 per fragment, echoing the sequence number, which
                 * is what the recording shows. */
                uint8_t echo[2] = {0, 0};
                if (v.payload_len >= 2) {
                    echo[0] = v.payload[0];
                    echo[1] = v.payload[1];
                }
                send_frame(fd, 0x32, echo, sizeof(echo));
                break;
            }
            case 0x05:
                /* Only the 05/5 after the download is answered, as recorded. */
                if (v.payload_len == 5 && !g_obfuscate) {
                    g_obfuscate = 1;
                    uint8_t reply[44];
                    memset(reply, 0, sizeof(reply));
                    send_frame(fd, 0x2C, reply, sizeof(reply));
                }
                break;
            case SHIM_TICK_CMD:
                tick++;
                if (getenv("MNLD_SHIM_SKY"))
                    answer_sky(fd, tick);
                else
                    answer_measurements(fd, tick);
                break;
            default:
                break;
            }
        }
    }
    return NULL;
}

/* ---- NMEA capture ---------------------------------------------------- */

static void *nmea_thread(void *arg)
{
    struct replay_arg *ra = arg;
    int fd = ra->fd;
    for (;;) {
        uint8_t buf[512];
        ssize_t n = read(fd, buf, sizeof(buf));
        if (n <= 0)
            break;
        pthread_mutex_lock(&g_lock);
        if (g_nmea_cap < 0) {
            char path[192];
            snprintf(path, sizeof(path), "%s/nmea.txt", g_dir);
            g_nmea_cap = real_open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        }
        if (g_nmea_cap >= 0)
            (void)!real_write(g_nmea_cap, buf, (size_t)n);
        pthread_mutex_unlock(&g_lock);
    }
    return NULL;
}

/* ---- interposition --------------------------------------------------- */

static int open_device(const char *path)
{
    int sv[2];
    pthread_t th;
    struct replay_arg *arg;
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0)
        return -1;
    arg = malloc(sizeof(*arg));
    if (!arg) {
        close(sv[0]);
        close(sv[1]);
        return -1;
    }
    arg->fd = sv[1];
    int kind = 1;
    void *(*fn)(void *) = replay_thread;
    if (strcmp(path, g_nmea) == 0) {
        kind = 2;
        fn = nmea_thread;
    }
    shim_log("open %s\n", kind == 1 ? "chip" : "nmea");
    if (pthread_create(&th, NULL, fn, arg) != 0) {
        free(arg);
        close(sv[0]);
        close(sv[1]);
        return -1;
    }
    pthread_detach(th);
    return take_slot(sv[0], kind, path);
}

/* sysfs knobs: a real file under the test directory, opened read-write. */
static int open_sysfs(const char *path)
{
    char local[192];
    const char *base = strrchr(path, '/');
    snprintf(local, sizeof(local), "%s/sysfs%s", g_dir, base ? base : "/node");
    int fd = real_open(local, O_RDWR | O_CREAT, 0644);
    if (fd >= 0)
        take_slot(fd, 3, path);
    return fd;
}

static int maybe_fake(const char *path, int flags)
{
    if (strcmp(path, g_chip) == 0)
        return open_device(path);
    if (strcmp(path, g_nmea) == 0)
        return open_device(path);
    if (strncmp(path, SHIM_SYSFS_PREFIX, strlen(SHIM_SYSFS_PREFIX)) == 0) {
        (void)flags;
        return open_sysfs(path);
    }
    return -2;
}

int open(const char *path, int flags, ...)
{
    shim_init();
    mode_t mode = 0;
    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    int fd = maybe_fake(path, flags);
    if (fd != -2)
        return fd;
    if (flags & O_CREAT)
        return real_open(path, flags, mode);
    return real_open(path, flags);
}

int openat(int dirfd, const char *path, int flags, ...)
{
    shim_init();
    mode_t mode = 0;
    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    int fd = maybe_fake(path, flags);
    if (fd != -2)
        return fd;
    if (flags & O_CREAT)
        return real_openat(dirfd, path, flags, mode);
    return real_openat(dirfd, path, flags);
}

/* The three numeric commands the daemon reads, with the answers the recorder
 * captured from this kernel: 3, 0 and 1 as the syscall return value (see
 * GPS_unlocked_ioctl stp_chrdev_gps.c:315-334, which returns them directly and
 * not through copy_to_user).  Every other command takes the driver's default
 * branch: -EFAULT (stp_chrdev_gps.c:337). */
int ioctl(int fd, int request, ...)
{
    shim_init();
    if (fd >= 0 && fd < SHIM_MAX_FDS && g_fds[fd].used && g_fds[fd].kind == 1) {
        int rc;
        switch (request) {
        case 11: /* COMBO_IOC_CO_CLOCK_FLAG */
            rc = 3;
            break;
        case 10: /* COMBO_IOC_RTC_FLAG */
            rc = 0;
            break;
        case 9: /* COMBO_IOC_D1_EFUSE_GET */
            rc = 1;
            break;
        default:
            logf_ioctl(request);
            errno = EFAULT;
            return -1;
        }
        logf_ioctl(request);
        return rc;
    }
    va_list ap;
    va_start(ap, request);
    void *arg = va_arg(ap, void *);
    va_end(ap);
    return real_ioctl(fd, request, arg);
}

ssize_t write(int fd, const void *buf, size_t n)
{
    shim_init();
    if (fd >= 0 && fd < SHIM_MAX_FDS && g_fds[fd].used) {
        if (g_fds[fd].kind == 3) {
            const unsigned char *p = buf;
            shim_log("sysfs write %s %c\n", g_fds[fd].name,
                     n ? (char)p[0] : '?');
        }
    }
    return real_write(fd, buf, n);
}

int close(int fd)
{
    shim_init();
    if (fd >= 0 && fd < SHIM_MAX_FDS && g_fds[fd].used)
        g_fds[fd].used = 0;
    return real_close(fd);
}
