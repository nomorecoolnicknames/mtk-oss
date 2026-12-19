// SPDX-License-Identifier: Apache-2.0
/*
 * ccciworld - LD_PRELOAD world for the CCCI modem monitor daemon.
 *
 * The daemon talks to the kernel through three objects that do not exist on a
 * build machine: the CCCI character devices, the /sys/kernel/ccci files and
 * the Android property service. This shim supplies all three, records every
 * access to them, and ends the run when a scenario runs out of packets.
 *
 *   CCCI_MD_SCENARIO  scenario file (see the scenarios directory)
 *   CCCI_MD_JOURNAL   file the event journal is appended to
 *
 * Journal lines:
 *
 *   open   <path> flags=<o> -> <fd|errno:N>
 *   read   <path> fd=<n> want=<n> -> <n> <hex>
 *   write  <path> fd=<n> <n> <hex>
 *   close  <path> fd=<n> -> 0
 *   ioctl  <path> fd=<n> req=<0x...> in=<hex> -> 0 out=<hex>
 *   pget   <name> -> <ret> "<value>"
 *   pset   <name>="<value>" -> 0
 *   stat   <path> -> <ret> <mode>
 *   access <path> mode=<n> -> <ret>
 *   mkdir  <path> <mode> -> 0
 *   sleep  <ms>                    virtual, no time passes
 *   nvram  <lid> ...
 *   aee    <module> <file>:<line>
 *   end    <why> <code>
 *
 * Device reads are served from the packets queued in the scenario; a read with
 * no packet left ends the run with the scenario's exit code, because a real
 * /dev/ccci_monitor would simply block there and the test has to stop at an
 * observable point.
 *
 * Clocks are virtual: time() and gettimeofday() report a fixed base plus the
 * milliseconds accumulated by sleep()/usleep()/nanosleep(), and those sleeps
 * return immediately. Both binaries therefore see the same world state at the
 * same virtual time, and a run stays short.
 *
 * Nothing here may assume that the environment or the journal already exist:
 * bionic calls __system_property_get() from its own initialisation, before any
 * constructor of a preloaded library could have run, so every entry point
 * calls world_init() and world_init() retries until the environment is there.
 *
 * Real system calls go through syscall(2) rather than dlsym(RTLD_NEXT), both
 * because bionic does not reliably hand out the libc implementation and
 * because this file replaces open/read/write/close itself.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

#ifndef __NR_openat
#define __NR_openat 322
#endif
#ifndef __NR_read
#define __NR_read 3
#define __NR_write 4
#define __NR_close 6
#define __NR_ioctl 54
#define __NR_exit_group 248
#endif

#define MAX_FAKE 48
#define MAX_PROP 96
#define MAX_PKT 128
#define MAX_PROPAT 32
#define MAX_IOR 16
#define HEXBUF 512
#define IOCTL_MAX 64
#define LINEBUF (HEXBUF + 256)

enum fakekind { FK_NONE, FK_FILE, FK_DIR, FK_DEV, FK_LINK };

struct fakefile {
    int fd;
    enum fakekind kind;
    int writable;
    char path[96];
    unsigned char data[512];
    size_t len;
    size_t off;
    int npkt;
    int pkti;
    int fail_left; /* remaining reads that must fail with EIO */
    int fail_seen; /* how many of them already happened */
    int hostfd;
    char host[128];
    struct {
        unsigned char b[64];
        size_t n;
    } pkt[MAX_PKT];
};

struct prop {
    char name[64];
    char value[160];
};

struct propat {
    long tick;
    char name[64];
    char value[160];
};

struct ior {
    int req;
    unsigned char b[IOCTL_MAX];
    size_t n;
};

static struct fakefile files[MAX_FAKE];
static struct prop props[MAX_PROP];
static int nprops;
static struct propat propats[MAX_PROPAT];
static int npropat;
static struct ior iors[MAX_IOR];
static int niors;
static int exit_code;
static long tick;
static long time_base = 1600000000L;
static int journal_fd = -1;
static int journal_tried;
static int world_loaded;
static int next_fake_fd = 500;
static char scen_buf[16384];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

/* ----------------------------------------------------------- utilities */

static void hexify(char* out, const unsigned char* b, size_t n) {
    static const char d[] = "0123456789abcdef";
    size_t i;

    for (i = 0; i < n; i++) {
        out[2 * i] = d[b[i] >> 4];
        out[2 * i + 1] = d[b[i] & 15];
    }
    out[2 * n] = 0;
}

static int hexval(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static size_t parse_hex(unsigned char* out, size_t omax, const char* s) {
    size_t n = 0;
    int hi = -1;

    while (*s) {
        int v;

        if (*s == ' ' || *s == '\t') {
            s++;
            continue;
        }
        v = hexval((unsigned char)*s);
        if (v < 0) break;
        if (hi < 0) {
            hi = v;
        } else {
            if (n < omax) out[n] = (unsigned char)((hi << 4) | v);
            n++;
            hi = -1;
        }
        s++;
    }
    return n > omax ? omax : n;
}

static void unescape(char* dst, size_t dsz, const char* src) {
    size_t o = 0;

    while (*src && o + 1 < dsz) {
        if (src[0] == '\\' && src[1] == 'n') {
            dst[o++] = '\n';
            src += 2;
        } else if (src[0] == '\\' && src[1] == 't') {
            dst[o++] = '\t';
            src += 2;
        } else {
            dst[o++] = *src++;
        }
    }
    dst[o] = 0;
}

static struct prop* find_prop(const char* name) {
    int i;

    for (i = 0; i < nprops; i++)
        if (!strcmp(props[i].name, name)) return &props[i];
    return NULL;
}

static void set_prop(const char* name, const char* value) {
    struct prop* p = find_prop(name);

    if (!p) {
        if (nprops >= MAX_PROP) return;
        p = &props[nprops++];
        snprintf(p->name, sizeof(p->name), "%s", name);
    }
    snprintf(p->value, sizeof(p->value), "%s", value);
}

static struct fakefile* find_fd(int fd) {
    int i;

    for (i = 0; i < MAX_FAKE; i++)
        if (files[i].kind != FK_NONE && files[i].fd == fd) return &files[i];
    return NULL;
}

static struct fakefile* find_dev(const char* path) {
    int i;

    for (i = 0; i < MAX_FAKE; i++)
        if (files[i].kind == FK_DEV && !strcmp(files[i].path, path)) return &files[i];
    return NULL;
}

static struct fakefile* free_slot(void) {
    int i;

    for (i = 0; i < MAX_FAKE; i++)
        if (files[i].kind == FK_NONE) return &files[i];
    return NULL;
}

static void add_entry(enum fakekind kind, const char* path) {
    struct fakefile* ff = free_slot();

    if (!ff) return;
    memset(ff, 0, sizeof(*ff));
    ff->kind = kind;
    ff->fd = -1;
    snprintf(ff->path, sizeof(ff->path), "%s", path);
}

/* ------------------------------------------------------------- journal */

static void jwrite(const char* s, size_t n) {
    if (journal_fd < 0) return;
    syscall(__NR_write, journal_fd, s, n);
}

static void jline(const char* fmt, ...) {
    char buf[LINEBUF];
    int n;
    va_list ap;

    va_start(ap, fmt);
    n = vsnprintf(buf, sizeof(buf) - 2, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n > (int)sizeof(buf) - 2) n = (int)sizeof(buf) - 2;
    buf[n++] = '\n';
    pthread_mutex_lock(&lock);
    jwrite(buf, (size_t)n);
    pthread_mutex_unlock(&lock);
}

/* ------------------------------------------------------- crash diagnosis */

/*
 * With CCCI_MD_SIGLOG=1 the shim takes SIGSEGV/SIGBUS/SIGILL/SIGABRT and
 * records the faulting pc, the fault address and lr in the journal before
 * ending the run with status 1. Without it the blob's own bionic handler runs
 * and the run ends the way bionic ends it (debuggerd dispatch, exit 1), which
 * is what the shipped cases see. The pc is what makes a NULL dereference in a
 * closed binary readable: the instruction, and from it the pointer.
 */
static void siglog_handler(int sig, siginfo_t* si, void* ucarg) {
    char line[160];
    ucontext_t* uc = (ucontext_t*)ucarg;
    unsigned int pc = 0, lr = 0, sp = 0;
    int n;

    if (uc) {
        pc = (unsigned int)uc->uc_mcontext.arm_pc;
        lr = (unsigned int)uc->uc_mcontext.arm_lr;
        sp = (unsigned int)uc->uc_mcontext.arm_sp;
    }
    n = snprintf(line, sizeof(line),
                 "fault sig=%d code=%d addr=%08x pc=%08x lr=%08x sp=%08x "
                 "r0=%08x r1=%08x r2=%08x r3=%08x r4=%08x r7=%08x "
                 "faddr=%08x\n",
                 sig, si ? si->si_code : -1, (unsigned int)(si ? (unsigned long)si->si_addr : 0),
                 pc, lr, sp, uc ? (unsigned int)uc->uc_mcontext.arm_r0 : 0,
                 uc ? (unsigned int)uc->uc_mcontext.arm_r1 : 0,
                 uc ? (unsigned int)uc->uc_mcontext.arm_r2 : 0,
                 uc ? (unsigned int)uc->uc_mcontext.arm_r3 : 0,
                 uc ? (unsigned int)uc->uc_mcontext.arm_r4 : 0,
                 uc ? (unsigned int)uc->uc_mcontext.arm_r7 : 0,
                 uc ? (unsigned int)uc->uc_mcontext.fault_address : 0);
    pthread_mutex_lock(&lock);
    jwrite(line, (size_t)n);
    pthread_mutex_unlock(&lock);
    if (getenv("CCCI_MD_MAPS")) {
        int fd = (int)syscall(__NR_openat, AT_FDCWD, "/proc/self/maps", O_RDONLY, 0);
        static char mb[16384];
        long r = 0;
        char *p, *q;

        if (fd >= 0) {
            while (r < (long)sizeof(mb) - 1) {
                long k = syscall(__NR_read, fd, mb + r, sizeof(mb) - 1 - r);

                if (k <= 0) break;
                r += k;
            }
            syscall(__NR_close, fd);
            mb[r] = 0;
            for (p = mb; p && *p; p = q) {
                q = strchr(p, '\n');
                if (q) *q++ = 0;
                jline("map %s", p);
            }
        }
    }
    if (journal_fd >= 0) syscall(__NR_close, journal_fd);
    syscall(__NR_exit_group, 1);
    for (;;)
        ;
}

static void siglog_arm(void) {
    static int armed;
    struct sigaction sa;

    if (armed) return;
    armed = 1;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = siglog_handler;
    sa.sa_flags = SA_SIGINFO;
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);
    sigaction(SIGILL, &sa, NULL);
}

struct kccci_state {
    unsigned int sim_mode;   /* ccci_cfg_setting.sim_mode */
    unsigned int slot1_mode; /* ccci_cfg_setting.slot1_mode */
    unsigned int slot2_mode; /* ccci_cfg_setting.slot2_mode */
    int sim_mode_valid;      /* file/or-state: has sim_mode ever been set */
    unsigned int sim_type;   /* md->sim_type, 0xEEEEEEEE until MD sends */
    unsigned int md_version; /* md->img_info[IMG_MD].img_info.version */
    unsigned int md_type;    /* md->config.load_type (ccci_core.c:223) */
    unsigned int sbp_code_default; /* md->sbp_code_default, port_char.c:841 */
    int reset_ret;           /* md->ops->reset() result */
    int stop_ret;            /* md->ops->stop() result */
    int start_ret;           /* md->ops->start() result */
};

static int ipc_quiet;

static struct kccci_state kccci = {
        .sim_type = 0xEEEEEEEEu, .md_type = 5, /* CONFIG_MTK_MD1_SUPPORT=5 (modem_lwg) */
};

/* ------------------------------------------------------------- scenario */

static void load_file_raw(const char* path, char* buf, size_t bsz) {
    int fd;
    long n;
    size_t off = 0;

    buf[0] = 0;
    fd = (int)syscall(__NR_openat, AT_FDCWD, path, O_RDONLY, 0);
    if (fd < 0) return;
    while (off < bsz - 1) {
        n = syscall(__NR_read, fd, buf + off, bsz - 1 - off);
        if (n <= 0) break;
        off += (size_t)n;
    }
    buf[off] = 0;
    syscall(__NR_close, fd);
}

static int world_load(void) {
    const char* path = getenv("CCCI_MD_SCENARIO");
    char* p;

    if (!path) return 1;
    load_file_raw(path, scen_buf, sizeof(scen_buf));
    p = scen_buf;
    while (*p) {
        char *line = p, *nl, *a, *b, *c;

        nl = strchr(p, '\n');
        if (nl) {
            *nl = 0;
            p = nl + 1;
        } else {
            p += strlen(p);
        }
        while (*line == ' ' || *line == '\t') line++;
        if (*line == 0 || *line == '#') continue;
        a = line;
        b = strchr(a, ' ');
        if (!b) continue;
        *b++ = 0;
        while (*b == ' ') b++;
        if (!strcmp(a, "file") || !strcmp(a, "wfile")) {
            char content[512];
            struct fakefile* ff = NULL;
            int i;

            c = strchr(b, ' ');
            if (!c) continue;
            *c++ = 0;
            while (*c == ' ') c++;
            {
                size_t cl = strlen(c);

                if (cl >= 2 && c[0] == '"' && c[cl - 1] == '"') {
                    c[cl - 1] = 0;
                    c++;
                }
            }
            unescape(content, sizeof(content), c);
            for (i = 0; i < MAX_FAKE; i++) {
                if (files[i].kind == FK_FILE && !strcmp(files[i].path, b)) {
                    ff = &files[i];
                    break;
                }
            }
            if (!ff) ff = free_slot();
            if (!ff) continue;
            memset(ff, 0, sizeof(*ff));
            ff->kind = FK_FILE;
            ff->fd = -1;
            ff->writable = (a[0] == 'w');
            snprintf(ff->path, sizeof(ff->path), "%s", b);
            ff->len = strlen(content);
            if (ff->len > sizeof(ff->data)) ff->len = sizeof(ff->data);
            memcpy(ff->data, content, ff->len);
        } else if (!strcmp(a, "hexfile")) {
            struct fakefile* ff = free_slot();

            c = strchr(b, ' ');
            if (!ff || !c) continue;
            *c++ = 0;
            while (*c == ' ') c++;
            memset(ff, 0, sizeof(*ff));
            ff->kind = FK_FILE;
            ff->fd = -1;
            snprintf(ff->path, sizeof(ff->path), "%s", b);
            ff->len = parse_hex(ff->data, sizeof(ff->data), c);
        } else if (!strcmp(a, "linkfile")) {
            struct fakefile* ff = free_slot();

            c = strchr(b, ' ');
            if (!ff || !c) continue;
            *c++ = 0;
            while (*c == ' ') c++;
            memset(ff, 0, sizeof(*ff));
            ff->kind = FK_LINK;
            ff->fd = -1;
            ff->hostfd = -1;
            snprintf(ff->path, sizeof(ff->path), "%s", b);
            snprintf(ff->host, sizeof(ff->host), "%s", c);
        } else if (!strcmp(a, "devinfo")) {
            /*
             * /sys/bus/platform/drivers/dev_info/dev_info, the record
             * MediaTek's DRVB checker (libmtk_drvb.so) reads: a u32
             * entry count followed by that many u32 entries. Entry 20
             * is the hardware code, and the checker only accepts the
             * nibble-reversed 0x1230/0x5330/0x7330, i.e. 0x0321,
             * 0x0335 or 0x0337. Entries 3 and 47 must exist too.
             */
            struct fakefile* ff = free_slot();
            unsigned int i, hw = (unsigned int)strtoul(b, NULL, 16);

            if (!ff) continue;
            memset(ff, 0, sizeof(*ff));
            ff->kind = FK_FILE;
            ff->fd = -1;
            snprintf(ff->path, sizeof(ff->path), "/sys/bus/platform/drivers/dev_info/dev_info");
            ff->len = 4 + 48 * 4;
            for (i = 0; i < 48; i++) {
                unsigned int v = (i == 20) ? hw : 0;
                size_t o = 4 + i * 4;

                ff->data[o + 0] = (unsigned char)(v);
                ff->data[o + 1] = (unsigned char)(v >> 8);
                ff->data[o + 2] = (unsigned char)(v >> 16);
                ff->data[o + 3] = (unsigned char)(v >> 24);
            }
            ff->data[0] = 48;
        } else if (!strcmp(a, "dir")) {
            add_entry(FK_DIR, b);
        } else if (!strcmp(a, "dev")) {
            add_entry(FK_DEV, b);
        } else if (!strcmp(a, "prop")) {
            c = strchr(b, '=');
            if (!c) continue;
            *c++ = 0;
            set_prop(b, c);
        } else if (!strcmp(a, "propat")) {
            char *t = b, *n, *v;

            n = strchr(t, ' ');
            if (!n) continue;
            *n++ = 0;
            while (*n == ' ') n++;
            v = strchr(n, '=');
            if (!v) continue;
            *v++ = 0;
            if (npropat < MAX_PROPAT) {
                propats[npropat].tick = atol(t);
                snprintf(propats[npropat].name, sizeof(propats[0].name), "%s", n);
                snprintf(propats[npropat].value, sizeof(propats[0].value), "%s", v);
                npropat++;
            }
        } else if (!strcmp(a, "packet")) {
            struct fakefile* d;
            char* h;

            h = strchr(b, ' ');
            if (!h) continue;
            *h++ = 0;
            d = find_dev(b);
            if (!d) continue;
            while (*h == ' ') h++;
            if (d->npkt < MAX_PKT) {
                d->pkt[d->npkt].n = parse_hex(d->pkt[d->npkt].b, sizeof(d->pkt[0].b), h);
                d->npkt++;
            }
        } else if (!strcmp(a, "ior")) {
            char* h;

            if (niors >= MAX_IOR) continue;
            h = strchr(b, ' ');
            if (!h) continue;
            *h++ = 0;
            while (*h == ' ') h++;
            iors[niors].req = (int)strtoul(b, NULL, 16);
            iors[niors].n = parse_hex(iors[niors].b, IOCTL_MAX, h);
            niors++;
        } else if (!strcmp(a, "readfail")) {
            /*
             * readfail <dev> <n> - the next n reads of that device
             * fail with EIO. n is a bound on the run, not on the
             * daemon: whoever still reads after n attempts has its
             * journal end there.
             */
            struct fakefile* d;
            char* cnt;

            cnt = strchr(b, ' ');
            if (!cnt) continue;
            *cnt++ = 0;
            d = find_dev(b);
            if (d) d->fail_left = atoi(cnt);
        } else if (!strcmp(a, "kset")) {
            /*
             * kset <field> <value> - state of the fake driver that
             * a scenario may choose: sim_type (md->sim_type),
             * md_version (the image version GET_MD_INFO reports),
             * reset_ret/stop_ret/start_ret (what the modem ops
             * answer) and sim_mode (ccci_cfg_setting.sim_mode
             * before the first store). Everything else about the
             * ioctl answers is fixed by the kernel source.
             */
            char* v = strchr(b, ' ');

            if (!v) continue;
            *v++ = 0;
            while (*v == ' ') v++;
            if (!strcmp(b, "sim_type"))
                kccci.sim_type = (unsigned int)strtoul(v, NULL, 0);
            else if (!strcmp(b, "md_version"))
                kccci.md_version = (unsigned int)strtoul(v, NULL, 0);
            else if (!strcmp(b, "md_type"))
                kccci.md_type = (unsigned int)strtoul(v, NULL, 0);
            else if (!strcmp(b, "reset_ret"))
                kccci.reset_ret = atoi(v);
            else if (!strcmp(b, "stop_ret"))
                kccci.stop_ret = atoi(v);
            else if (!strcmp(b, "start_ret"))
                kccci.start_ret = atoi(v);
            else if (!strcmp(b, "sim_mode")) {
                kccci.sim_mode = (unsigned int)strtoul(v, NULL, 0);
                kccci.sim_mode_valid = 1;
            }
        } else if (!strcmp(a, "exit")) {
            exit_code = atoi(b);
        } else if (!strcmp(a, "time")) {
            time_base = atol(b);
        }
    }
    return 0;
}

static void apply_ticks(void) {
    int i, j = 0;

    for (i = 0; i < npropat; i++) {
        if (propats[i].tick <= tick)
            set_prop(propats[i].name, propats[i].value);
        else
            propats[j++] = propats[i];
    }
    npropat = j;
}

static void world_init(void) {
    const char* jp;

    if (journal_fd < 0 && !journal_tried) {
        jp = getenv("CCCI_MD_JOURNAL");
        if (jp != NULL) {
            journal_tried = 1;
            journal_fd = (int)syscall(__NR_openat, AT_FDCWD, jp,
                                      O_WRONLY | O_CREAT | O_TRUNC | O_APPEND, 0644);
        }
    }
    if (!world_loaded && world_load() == 0) world_loaded = 1;
}

static void world_end(const char* why, int code) {
    jline("end %s %d", why, code);
    pthread_mutex_lock(&lock);
    if (journal_fd >= 0) syscall(__NR_close, journal_fd);
    journal_fd = -1;
    pthread_mutex_unlock(&lock);
    syscall(__NR_exit_group, code);
    for (;;)
        ;
}

/* ---------------------------------------------------------------- open */

int open(const char* path, int flags, ...) {
    struct fakefile* ff = NULL;
    int i, fd;

    world_init();
    if (path) {
        for (i = 0; i < MAX_FAKE; i++) {
            if (files[i].kind == FK_NONE || files[i].fd >= 0) continue;
            if (strcmp(files[i].path, path)) continue;
            ff = &files[i];
            break;
        }
    }
    if (!ff && path && (flags & O_CREAT)) {
        /*
         * O_CREAT on a path that is not in the world: a real /data file
         * does not exist on a first boot, and the daemon that opens it
         * with O_CREAT gets an empty file. Round 3 answered ENOENT,
         * which made every "first boot" scenario silently take the
         * "cannot open" branch. Create it if its directory is part of
         * the world, otherwise still fail.
         */
        char dir[96];
        char* slash = strrchr(path, '/');
        int i;

        if (slash && (size_t)(slash - path) < sizeof(dir)) {
            memcpy(dir, path, (size_t)(slash - path));
            dir[slash - path] = 0;
            for (i = 0; i < MAX_FAKE; i++) {
                if (files[i].kind == FK_DIR && !strcmp(files[i].path, dir)) break;
            }
            if (i < MAX_FAKE) {
                add_entry(FK_FILE, path);
                for (i = 0; i < MAX_FAKE; i++)
                    if (files[i].kind == FK_FILE && !strcmp(files[i].path, path)) {
                        ff = &files[i];
                        break;
                    }
                if (ff) {
                    ff->writable = 1;
                    jline("create %s", path);
                }
            }
        }
    }
    if (!ff) {
        jline("open %s flags=%d -> errno:%d", path ? path : "(null)", flags, ENOENT);
        errno = ENOENT;
        return -1;
    }
    if (ff->kind == FK_LINK) {
        ff->hostfd = (int)syscall(__NR_openat, AT_FDCWD, ff->host, O_RDONLY, 0);
        if (ff->hostfd < 0) {
            jline("open %s flags=%d -> errno:%d (host)", ff->path, flags, ENOENT);
            errno = ENOENT;
            return -1;
        }
        syscall(__NR_lseek, ff->hostfd, 0, 0);
    }
    fd = next_fake_fd++;
    ff->fd = fd;
    ff->off = 0;
    ff->pkti = 0;
    jline("open %s flags=%d -> %d", ff->path, flags, fd);
    return fd;
}

int openat(int dirfd, const char* path, int flags, ...) {
    if (dirfd != AT_FDCWD || !path || path[0] != '/')
        return (int)syscall(__NR_openat, dirfd, path, flags);
    return open(path, flags);
}

int open64(const char* path, int flags, ...) {
    return open(path, flags);
}

ssize_t read(int fd, void* buf, size_t n) {
    struct fakefile* ff;
    size_t got;
    char hex[HEXBUF];

    world_init();
    ff = find_fd(fd);
    if (!ff) return (ssize_t)syscall(__NR_read, fd, buf, n);
    if (ff->kind == FK_DIR) {
        errno = EISDIR;
        return -1;
    }
    if (ff->kind == FK_DEV) {
        /*
         * A port that answers nothing but errors: the daemon sees
         * read() == -1 with EIO forever. This is what a monitor fd whose
         * device is gone looks like, and it is what the round-1 loop
         * spun on.
         */
        if (ff->fail_left > 0) {
            ff->fail_left--;
            ff->fail_seen++;
            jline("read %s fd=%d want=%u -> errno:%d", ff->path, fd, (unsigned)n, EIO);
            errno = EIO;
            return -1;
        }
        if (ff->pkti >= ff->npkt) {
            jline("read %s -> scenario-end", ff->path);
            world_end("scenario-exhausted", exit_code);
        }
        got = ff->pkt[ff->pkti].n;
        if (got > n) got = n;
        memcpy(buf, ff->pkt[ff->pkti].b, got);
        hexify(hex, (const unsigned char*)buf, got);
        jline("read %s fd=%d want=%u -> %u %s", ff->path, fd, (unsigned)n, (unsigned)got, hex);
        ff->pkti++;
        return (ssize_t)got;
    }
    if (ff->kind == FK_LINK) {
        long r = syscall(__NR_read, ff->hostfd, buf, n);

        if (r < 0) {
            jline("read %s fd=%d want=%u -> errno", ff->path, fd, (unsigned)n);
            errno = EIO;
            return -1;
        }
        hexify(hex, (const unsigned char*)buf, (size_t)r < 32 ? (size_t)r : 32);
        jline("read %s fd=%d want=%u -> %ld %s", ff->path, fd, (unsigned)n, r, hex);
        return (ssize_t)r;
    }
    got = ff->len > ff->off ? ff->len - ff->off : 0;
    if (got > n) got = n;
    memcpy(buf, ff->data + ff->off, got);
    ff->off += got;
    hexify(hex, (const unsigned char*)buf, got);
    jline("read %s fd=%d want=%u -> %u %s", ff->path, fd, (unsigned)n, (unsigned)got, hex);
    return (ssize_t)got;
}

ssize_t write(int fd, const void* buf, size_t n) {
    struct fakefile* ff;
    char hex[HEXBUF];

    world_init();
    ff = find_fd(fd);
    if (!ff) return (ssize_t)syscall(__NR_write, fd, buf, n);
    hexify(hex, (const unsigned char*)buf, n < 128 ? n : 128);
    jline("write %s fd=%d %u %s", ff->path, fd, (unsigned)n, hex);
    if (ff->kind == FK_DEV) {
        errno = EPERM;
        return -1;
    }
    if (ff->len + n <= sizeof(ff->data)) {
        memcpy(ff->data + ff->len, buf, n);
        ff->len += n;
    }
    return (ssize_t)n;
}

int close(int fd) {
    struct fakefile* ff;

    world_init();
    ff = find_fd(fd);
    if (!ff) return (int)syscall(__NR_close, fd);
    jline("close %s fd=%d -> 0", ff->path, fd);
    ff->fd = -1;
    if (ff->kind == FK_LINK && ff->hostfd >= 0) {
        syscall(__NR_close, ff->hostfd);
        ff->hostfd = -1;
    }
    return 0;
}

/* ------------------------------------------------- the fake CCCI kernel */

/*
 * The daemon talks to drivers/misc/mediatek/eccci/port_char.c through
 * dev_char_ioctl(). Round 3 answered 0 to every request and wrote back only
 * what a scenario had scripted, which is how the stock blob could behave
 * differently on the phone without any test noticing: the kernel's answers are
 * not all zero and one of them is not a success at all. The table below is the
 * kernel's own switch, request by request, with the line that decides it.
 *
 * The state lives here the way ccci_cfg_setting and struct ccci_modem live in
 * the driver, so a second call sees what the first one stored.
 */
/* port_char.c:187-193: the monitor copy of a virtual message. */
static struct fakefile* monitor_dev(void) {
    return find_dev("/dev/ccci_monitor");
}

/*
 * ccci_send_virtual_md_msg(md, CCCI_MONITOR_CH, msg, resv): the kernel hands
 * the daemon one ccci_header on /dev/ccci_monitor. Appended, so it arrives
 * after the packets the scenario already queued, which is the order the
 * driver produces them in.
 */
static void kpush_mon(unsigned int msg, unsigned int resv) {
    struct fakefile* d = monitor_dev();
    unsigned char* b;

    if (!d || d->npkt >= MAX_PKT) return;
    b = d->pkt[d->npkt].b;
    b[0] = 0xff;
    b[1] = 0xff;
    b[2] = 0xff;
    b[3] = 0xff;
    b[4] = (unsigned char)msg;
    b[5] = (unsigned char)(msg >> 8);
    b[6] = (unsigned char)(msg >> 16);
    b[7] = (unsigned char)(msg >> 24);
    b[8] = 0x00;
    b[9] = 0x00;
    b[10] = 0x00;
    b[11] = 0xf0;
    b[12] = (unsigned char)resv;
    b[13] = (unsigned char)(resv >> 8);
    b[14] = (unsigned char)(resv >> 16);
    b[15] = (unsigned char)(resv >> 24);
    d->pkt[d->npkt].n = 16;
    d->npkt++;
    jline("kpush monitor msg=0x%08x resv=%u", msg, resv);
}

/*
 * ccci_store_sim_switch_mode (ccci_support.c:32): stores the mode and, when it
 * changed, pushes CCCI_MD_MSG_CFG_UPDATE(1) to the monitor.
 */
static void kstore_sim_mode(unsigned int mode) {
    if (kccci.sim_mode != mode || !kccci.sim_mode_valid) {
        kccci.sim_mode = mode;
        kccci.sim_mode_valid = 1;
        kpush_mon(0xFAF50011u /* CCCI_MD_MSG_CFG_UPDATE */, 1);
    } else {
        jline("kern same sim mode as last time(0x%x)", mode);
    }
}

static size_t ioctl_arglen(int req) {
    size_t sz = ((unsigned)req >> 16) & 0x3fff;
    int i;

    /*
     * Two requests carry more than their _IOC_SIZE says, because the driver
     * copies a structure: CCCI_IOC_GET_CFG_SETTING declares u32 but copies
     * sizeof(struct ccci_setting) = 12 (port_char.c:832), and
     * CCCI_IOC_SET_MD_IMG_EXIST declares u32 but the daemon hands it an
     * array of MD_LOAD_TYPE, one per image probed. Comparing the bytes is
     * the point, so the fake driver looks at the same widths.
     */
    if ((unsigned)req == 0x40044327) return 12;
    if ((unsigned)req == 0x4004431d) return 4 * 13; /* MAX_IMG_NUM, mt_ccci_common.h:53 */
    if ((unsigned)req == 0x40044326) return 16;     /* unsigned int sim_slot_cfg[4] */

    for (i = 0; i < niors; i++)
        if (iors[i].req == req && iors[i].n) return iors[i].n;
    if (sz == 0 || sz > IOCTL_MAX) sz = 4;
    return sz;
}

/*
 * dev_char_ioctl() of the running kernel, request by request. Requests that the
 * kernel's switch does not list fall to its `default:` and answer -ENOTTY
 * (port_char.c:913). The return value of the C library call is then -1 with
 * errno set, which is what a daemon's `ret != 0` sees.
 */
static int kccci_ioctl(int req, void* arg) {
    switch ((unsigned int)req) {
        case 0x00004300: /* CCCI_IOC_MD_RESET, _IO('C',0) */
            /*
             * port_char.c:568: ret = md->ops->reset(md); on success the
             * driver pushes CCCI_MD_MSG_RESET back to the monitor, so the
             * daemon sees the message it just caused.
             */
            if (kccci.reset_ret == 0) kpush_mon(0xFAF50004u /* CCCI_MD_MSG_RESET */, 0);
            return kccci.reset_ret;
        case 0x00004307: /* CCCI_IOC_SEND_RUN_TIME_DATA, _IO('C',7) */
            /* port_char.c:593: only the monitor port may do this. */
            return 0;
        case 0x80044308: /* CCCI_IOC_GET_MD_INFO, _IOR('C',8,u32) */
            /*
             * port_char.c:602: state = md->img_info[IMG_MD].img_info
             * .version; put_user(state). The image version, not md_state:
             * zero before an image is loaded.
             */
            if (arg) *(unsigned int*)arg = kccci.md_version;
            return 0;
        case 0x00004319: /* CCCI_IOC_RELOAD_MD_TYPE, _IO('C',25) */
            /*
             * port_char.c:709 copies a u32 from the pointer argument and,
             * for a type below modem_ultg (or a non-MD1 slot), calls
             * ccci_reload_md_type(). It returns 0; the new type is what a
             * later CCCI_IOC_GET_MD_TYPE reports (port_char.c:736).
             */
            if (arg) {
                unsigned int type = *(unsigned int*)arg;
                unsigned int usr = type;
                if (usr >= 1 && usr <= 16) kccci.md_type = usr;
            }
            return 0;
        case 0x8004431f: /* CCCI_IOC_GET_MD_TYPE, _IOR('C',31,u32) */
            /* port_char.c:736: put_user(md->config.load_type, arg). */
            if (arg) *(unsigned int*)arg = kccci.md_type;
            return 0;
        case 0x0000430c: /* CCCI_IOC_DO_STOP_MD, _IO('C',12) */
            /* port_char.c:636: ret = md->ops->stop(md, 0) */
            return kccci.stop_ret;
        case 0x0000430d: /* CCCI_IOC_DO_START_MD, _IO('C',13) */
            /* port_char.c:632: ret = md->ops->start(md) */
            return kccci.start_ret;
        case 0x00004315: /* CCCI_IOC_SEND_BATTERY_INFO, _IO('C',21) */
            /* port_char.c:704: sends the battery voltage to the modem. */
            return 0;
        case 0x80044316: /* CCCI_IOC_SIM_SWITCH_TYPE, _IOR('C',22,u32) */
            /*
             * port_char.c:683: put_user(get_sim_switch_type()). On this
             * kernel CONFIG_CUSTOM_KERNEL_SSW="ssw_single_v2"
             * (top-level kernel defconfig), whose
             * get_sim_switch_type() returns SSW_INTERN == 0
             * (ssw/inc/ssw.h:29, ssw/ssw_single_v2/sim_switch.c:29).
             */
            if (arg) *(unsigned int*)arg = 0;
            return 0;
        case 0x40044317: /* CCCI_IOC_STORE_SIM_MODE, _IOW('C',23,u32) */
            /* port_char.c:817 -> ID_STORE_SIM_SWITCH_MODE */
            if (arg) kstore_sim_mode(*(unsigned int*)arg);
            return 0;
        case 0x8004431a: /* CCCI_IOC_GET_SIM_TYPE, _IOR('C',26,u32) */
            /*
             * port_char.c:688: put_user(md->sim_type); the modem has not
             * sent one yet unless it did, and the default is 0xEEEEEEEE
             * (ccci_core.c initialisation).
             */
            if (arg) *(unsigned int*)arg = kccci.sim_type;
            return 0;
        case 0x4004431d: /* CCCI_IOC_SET_MD_IMG_EXIST, _IOW('C',29,u32) */
            /* port_char.c:725: an empty case; the value is not stored. */
            return 0;
        case 0x40044326: /* CCCI_IOC_UPDATE_SIM_SLOT_CFG, _IOW('C',38,u32[4]) */
            /*
             * port_char.c:796: sim_slot_cfg[0] is the "needs update" word,
             * [1..3] land in ccci_cfg_setting and the driver pushes
             * CCCI_MD_MSG_CFG_UPDATE with [0] as the reserved word. This
             * request is what the stock blob's boot-time sim setup ends
             * with, and its answer is not zero: it sends the daemon a
             * message back.
             */
            if (arg) {
                unsigned int* cfg = (unsigned int*)arg;

                kccci.sim_mode = cfg[1];
                kccci.sim_mode_valid = 1;
                kccci.slot1_mode = cfg[2];
                kccci.slot2_mode = cfg[3];
                kpush_mon(0xFAF50011u /* CCCI_MD_MSG_CFG_UPDATE */, cfg[0]);
            }
            return 0;
        case 0x40044327: /* CCCI_IOC_GET_CFG_SETTING, _IOW('C',39,u32) */
            /*
             * port_char.c:832: copy_to_user(arg, ccci_get_common_setting
             * (md), sizeof(struct ccci_setting)). ccci_support.h:7: three
             * ints, sim_mode and the two slot modes. The struct is static,
             * so it reads zero until something stores a mode.
             */
            if (arg) {
                unsigned int* o = (unsigned int*)arg;

                o[0] = kccci.sim_mode;
                o[1] = kccci.slot1_mode;
                o[2] = kccci.slot2_mode;
            }
            return 0;
        case 0x40044329: /* CCCI_IOC_GET_MD_SBP_CFG, _IOW('C',41,u32) */
            /*
             * port_char.c:840-872. The value comes from
             * CONFIG_MTK_MD_SBP_CUSTOM_VALUE through kstrtouint(); this kernel
             * does not set that option, so the source is "" and the parse
             * fails, which leaves md->sbp_code_default at 0 - the value the
             * phone's own stock run logged ("get config sbp code:0!").
             * put_user() of it is what the request returns.
             */
            if (arg) *(unsigned int*)arg = kccci.sbp_code_default;
            return 0;
        case 0x4004432b: /* CCCI_IOC_SEND_SIGNAL_TO_USER, _IOW('C',43,u32) */
            /* port_char.c:891: kill_proc_info(SIGUSR2, ..., pid) */
            return 0;
        case 0x00005004: /* CCCI_IPC_UPDATE_TIME, _IO('P',4) */
            /*
             * port_ipc.c:164. The argument is the value, not a pointer: the
             * time the modem should adopt. With FEATURE_MD_GET_CLIB_TIME
             * (eccci/mt6735/ccci_config.h:46) the driver sends it to the
             * modem itself.
             *
             * Only the first answer is recorded. The daemon loops on
             * WAIT_TIME_UPDATE for ever - on the phone the wait blocks
             * until the modem asks, here it returns at once - so the journal
             * would grow without bound and the compared event list would
             * depend on how long the run lasted. One pair is the contract;
             * the rest of the loop is not observable.
             */
            if (!ipc_quiet) jline("kern ipc update time tz=%u", (unsigned int)(unsigned long)arg);
            ipc_quiet = 1;
            return 0;
        case 0x00005005: /* CCCI_IPC_WAIT_TIME_UPDATE, _IO('P',5) */
            /* port_ipc.c:174 blocks until the modem asks for the time. */
            if (!ipc_quiet) jline("kern ipc wait time update");
            return 0;
        case 0x00005006: /* CCCI_IPC_UPDATE_TIMEZONE, _IO('P',6) */
            /* port_ipc.c:180 keeps the value in current_time_zone. */
            jline("kern ipc timezone tz=%u", (unsigned int)(unsigned long)arg);
            return 0;
        default:
            /*
             * port_char.c:913 default: ret = -ENOTTY. This includes
             * CCCI_IOC_DO_MD_RST (_IO('C',6), 0x4306) and the mdlog
             * boot-data request the stock blob issues (0x4040432f); neither
             * has a case in this kernel. The rejection is journalled so a
             * case can assert that nothing else falls through here: a
             * replacement that leans on a request this kernel does not have
             * would look healthy in a world that answered it.
             */
            jline("kern ioctl not implemented req=0x%08x", (unsigned)req);
            errno = ENOTTY;
            return -1;
    }
}

int ioctl(int fd, int req, ...) {
    struct fakefile* ff;
    void* arg;
    va_list ap;
    size_t alen;
    int dir = ((unsigned)req >> 30) & 3;
    char in[HEXBUF], out[HEXBUF], argbuf[32];
    unsigned char before[IOCTL_MAX];
    int i, ret = 0;

    va_start(ap, req);
    arg = va_arg(ap, void*);
    va_end(ap);
    world_init();
    ff = find_fd(fd);
    if (!ff) return (int)syscall(__NR_ioctl, fd, req, arg);
    in[0] = 0;
    out[0] = 0;
    snprintf(argbuf, sizeof(argbuf), "0x%08x", (unsigned int)(unsigned long)arg);
    if (dir != 0) {
        /*
         * _IOW/_IOR/_IOWR: the third argument is a buffer. A NULL one is
         * legal and common - every output-less request
         * (CCCI_IOC_MD_RESET, CCCI_IOC_DO_STOP_MD, ...) is called that
         * way and the kernel never dereferences it. Round 3's shim read
         * alen bytes through it unconditionally, so the stock daemon
         * took SIGSEGV at address 0 the moment it issued its first such
         * request; that is what its reset path looked like.
         */
        alen = ioctl_arglen(req);
        memset(before, 0, sizeof(before));
        if (arg) memcpy(before, arg, alen);
        /* _IOR alone is output only: its input bytes are uninitialised */
        if (dir != 2) hexify(in, before, alen);
    } else {
        /*
         * _IO: the third argument is a value, not a pointer
         * (CCCI_IPC_UPDATE_TIME carries the time this way, port_ipc.c:164).
         */
        alen = 4;
    }
    /*
     * The time-sync loop asks WAIT_TIME_UPDATE for ever; after the first
     * answer the pair is no longer recorded (see the case below), so the
     * compared event list does not depend on how long the run lasted.
     */
    if (((unsigned)req == 0x00005004 || (unsigned)req == 0x00005005) && ipc_quiet)
        return kccci_ioctl(req, arg);
    if (ff->kind == FK_DEV) ret = kccci_ioctl(req, arg);
    /*
     * A scenario may still pin one answer (directive ior). It is applied on
     * top of the driver model and logged as an override, because a test that
     * needs one is a test where the model is not trusted.
     */
    for (i = 0; i < niors && arg && ret >= 0; i++) {
        if (iors[i].req == req && iors[i].n) {
            memcpy(arg, iors[i].b, iors[i].n > alen ? alen : iors[i].n);
            jline("ior-override req=0x%08x", (unsigned)req);
            break;
        }
    }
    if (ret < 0) {
        if (dir == 0)
            jline("ioctl %s fd=%d req=0x%08x arg=%s -> errno:%d", ff->path, fd, (unsigned)req,
                  argbuf, errno);
        else
            jline("ioctl %s fd=%d req=0x%08x in=%s -> errno:%d", ff->path, fd, (unsigned)req, in,
                  errno);
        return -1;
    }
    if (dir == 0) {
        jline("ioctl %s fd=%d req=0x%08x arg=%s -> %d", ff->path, fd, (unsigned)req, argbuf, ret);
        return ret;
    }
    if (arg)
        hexify(out, (const unsigned char*)arg, alen);
    else
        snprintf(out, sizeof(out), "null");
    jline("ioctl %s fd=%d req=0x%08x in=%s -> %d out=%s", ff->path, fd, (unsigned)req, in, ret,
          out);
    return ret;
}

/* ------------------------------------------------------- files and dirs */

int stat(const char* path, struct stat* st) {
    int i;

    world_init();
    for (i = 0; i < MAX_FAKE; i++) {
        if (files[i].kind == FK_NONE || strcmp(files[i].path, path)) continue;
        memset(st, 0, sizeof(*st));
        if (files[i].kind == FK_DIR) {
            st->st_mode = S_IFDIR | 0775;
        } else if (files[i].kind == FK_LINK) {
            int hf = (int)syscall(__NR_openat, AT_FDCWD, files[i].host, O_RDONLY, 0);
            long sz = 0;

            if (hf >= 0) {
                sz = syscall(__NR_lseek, hf, 0, 2);
                syscall(__NR_close, hf);
            }
            st->st_mode = S_IFREG | 0444;
            st->st_size = (off_t)sz;
        } else {
            st->st_mode = (files[i].kind == FK_DEV ? S_IFCHR : S_IFREG) |
                          (files[i].writable ? 0664 : 0444);
            st->st_size = (off_t)files[i].len;
        }
        jline("stat %s -> 0 %o", path, (unsigned)st->st_mode);
        return 0;
    }
    jline("stat %s -> errno:%d", path, ENOENT);
    errno = ENOENT;
    return -1;
}

int access(const char* path, int mode) {
    int i;

    world_init();
    for (i = 0; i < MAX_FAKE; i++) {
        if (files[i].kind == FK_NONE || strcmp(files[i].path, path)) continue;
        if ((mode & W_OK) && files[i].kind == FK_FILE && !files[i].writable) {
            jline("access %s mode=%d -> errno:%d", path, mode, EACCES);
            errno = EACCES;
            return -1;
        }
        jline("access %s mode=%d -> 0", path, mode);
        return 0;
    }
    jline("access %s mode=%d -> errno:%d", path, mode, ENOENT);
    errno = ENOENT;
    return -1;
}

int mkdir(const char* path, mode_t mode) {
    world_init();
    jline("mkdir %s %o -> 0", path, (unsigned)mode);
    return 0;
}

/* ---------------------------------------------------------- properties */

int property_get(const char* name, char* value, const char* default_value) {
    struct prop* p;
    int n;

    world_init();
    apply_ticks();
    p = find_prop(name);
    if (p) {
        n = snprintf(value, 92, "%s", p->value);
    } else if (default_value) {
        n = snprintf(value, 92, "%s", default_value);
    } else {
        value[0] = 0;
        n = 0;
    }
    jline("pget %s -> %d \"%s\"", name, n, value);
    return n;
}

int __system_property_get(const char* name, char* value) {
    return property_get(name, value, NULL);
}

int property_set(const char* name, const char* value) {
    world_init();
    set_prop(name, value);
    jline("pset %s=\"%s\" -> 0", name, value);
    return 0;
}

int __system_property_set(const char* name, const char* value) {
    return property_set(name, value);
}

int property_get_bool(const char* name, int default_value) {
    char v[96];

    if (property_get(name, v, NULL) <= 0) return default_value;
    return v[0] == '1' || v[0] == 'y' || v[0] == 'Y' || v[0] == 't';
}

/* --------------------------------------------------------------- clock */

static void bump_tick(long ms) {
    tick += ms;
    apply_ticks();
}

unsigned int sleep(unsigned int s) {
    world_init();
    jline("sleep %ld", (long)s * 1000);
    bump_tick((long)s * 1000);
    return 0;
}

int usleep(unsigned int us) {
    world_init();
    jline("sleep %ld", (long)(us / 1000));
    bump_tick((long)(us / 1000));
    return 0;
}

int nanosleep(const struct timespec* req, struct timespec* rem) {
    world_init();
    if (req) {
        long ms = (long)req->tv_sec * 1000 + (long)req->tv_nsec / 1000000;

        jline("sleep %ld", ms);
        bump_tick(ms);
    }
    if (rem) {
        rem->tv_sec = 0;
        rem->tv_nsec = 0;
    }
    return 0;
}

time_t time(time_t* t) {
    long v;

    world_init();
    v = time_base + tick / 1000;
    if (t) *t = (time_t)v;
    return (time_t)v;
}

int gettimeofday(struct timeval* tv, struct timezone* tz) {
    (void)tz;
    world_init();
    if (tv) {
        tv->tv_sec = time_base + tick / 1000;
        tv->tv_usec = (tick % 1000) * 1000;
    }
    return 0;
}

/* --------------------------------------------------- vendor side effects */

int aee_system_exception(const char* mod, const char* file, int line, const char* fmt, ...) {
    world_init();
    jline("aee %s %s:%d", mod ? mod : "-", file ? file : "-", line);
    (void)fmt;
    return 0;
}

/*
 * The log sink. On a phone both daemons hand their diagnostics to liblog, which
 * writes them to /dev/socket/logdw - there is nothing to read back here, and the
 * one message that says *why* the stock blob gives up comes from libmtk_drvb.
 * Taking __android_log_print over at the preload level keeps the text in the
 * journal (compare.py drops the "alog" lines: the two implementations do not log
 * the same sentences, so they are evidence, not a contract).
 */
int __android_log_print(int prio, const char* tag, const char* fmt, ...) {
    char buf[LINEBUF];
    va_list ap;

    world_init();
    if (getenv("CCCI_MD_SIGLOG")) siglog_arm();
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt ? fmt : "", ap);
    va_end(ap);
    jline("alog %d %s %s", prio, tag ? tag : "-", buf);
    return 1;
}

int __android_log_vprint(int prio, const char* tag, const char* fmt, va_list ap) {
    char buf[LINEBUF];

    world_init();
    vsnprintf(buf, sizeof(buf), fmt ? fmt : "", ap);
    jline("alog %d %s %s", prio, tag ? tag : "-", buf);
    return 1;
}

int __android_log_write(int prio, const char* tag, const char* text) {
    world_init();
    jline("alog %d %s %s", prio, tag ? tag : "-", text ? text : "");
    return 1;
}

/*
 * libnvram hands out a descriptor onto a record it has already loaded and the
 * daemon reads or writes that record. Here the record lives in the same fake
 * file pool under an "nvram:" prefixed path so a scenario can script it.
 */
int NVM_GetFileDesc(int* fd, int lid, int* size, int* rec_size, char isread) {
    char path[128];
    struct fakefile* ff = NULL;
    int i, f;

    world_init();
    /*
     * The blob passes (int *fd, int lid, int *size, int *rec_size, char
     * is_read): the LID is an integer, not a string, and the first argument
     * is where the descriptor goes. The round-1 shim declared the second
     * argument as a size pointer and read *size from it, so the stock daemon
     * took SIGSEGV on lid 19 as soon as it got past its devinfo step - the
     * crash hid whatever the daemon does next.
     */
    snprintf(path, sizeof(path), "nvram:%d", lid);
    for (i = 0; i < MAX_FAKE; i++) {
        if (files[i].kind == FK_FILE && !strcmp(files[i].path, path)) {
            ff = &files[i];
            break;
        }
    }
    if (!ff) {
        if (fd) *fd = -1;
        if (size) *size = -1;
        if (rec_size) *rec_size = -1;
        jline("nvram lid=%d read=%d -> absent", lid, isread);
        return -1;
    }
    f = next_fake_fd++;
    ff->fd = f;
    ff->off = 0;
    if (fd) *fd = f;
    if (size) *size = (int)ff->len;
    if (rec_size) *rec_size = (int)ff->len;
    jline("nvram lid=%d fd=%d size=%d read=%d -> %s", lid, f, (int)ff->len, isread, path);
    return 0;
}

int NVM_CloseFileDesc(int fd) {
    struct fakefile* ff = find_fd(fd);

    if (!ff) return -1;
    jline("nvram close %s fd=%d", ff->path, fd);
    ff->fd = -1;
    return 0;
}

/*
 * NVM_GetLIDByName takes the record's *file name*, not a short id: the stock
 * ccci_mdinit asks for "/data/nvram/APCFG/APRDCL/MD_SBP".
 * The LIDs come from peer re-nvram's record table, which was extracted from the
 * stock libcustom_nvram.so: MD_Type is 19, EXT_MD_Type 20, MD_SBP 25.
 */
int NVM_GetLIDByName(char* name) {
    static const struct {
        const char* name;
        int lid;
    } table[] = {
            {"/data/nvram/APCFG/APRDCL/MD_Type", 19},
            {"/data/nvram/APCFG/APRDCL/EXT_MD_Type", 20},
            {"/data/nvram/APCFG/APRDCL/MD_SBP", 25},
    };
    size_t i;

    world_init();
    jline("nvram lid %s", name ? name : "?");
    for (i = 0; name && i < sizeof(table) / sizeof(table[0]); i++)
        if (!strcmp(name, table[i].name)) return table[i].lid;
    return -1;
}
