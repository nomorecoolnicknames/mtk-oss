// SPDX-License-Identifier: Apache-2.0
/*
 * fakewcn -- LD_PRELOAD shim that stands in for the MediaTek connectivity
 * device nodes, the sysfs/procfs entries they export, the module syscalls and
 * the Android property store, so that the stock binaries and the replacements
 * can be run side by side on a build host and compared.
 *
 * Everything that crosses the shim boundary is appended to $FWCN_LOG in a
 * canonical text form so that two runs can be diffed with diff(1).
 *
 * Scenario file ($FWCN_SCEN, one directive per line, '#' starts a comment):
 *
 *   prop   <name> <value>          initial value of a property
 *   open   <path> ok|eacces|enoent|eperm|eintr
 *                                  reply for open() on that path; a path with
 *                                  such a rule is never emulated, so "eacces"
 *                                  really fails
 *   ioctl  <path> <request> <ret>  reply for an ioctl on that path (hex or dec)
 *   ioctldata <path> <request> <hex bytes>
 *                                  extra: bytes the kernel would copy back to
 *                                  the caller for this request
 *   read   <path> <hex bytes>      bytes a read() on that path returns
 *   write  <path> accept|eio
 *   ioctlarg <path> <request> <arg> <ret>
 *                                  reply for one argument value only
 *   ioctlseq <path> <request> <ret> [<ret>...]
 *                                  reply for the 1st, 2nd, ... call; the last
 *                                  one repeats
 *   patchsearch <path> <request>   model of the power-on: the ioctl (argument 1)
 *                                  queues "srh_patch" for read(), waits for the
 *                                  launcher to write the answer and fails unless
 *                                  it is "ok" (wmt_ctrl.c:375, wmt_dev.c:1784).
 *                                  The answer is ordered by the requests, not
 *                                  by elapsed time, so CPU load cannot turn a
 *                                  successful power-on into a retry.
 *   poll   <path> ready|timeout
 *   nopoll                         never report the fd as readable
 *
 * A numeric value may be written @NAME@ for a platform constant (currently
 * @SOC_CHIP_ID@, the platform header's CONNECTIVITY_WMT_SOC_CHIP_ID), so one
 * scenario file means the same thing on every platform.
 *
 * An ioctl on an opened fake path that has no scenario line replies what that
 * node's kernel handler replies to a request it does not know: -EINVAL on
 * /dev/stpwmt, -EFAULT on /dev/stpbt and /dev/stpgps, 0 on /dev/wmtdetect.
 *
 * Build: armcc --so fakewcn.c -o fakewcn.so
 */

#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include <connectivity.h>

#define MAX_FAKE 64
#define MAX_PROP 64
#define MAX_PATH 256

struct fake_fd {
    int used;
    int closed; /* the program closed it; the entry stays until exit */
    int fd;     /* the fd we handed out */
    int peer;   /* the other end of the socketpair, kept open */
    char path[MAX_PATH];
};

struct open_rule {
    char path[MAX_PATH];
    int err; /* 0 = allow, else the errno open() must fail with */
};

struct ioctl_rule {
    char path[MAX_PATH];
    unsigned long req;
    long ret;
    int have_data;
    unsigned char data[512];
    size_t datalen;
};

struct read_rule {
    char path[MAX_PATH];
    unsigned char data[4096];
    size_t len;
};

static struct fake_fd g_fake[MAX_FAKE];
static struct open_rule g_open[32];
static int g_nopen;

/* One lock for the emulated tables and the trace.  Recursive because a
 * critical section may log, and logging is a critical section of its own.
 * Initialised statically: hooks can run before the constructor. */
static pthread_mutex_t g_lock = PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP;
static struct ioctl_rule g_ioctl[128];
static int g_nioctl;
static struct read_rule g_read[32];
static int g_nread;
struct argrule {
    char path[MAX_PATH];
    unsigned long req, arg;
    long ret;
};
/* Successive answers for the same request: the driver's state changes between
 * the first question and the second, which is how "an error followed by a
 * success" is modelled.  The last answer repeats. */
#define MAX_SEQ 8
struct ioseq {
    char path[MAX_PATH];
    unsigned long req;
    long ret[MAX_SEQ];
    int n;
    int next;
};
static struct ioseq g_seq[MAX_SEQ];
static int g_nseq;
static struct argrule g_argrule[32];
static int g_nargrule;
static char g_ps_path[MAX_PATH];
static unsigned long g_ps_req;
/* The patch search waits for the launcher's answer, not for a wall-clock
 * timeout: under load the driver's two second bound can expire before the
 * launcher gets CPU, which would make the stock side retry and change the
 * trace.  The state is protected by its own mutex/condition variable. */
static pthread_mutex_t g_ps_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_ps_cond = PTHREAD_COND_INITIALIZER;
static int g_cmd_pending, g_cmd_answer; /* answer: 0 none, 1 ok, 2 bad */
static int g_poll_ready = -1;           /* -1: unknown -> follow scenario, 1: always, 0: never */
static char g_props[MAX_PROP][2][MAX_PATH];
static int g_nprops;

static int (*real_open)(const char*, int, ...);
static int (*real_openat)(int, const char*, int, ...);
static int (*real_close)(int);
static ssize_t (*real_read)(int, void*, size_t);
static ssize_t (*real_write)(int, const void*, size_t);
static int (*real_ioctl)(int, unsigned long, ...);
static int (*real_unlink)(const char*);
static int (*real_chown)(const char*, uid_t, gid_t);
static int (*real_poll)(struct pollfd*, nfds_t, int);
static int (*real_init_module)(const void*, unsigned long, const char*);
static int (*real_delete_module)(const char*, unsigned int);

static int g_logfd = -1;
static long g_loglines;

/* A program whose reader thread spins on a readable fd can log millions of lines.
 * Cap the trace at a fixed number so the committed log stays reviewable; the
 * cap is hit (if ever) by both sides of a differential run. */
#define MAX_LOG_LINES 20000

/* Readable address ranges of this process, so that a garbage third ioctl
 * argument (the stock binaries pass uninitialised registers) is never
 * dereferenced.  Parsed from /proc/self/maps with raw syscalls at load time. */
#define MAX_RANGES 1024
static unsigned long g_rlo[MAX_RANGES], g_rhi[MAX_RANGES];
static int g_nranges;

static void load_ranges(void) {
    /* Read the whole file: a single 8 KiB read used to truncate the longer
     * AArch64 map lines before the range a pointer argument lives in, which
     * made the ioctl logger print raw addresses instead of ptr=... */
    static char buf[65536];
    long n, total = 0;
    int fd = syscall(__NR_openat, AT_FDCWD, "/proc/self/maps", O_RDONLY, 0);
    if (fd < 0) return;
    while (total < (long)sizeof(buf) - 1) {
        n = syscall(__NR_read, fd, buf + total, sizeof(buf) - 1 - total);
        if (n <= 0) break;
        total += n;
    }
    syscall(__NR_close, fd);
    if (total <= 0) return;
    buf[total] = 0;
    {
        char* p = buf;
        while (*p && g_nranges < MAX_RANGES) {
            char* nl = strchr(p, '\n');
            unsigned long lo, hi;
            if (nl) *nl = 0;
            if (sscanf(p, "%lx-%lx %*s", &lo, &hi) == 2) {
                /* field 2 is "rwxp"; only keep ranges with r */
                char* sp = strchr(p, ' ');
                if (sp && sp[1] == 'r') {
                    g_rlo[g_nranges] = lo;
                    g_rhi[g_nranges] = hi;
                    g_nranges++;
                }
            }
            if (!nl) break;
            p = nl + 1;
        }
    }
}

static int addr_is_readable(unsigned long a, unsigned long len) {
    int i;
    for (i = 0; i < g_nranges; i++)
        if (a >= g_rlo[i] && a + len <= g_rhi[i]) return 1;
    return 0;
}

static void log_line(const char* fmt, ...) {
    char buf[4096];
    int n;
    va_list ap;

    /* Two threads of the program under test log, so the counter and the write
     * have to be one step: an unsynchronised counter loses lines and makes a
     * trace unreproducible. */
    pthread_mutex_lock(&g_lock);
    if (g_logfd < 0) {
        pthread_mutex_unlock(&g_lock);
        return;
    }
    if (++g_loglines > MAX_LOG_LINES) {
        if (g_loglines == MAX_LOG_LINES + 1)
            syscall(__NR_write, g_logfd, "... trace truncated ...\n", 24);
        pthread_mutex_unlock(&g_lock);
        return;
    }
    {
        /* FWCN_THREADS=1: mark what other threads than the first one did, so
         * that each thread can be compared on its own - the order between two
         * threads is up to the scheduler. */
        int t = getenv("FWCN_THREADS") != NULL && gettid() != getpid();
        if (t) memcpy(buf, "[t] ", 4);
        va_start(ap, fmt);
        n = vsnprintf(buf + 4 * t, sizeof(buf) - 8, fmt, ap);
        va_end(ap);
        if (n < 0) n = 0;
        n += 4 * t;
    }
    if (n > (int)sizeof(buf) - 2) n = sizeof(buf) - 2;
    buf[n++] = '\n';
    syscall(__NR_write, g_logfd, buf, n);
    pthread_mutex_unlock(&g_lock);
}

static void hexdump_to(char* out, size_t outlen, const unsigned char* d, size_t n) {
    size_t i, o = 0;
    for (i = 0; i < n && o + 3 < outlen; i++) o += snprintf(out + o, outlen - o, "%02x", d[i]);
    out[o < outlen ? o : outlen - 1] = 0;
}

static int parse_hex(const char* s, unsigned char* out, size_t max) {
    size_t n = 0;
    if (!strcmp(s, "-")) return 0;
    while (*s && n < max) {
        unsigned v;
        if (sscanf(s, "%2x", &v) != 1) break;
        out[n++] = (unsigned char)v;
        s += 2;
    }
    return (int)n;
}

/* Scenario values that are platform constants, written @NAME@ in the scenario
 * files: the emulated kernel answers them from the platform header, the same
 * header the replacement is built against, so one scenario means the same
 * thing on every platform.  The ioctl request numbers matter here beyond
 * readability: _IOW/_IOR encode the argument size, so a request whose
 * argument is a pointer has a different number in a 64-bit process than in a
 * 32-bit one, and the scenario must follow the process bitness.  Anything
 * else parses as a number. */
static const struct {
    const char* name;
    unsigned long value;
} scen_constants[] = {
    { "@SOC_CHIP_ID@", CONNECTIVITY_WMT_SOC_CHIP_ID },
    { "@COMBO_IOCTL_GET_SOC_CHIP_ID@", COMBO_IOCTL_GET_SOC_CHIP_ID },
    { "@COMBO_IOCTL_DO_MODULE_INIT@", COMBO_IOCTL_DO_MODULE_INIT },
    { "@COMBO_IOCTL_MODULE_CLEANUP@", COMBO_IOCTL_MODULE_CLEANUP },
    { "@COMBO_IOCTL_EXT_CHIP_PWR_ON@", COMBO_IOCTL_EXT_CHIP_PWR_ON },
    { "@COMBO_IOCTL_EXT_CHIP_PWR_OFF@", COMBO_IOCTL_EXT_CHIP_PWR_OFF },
    { "@WMT_IOCTL_SET_PATCH_NAME@", WMT_IOCTL_SET_PATCH_NAME },
    { "@WMT_IOCTL_SET_STP_MODE@", WMT_IOCTL_SET_STP_MODE },
    { "@WMT_IOCTL_LPBK_POWER_CTRL@", WMT_IOCTL_LPBK_POWER_CTRL },
    { "@WMT_IOCTL_GET_CHIP_INFO@", WMT_IOCTL_GET_CHIP_INFO },
    { "@WMT_IOCTL_SET_LAUNCHER_KILL@", WMT_IOCTL_SET_LAUNCHER_KILL },
    { "@WMT_IOCTL_SET_PATCH_NUM@", WMT_IOCTL_SET_PATCH_NUM },
    { "@WMT_IOCTL_SET_PATCH_INFO@", WMT_IOCTL_SET_PATCH_INFO },
    { "@WMT_IOCTL_WMT_COREDUMP_CTRL@", WMT_IOCTL_WMT_COREDUMP_CTRL },
    { "@WMT_IOCTL_WMT_QUERY_CHIPID@", WMT_IOCTL_WMT_QUERY_CHIPID },
    { "@WMT_IOCTL_GET_APO_FLAG@", WMT_IOCTL_GET_APO_FLAG },
};

static long scen_value(const char* tok) {
    size_t i;
    for (i = 0; i < sizeof(scen_constants) / sizeof(scen_constants[0]); i++)
        if (!strcmp(tok, scen_constants[i].name)) return (long)scen_constants[i].value;
    return strtol(tok, NULL, 0);
}

/* The same, for a property value, which is a string: the SOC chip id is
 * written the way the stock scenarios always wrote it. */
static void scen_prop_value(char* out, size_t outlen, const char* tok) {
    if (!strcmp(tok, "@SOC_CHIP_ID@")) {
        snprintf(out, outlen, "0x%04x", (unsigned)CONNECTIVITY_WMT_SOC_CHIP_ID);
        return;
    }
    snprintf(out, outlen, "%s", tok);
}

/* $FWCN_ROOT, when set, stands in for the device root: qemu-user does not
 * translate absolute paths, so /system/etc/firmware/WMT.cfg has to be mapped
 * onto <root>/system/etc/firmware/WMT.cfg by hand. */
static const char* root_path(const char* path, char* out, size_t outlen) {
    static const char* root;
    static int looked;
    if (!looked) {
        root = getenv("FWCN_ROOT");
        looked = 1;
    }
    if (!root || !path || path[0] != '/') return path;
    if (strncmp(path, "/system", 7) && strncmp(path, "/vendor", 7) && strncmp(path, "/data", 5) &&
        strncmp(path, "/etc", 4) && strncmp(path, "/odm", 4))
        return path;
    snprintf(out, outlen, "%s%s", root, path);
    return out;
}

static struct fake_fd* find_fake_fd(int fd) {
    int i;
    for (i = 0; i < MAX_FAKE; i++)
        if (g_fake[i].used && g_fake[i].fd == fd) return &g_fake[i];
    return NULL;
}

/* Returns the errno open() must fail with, or 0 when the path may be opened,
 * and -1 when no rule names the path. */
static int open_rule_errno(const char* path) {
    int i;
    for (i = 0; i < g_nopen; i++)
        if (!strcmp(g_open[i].path, path)) return g_open[i].err ? g_open[i].err : 0;
    return -1;
}

static struct ioctl_rule* find_ioctl(const char* path, unsigned long req) {
    int i;
    for (i = 0; i < g_nioctl; i++)
        if (g_ioctl[i].req == req && !strcmp(g_ioctl[i].path, path)) return &g_ioctl[i];
    return NULL;
}

/* --- libnvram -------------------------------------------------------------
 *
 * The Bluetooth vendor code reads its radio/address record through libnvram
 * (NVM_GetFileDesc on a LID, then a plain read() of the returned fd).  The
 * libnvram needs a mounted /nvdata, so the record comes from the
 * scenario instead, backed by an unlinked temp file: the fd behaves like the
 * real one for read(), write() and lseek(), and writes are logged because an
 * implementation that writes the record is doing something this project has
 * decided never to do.
 *
 *   nvram      <lid> <rec_size> <rec_num> <hex bytes>
 *   nvram_fail <lid>
 */
#define MAX_NVRAM 8
struct nvram_rec {
    int used;
    int lid;
    int fail;
    int rec_size;
    int rec_num;
    size_t len;
    unsigned char data[256];
};

static struct nvram_rec g_nvram[MAX_NVRAM];
static int g_nnvram;
static int g_nvram_fd[MAX_FAKE]; /* fds handed out by NVM_GetFileDesc */

static struct nvram_rec* nvram_find(int lid) {
    int i;
    for (i = 0; i < g_nnvram; i++)
        if (g_nvram[i].used && g_nvram[i].lid == lid) return &g_nvram[i];
    return NULL;
}

static int is_nvram_fd(int fd) {
    int i;
    for (i = 0; i < MAX_FAKE; i++)
        if (g_nvram_fd[i] == fd && fd >= 0) return 1;
    return 0;
}

static void nvram_note_fd(int fd) {
    int i;
    for (i = 0; i < MAX_FAKE; i++)
        if (g_nvram_fd[i] < 0) {
            g_nvram_fd[i] = fd;
            return;
        }
}

static void nvram_forget_fd(int fd) {
    int i;
    for (i = 0; i < MAX_FAKE; i++)
        if (g_nvram_fd[i] == fd) g_nvram_fd[i] = -1;
}

/* The struct the caller sees: libnvram.h:100-104, returned by value. */
struct fake_f_id {
    int iFileDesc;
    int ifile_lid;
    bool bIsRead;
};

/* --- HCI controller on an emulated device node ---------------------------
 *
 * The Bluetooth side is a device node that carries H4 framed
 * HCI (/dev/stpbt through stp_chrdev_bt).  Emulating it as "bytes in, bytes
 * out" was not enough to compare two implementations: the stock library and
 * the replacement must see the same controller, so the controller lives here,
 * once, and is driven by what either of them writes.
 *
 *   hci        <path>                     node is an HCI controller
 *   hci_status <path> <opcode|all> <hex>  status byte of the command complete
 *   hci_silent <path> <opcode|all>        never answer these commands
 *   hci_split  <path> <opcode|all> <n>    hand the answer out n bytes at a time
 *   hci_bdaddr <path> <hex6>              Read_BD_ADDR return parameters
 *
 * A command complete is built as the controller would: event 0x0E, one
 * command, the opcode echoed, the status, then the return parameters (six
 * bytes of address for 0x1009, none for the vendor commands, per
 * SPEC.md section 21).  Everything the program writes and reads
 * is logged, so a differential run compares the wire bytes.
 */
#define MAX_HCI 4
#define HCI_RULE_MAX 8
#define HCI_IN_MAX 1024
#define HCI_OUT_MAX 64
enum { HCI_R_STATUS = 1, HCI_R_SILENT, HCI_R_SPLIT, HCI_R_BDADDR };

struct hci_rule {
    int kind;
    unsigned long opcode; /* 0xffffffff = all */
    int value;
    unsigned char bd[6];
};

struct hci_dev {
    int used;
    char path[MAX_PATH];
    unsigned char in[HCI_IN_MAX];
    size_t inlen;
    unsigned char out[HCI_OUT_MAX];
    size_t outlen;
    int split_next; /* bytes per read for the queued answer */
    int have_bd;
    unsigned char bd[6];
    struct hci_rule rules[HCI_RULE_MAX];
    int nrules;
};

static struct hci_dev g_hci[MAX_HCI];
static int g_nhci;

static struct hci_dev* hci_for_path(const char* path) {
    int i;
    for (i = 0; i < MAX_HCI; i++)
        if (g_hci[i].used && !strcmp(g_hci[i].path, path)) return &g_hci[i];
    return NULL;
}

static struct hci_rule* hci_rule_find(struct hci_dev* d, int kind, unsigned long opcode) {
    struct hci_rule* all = NULL;
    int i;
    for (i = 0; i < d->nrules; i++) {
        if (d->rules[i].kind != kind) continue;
        if (d->rules[i].opcode == opcode) return &d->rules[i];
        if (d->rules[i].opcode == 0xffffffffUL) all = &d->rules[i];
    }
    return all;
}

/* One complete command frame has arrived: answer it. */
static void hci_command(struct hci_dev* d, const unsigned char* pkt, size_t len) {
    unsigned long opcode;
    int status = 0;
    struct hci_rule* r;
    size_t i = 0;

    if (len < 3 || pkt[0] != 0x01) {
        log_line("hci %s: not an HCI command (type 0x%02x), dropped", d->path, len ? pkt[0] : 0);
        return;
    }
    opcode = (unsigned long)(pkt[1] | (pkt[2] << 8));

    r = hci_rule_find(d, HCI_R_SILENT, opcode);
    if (r) {
        log_line("hci %s: opcode 0x%04lx not answered", d->path, opcode);
        return;
    }
    r = hci_rule_find(d, HCI_R_STATUS, opcode);
    if (r) status = r->value;

    /* 04 <evt> <plen> <num_cmds> <op lo> <op hi> <status> [params] */
    d->out[0] = 0x04;
    d->out[1] = 0x0E;
    d->out[3] = 0x01;
    d->out[4] = (unsigned char)(opcode & 0xff);
    d->out[5] = (unsigned char)(opcode >> 8);
    d->out[6] = (unsigned char)status;
    i = 7;
    if (opcode == 0x1009 && status == 0) {
        r = hci_rule_find(d, HCI_R_BDADDR, opcode);
        const unsigned char* bd = r ? r->bd : d->bd;
        if (d->have_bd || r) {
            memcpy(&d->out[i], bd, 6);
            i += 6;
        }
    }
    d->out[2] = (unsigned char)(i - 3);
    d->outlen = i;
    r = hci_rule_find(d, HCI_R_SPLIT, opcode);
    d->split_next = r ? r->value : 0;
    log_line("hci %s: opcode 0x%04lx -> status 0x%02x", d->path, opcode, status);
}

static void hci_feed(struct hci_dev* d, const unsigned char* buf, size_t n) {
    size_t off = 0;

    if (d->inlen + n > sizeof(d->in)) {
        log_line("hci %s: input overrun, dropped", d->path);
        d->inlen = 0;
        return;
    }
    memcpy(&d->in[d->inlen], buf, n);
    d->inlen += n;
    for (;;) {
        size_t plen, total;
        if (d->inlen - off < 4) break;
        if (d->in[off] != 0x01) {
            off++;
            continue;
        }
        plen = d->in[off + 3];
        total = 4 + plen;
        if (d->inlen - off < total) break;
        hci_command(d, &d->in[off], total);
        off += total;
    }
    if (off > 0) {
        memmove(d->in, &d->in[off], d->inlen - off);
        d->inlen -= off;
    }
}

static ssize_t hci_read(struct hci_dev* d, void* buf, size_t n) {
    size_t chunk = d->outlen;

    if (chunk == 0) {
        errno = EAGAIN;
        return -1;
    }
    if (d->split_next > 0 && (size_t)d->split_next < chunk) chunk = (size_t)d->split_next;
    if (chunk > n) chunk = n;
    memcpy(buf, d->out, chunk);
    memmove(d->out, &d->out[chunk], d->outlen - chunk);
    d->outlen -= chunk;
    return (ssize_t)chunk;
}

static void scenario_init(void) {
    static int done;
    char line[1024];
    char buf[16384];
    const char* path;
    int sfd;
    long n, off = 0;

    if (done) return;
    done = 1;

    real_open = dlsym(RTLD_NEXT, "open");
    real_openat = dlsym(RTLD_NEXT, "openat");
    real_close = dlsym(RTLD_NEXT, "close");
    real_read = dlsym(RTLD_NEXT, "read");
    real_write = dlsym(RTLD_NEXT, "write");
    real_ioctl = dlsym(RTLD_NEXT, "ioctl");
    real_unlink = dlsym(RTLD_NEXT, "unlink");
    real_chown = dlsym(RTLD_NEXT, "chown");
    real_poll = dlsym(RTLD_NEXT, "poll");
    real_init_module = dlsym(RTLD_NEXT, "init_module");
    real_delete_module = dlsym(RTLD_NEXT, "delete_module");

    load_ranges();

    path = getenv("FWCN_LOG");
    if (path) g_logfd = syscall(__NR_openat, AT_FDCWD, path, O_WRONLY | O_CREAT | O_TRUNC, 0644);

    path = getenv("FWCN_SCEN");
    if (!path) return;
    sfd = syscall(__NR_openat, AT_FDCWD, path, O_RDONLY, 0);
    if (sfd < 0) return;
    n = syscall(__NR_read, sfd, buf, sizeof(buf) - 1);
    syscall(__NR_close, sfd);
    if (n <= 0) return;
    buf[n] = 0;
    while (off < n) {
        char* nl = strchr(buf + off, '\n');
        char kind[32], a1[MAX_PATH], a2[MAX_PATH], a3[MAX_PATH], a4[MAX_PATH];
        if (!nl) break;
        *nl = 0;
        snprintf(line, sizeof(line), "%s", buf + off);
        off = (nl - buf) + 1;
        a1[0] = a2[0] = a3[0] = a4[0] = 0;
        if (line[0] == '#' || !line[0]) continue;
        if (sscanf(line, "%31s %255s %255s %255s %255s", kind, a1, a2, a3, a4) < 2) continue;
        if (!strcmp(kind, "prop") && g_nprops < MAX_PROP) {
            snprintf(g_props[g_nprops][0], MAX_PATH, "%s", a1);
            scen_prop_value(g_props[g_nprops][1], MAX_PATH, a2);
            g_nprops++;
        } else if (!strcmp(kind, "ioctl") && g_nioctl < 128) {
            struct ioctl_rule* r = &g_ioctl[g_nioctl++];
            snprintf(r->path, MAX_PATH, "%s", a1);
            r->req = scen_value(a2);
            r->ret = a3[0] ? scen_value(a3) : 0;
        } else if (!strcmp(kind, "ioctldata") && g_nioctl < 128) {
            /* ioctldata <path> <req> <hex bytes the kernel copies back> */
            struct ioctl_rule* r = &g_ioctl[g_nioctl++];
            snprintf(r->path, MAX_PATH, "%s", a1);
            r->req = scen_value(a2);
            r->ret = 0;
            r->datalen = parse_hex(a3, r->data, sizeof(r->data));
            r->have_data = 1;
        } else if (!strcmp(kind, "read") && g_nread < 32) {
            struct read_rule* r = &g_read[g_nread++];
            snprintf(r->path, MAX_PATH, "%s", a1);
            r->len = parse_hex(a2, r->data, sizeof(r->data));
        } else if (!strcmp(kind, "open") && g_nopen < 32) {
            struct open_rule* r = &g_open[g_nopen++];
            snprintf(r->path, MAX_PATH, "%s", a1);
            if (!strcmp(a2, "ok"))
                r->err = 0;
            else if (!strcmp(a2, "eacces"))
                r->err = EACCES;
            else if (!strcmp(a2, "enoent"))
                r->err = ENOENT;
            else if (!strcmp(a2, "eperm"))
                r->err = EPERM;
            else if (!strcmp(a2, "eintr"))
                r->err = EINTR;
            else
                r->err = ENOENT;
        } else if (!strcmp(kind, "nvram") && g_nnvram < MAX_NVRAM) {
            struct nvram_rec* r = &g_nvram[g_nnvram++];
            r->used = 1;
            r->lid = atoi(a1);
            r->rec_size = atoi(a2);
            r->rec_num = atoi(a3);
            r->len = (size_t)parse_hex(a4, r->data, sizeof(r->data));
        } else if (!strcmp(kind, "nvram_fail") && g_nnvram < MAX_NVRAM) {
            struct nvram_rec* r = &g_nvram[g_nnvram++];
            r->used = 1;
            r->fail = 1;
            r->lid = atoi(a1);
        } else if (!strcmp(kind, "hci") && g_nhci < MAX_HCI) {
            struct hci_dev* d = &g_hci[g_nhci++];
            d->used = 1;
            snprintf(d->path, MAX_PATH, "%s", a1);
        } else if (!strncmp(kind, "hci_", 4)) {
            struct hci_dev* d = NULL;
            struct hci_rule* r;
            int k;
            for (k = 0; k < g_nhci; k++)
                if (!strcmp(g_hci[k].path, a1)) d = &g_hci[k];
            if (d == NULL || d->nrules >= HCI_RULE_MAX) {
                /* directive for a node that was never declared: ignored */
            } else {
                r = &d->rules[d->nrules++];
                if (!strcmp(kind, "hci_bdaddr")) {
                    r->kind = HCI_R_BDADDR;
                    r->opcode = 0xffffffffUL;
                    parse_hex(a2, r->bd, 6);
                    d->have_bd = 1;
                    memcpy(d->bd, r->bd, 6);
                } else {
                    r->opcode = strcmp(a2, "all") ? strtoul(a2, NULL, 0) : 0xffffffffUL;
                    if (!strcmp(kind, "hci_status")) {
                        r->kind = HCI_R_STATUS;
                        r->value = (int)strtol(a3, NULL, 0);
                    } else if (!strcmp(kind, "hci_silent")) {
                        r->kind = HCI_R_SILENT;
                    } else if (!strcmp(kind, "hci_split")) {
                        r->kind = HCI_R_SPLIT;
                        r->value = atoi(a3);
                    } else {
                        d->nrules--;
                    }
                }
            }
        } else if (!strcmp(kind, "ioctlarg") && g_nargrule < 32) {
            struct argrule* r = &g_argrule[g_nargrule++];
            snprintf(r->path, MAX_PATH, "%s", a1);
            r->req = scen_value(a2);
            r->arg = scen_value(a3);
            r->ret = scen_value(a4);
        } else if (!strcmp(kind, "ioctlseq") && g_nseq < MAX_SEQ) {
            /* ioctlseq <path> <req> <ret> [<ret>...] */
            char* tok;
            char rest[512];
            struct ioseq* q = &g_seq[g_nseq++];
            int n = 0;

            snprintf(q->path, MAX_PATH, "%s", a1);
            q->req = scen_value(a2);
            snprintf(rest, sizeof(rest), "%s", a3);
            for (tok = strtok(rest, ","); tok && n < MAX_SEQ; tok = strtok(NULL, ","))
                q->ret[n++] = scen_value(tok);
            q->n = n;
        } else if (!strcmp(kind, "patchsearch")) {
            snprintf(g_ps_path, MAX_PATH, "%s", a1);
            g_ps_req = scen_value(a2);
        } else if (!strcmp(kind, "poll")) {
            g_poll_ready = strcmp(a1, "ready") == 0;
        } else if (!strcmp(kind, "nopoll")) {
            g_poll_ready = 0;
        }
    }
}

__attribute__((constructor)) static void fakewcn_ctor(void) {
    scenario_init();
}

/* --- property store ------------------------------------------------------ */

int property_get(const char* key, char* value, const char* default_value) {
    int i;
    scenario_init();
    for (i = 0; i < g_nprops; i++) {
        if (!strcmp(g_props[i][0], key)) {
            strcpy(value, g_props[i][1]);
            log_line("prop_get %s -> \"%s\"", key, value);
            return (int)strlen(value);
        }
    }
    if (default_value)
        strcpy(value, default_value);
    else
        value[0] = 0;
    log_line("prop_get %s -> \"%s\" (default)", key, value);
    return (int)strlen(value);
}

int property_set(const char* key, const char* value) {
    int i;
    scenario_init();
    log_line("prop_set %s \"%s\" -> 0", key, value);
    for (i = 0; i < g_nprops; i++) {
        if (!strcmp(g_props[i][0], key)) {
            snprintf(g_props[i][1], MAX_PATH, "%s", value);
            return 0;
        }
    }
    if (g_nprops < MAX_PROP) {
        snprintf(g_props[g_nprops][0], MAX_PATH, "%s", key);
        snprintf(g_props[g_nprops][1], MAX_PATH, "%s", value);
        g_nprops++;
    }
    return 0;
}

__attribute__((weak)) int __system_property_get(const char* key, char* value) {
    return property_get(key, value, NULL);
}

/* --- libnvram entry points ------------------------------------------------ */

/* Three ints, returned by value: on ARM that is the hidden return pointer the
 * ABI returns the struct by value, so the declaration keeps the struct type. */
extern struct fake_f_id NVM_GetFileDesc(int file_lid, int* pRecSize, int* pRecNum, bool IsRead)
        __attribute__((visibility("default")));

struct fake_f_id NVM_GetFileDesc(int file_lid, int* pRecSize, int* pRecNum, bool IsRead) {
    struct fake_f_id ret;
    struct nvram_rec* r;
    char path[] = "/tmp/fake_nvram_XXXXXX";
    int fd;

    scenario_init();
    r = nvram_find(file_lid);
    log_line("nvram open lid=%d isread=%d%s", file_lid, IsRead ? 1 : 0,
             r == NULL ? " (no record)" : (r->fail ? " (rule: fails)" : ""));
    ret.iFileDesc = -1;
    ret.ifile_lid = file_lid;
    ret.bIsRead = IsRead ? true : false;
    if (r == NULL || r->fail) {
        errno = ENOENT;
        return ret;
    }
    if (pRecSize) *pRecSize = r->rec_size;
    if (pRecNum) *pRecNum = r->rec_num;

    /* One unlinked temp file per call, holding the record. */
    fd = mkstemp(path);
    if (fd < 0) {
        errno = EMFILE;
        return ret;
    }
    unlink(path);
    if (r->len > 0 && write(fd, r->data, r->len) != (ssize_t)r->len) {
        real_close(fd);
        return ret;
    }
    lseek(fd, 0, SEEK_SET);
    nvram_note_fd(fd);
    ret.iFileDesc = fd;
    log_line("nvram fd=%d rec_size=%d rec_num=%d", fd, r->rec_size, r->rec_num);
    return ret;
}

extern bool NVM_CloseFileDesc(int fileid) __attribute__((visibility("default")));

bool NVM_CloseFileDesc(int fileid) {
    scenario_init();
    log_line("nvram close fd=%d", fileid);
    nvram_forget_fd(fileid);
    return real_close(fileid) == 0;
}

/* --- device nodes ------------------------------------------------------- */

static int emulate_open(const char* path, int flags) {
    int i, sv[2];
    struct fake_fd* slot = NULL;

    /* explicit "open <path> <error>" rule? */
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv)) {
        errno = EMFILE;
        return -1;
    }
    for (i = 0; i < MAX_FAKE; i++)
        if (!g_fake[i].used) {
            slot = &g_fake[i];
            break;
        }
    if (!slot) {
        real_close(sv[0]);
        real_close(sv[1]);
        errno = EMFILE;
        return -1;
    }
    slot->used = 1;
    slot->fd = sv[0];
    slot->peer = sv[1];
    snprintf(slot->path, MAX_PATH, "%s", path);
    if (flags & O_NONBLOCK) {
        int fl = real_ioctl(sv[0], F_GETFL, 0);
        real_ioctl(sv[0], F_SETFL, fl | O_NONBLOCK);
    }
    (void)real_open;
    return sv[0];
}

int open(const char* path, int flags, ...) {
    va_list ap;
    mode_t mode = 0;
    int i;

    scenario_init();
    if (flags & O_CREAT) {
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }

    /* A scenario that says how the open must fail wins over emulation: a
     * retry loop can only be tested if the node can really be missing. */
    {
        int err = open_rule_errno(path);
        if (err > 0) {
            log_line("open %s 0x%x -> -1 errno=%d", path, flags, err);
            errno = err;
            return -1;
        }
    }

    /* Anything that looks like one of the connectivity nodes, or a path the
     * scenario names, is emulated.  Real files are passed through. */
    for (i = 0; i < g_nioctl; i++) {
        if (!strcmp(g_ioctl[i].path, path)) {
            int fd = emulate_open(path, flags);
            log_line("open %s 0x%x -> %d", path, flags, fd);
            return fd;
        }
    }
    for (i = 0; i < g_nread; i++) {
        if (!strcmp(g_read[i].path, path)) {
            int fd = emulate_open(path, flags);
            log_line("open %s 0x%x -> %d", path, flags, fd);
            return fd;
        }
    }
    for (i = 0; i < MAX_FAKE; i++) {
        if (g_fake[i].used && !strcmp(g_fake[i].path, path)) {
            int fd = emulate_open(path, flags);
            log_line("open %s 0x%x -> %d", path, flags, fd);
            return fd;
        }
    }
    {
        char mapped[MAX_PATH * 2];
        const char* m = root_path(path, mapped, sizeof(mapped));
        int fd = real_open(m, flags, mode);
        if (fd >= 0) {
            if (m != path) log_line("open %s 0x%x -> %d (root-mapped)", path, flags, fd);
            return fd;
        }
        if (m != path) {
            log_line("open %s 0x%x -> -1 errno=%d (root-mapped)", path, flags, errno);
            return -1;
        }
        /* unknown /dev node: emulate it and let the scenario decide */
        if (!strncmp(path, "/dev/", 5) || !strncmp(path, "/proc/", 6) ||
            !strncmp(path, "/sys/", 5)) {
            fd = emulate_open(path, flags);
            log_line("open %s 0x%x -> %d (emulated, real open failed)", path, flags, fd);
            return fd;
        }
        log_line("open %s 0x%x -> -1 errno=%d", path, flags, errno);
        return -1;
    }
}

int openat(int dirfd, const char* path, int flags, ...) {
    va_list ap;
    mode_t mode = 0;
    scenario_init();
    if (flags & O_CREAT) {
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    if (!strncmp(path, "/dev/", 5) || !strncmp(path, "/proc/", 6)) return open(path, flags, mode);
    {
        char mapped[MAX_PATH * 2];
        return real_openat(dirfd, root_path(path, mapped, sizeof(mapped)), flags, mode);
    }
}

/*
 * Closing an emulated device does not tear the emulation down.
 *
 * The entry and both socketpair ends stay alive until exit, so another thread
 * that was already polling the fd never sees a half-closed peer (a window a
 * real process exiting does not expose).  A later operation on the closed fd
 * is logged and fails with EBADF, which is how a real use-after-close looks
 * from the outside and is deterministic.
 */
int close(int fd) {
    struct fake_fd* f;
    scenario_init();
    pthread_mutex_lock(&g_lock);
    f = find_fake_fd(fd);
    if (f) {
        if (f->closed) {
            log_line("close %d (%s) again -> -1 EBADF", fd, f->path);
            pthread_mutex_unlock(&g_lock);
            errno = EBADF;
            return -1;
        }
        f->closed = 1;
        log_line("close %d (%s)", fd, f->path);
        pthread_mutex_unlock(&g_lock);
        return 0;
    }
    pthread_mutex_unlock(&g_lock);
    return real_close(fd);
}

ssize_t read(int fd, void* buf, size_t n) {
    struct fake_fd* f;
    int i;
    scenario_init();
    f = find_fake_fd(fd);
    if (f && f->closed) {
        log_line("read %s %zu after close -> -1 EBADF", f->path, n);
        errno = EBADF;
        return -1;
    }
    if (f) {
        {
            struct hci_dev* d = hci_for_path(f->path);
            if (d != NULL) {
                ssize_t got;
                pthread_mutex_lock(&g_lock);
                got = hci_read(d, buf, n);
                pthread_mutex_unlock(&g_lock);
                log_line("read %s %zu -> %d%s", f->path, n, (int)got, got < 0 ? " EAGAIN" : "");
                if (got < 0) errno = EAGAIN;
                return got;
            }
        }
        if (g_ps_path[0] && !strcmp(g_ps_path, f->path)) {
            int pending;
            pthread_mutex_lock(&g_ps_lock);
            pending = g_cmd_pending;
            if (pending) g_cmd_pending = 0;
            pthread_mutex_unlock(&g_ps_lock);
            if (pending) {
                memcpy(buf, "srh_patch", 9);
                log_line("read %s %zu -> srh_patch", f->path, n);
                return 9;
            }
        }
        for (i = 0; i < g_nread; i++) {
            if (!strcmp(g_read[i].path, f->path)) {
                size_t k = g_read[i].len < n ? g_read[i].len : n;
                memcpy(buf, g_read[i].data, k);
                {
                    char hex[2 * 4096 + 8];
                    hexdump_to(hex, sizeof(hex), (const unsigned char*)buf, k);
                    log_line("read %s %zu -> %zu %s", f->path, n, k, hex);
                }
                return (ssize_t)k;
            }
        }
        log_line("read %s %zu -> -1 EAGAIN", f->path, n);
        errno = EAGAIN;
        return -1;
    }
    return real_read(fd, buf, n);
}

ssize_t write(int fd, const void* buf, size_t n) {
    struct fake_fd* f;
    int i;
    char hex[2 * 4096 + 8];
    scenario_init();
    f = find_fake_fd(fd);
    if (f && f->closed) {
        log_line("write %s %zu after close -> -1 EBADF", f->path, n);
        errno = EBADF;
        return -1;
    }
    if (f) {
        {
            struct hci_dev* d = hci_for_path(f->path);
            if (d != NULL) {
                hexdump_to(hex, sizeof(hex), buf, n > 2048 ? 2048 : n);
                log_line("write %s %zu %s", f->path, n, hex);
                pthread_mutex_lock(&g_lock);
                hci_feed(d, (const unsigned char*)buf, n);
                pthread_mutex_unlock(&g_lock);
                return (ssize_t)n;
            }
        }
        for (i = 0; i < g_nread; i++) {
            if (!strcmp(g_read[i].path, f->path)) {
                hexdump_to(hex, sizeof(hex), buf, n > 2048 ? 2048 : n);
                log_line("write %s %zu %s", f->path, n, hex);
                return (ssize_t)n;
            }
        }
        hexdump_to(hex, sizeof(hex), buf, n > 2048 ? 2048 : n);
        log_line("write %s %zu %s -> %zu", f->path, n, hex, n);
        if (g_ps_path[0] && !strcmp(g_ps_path, f->path)) {
            pthread_mutex_lock(&g_ps_lock);
            g_cmd_answer = (n == 2 && !memcmp(buf, "ok", 2)) ? 1 : 2;
            pthread_cond_broadcast(&g_ps_cond);
            pthread_mutex_unlock(&g_ps_lock);
        }
        return (ssize_t)n;
    }
    if (is_nvram_fd(fd)) {
        hexdump_to(hex, sizeof(hex), buf, n > 2048 ? 2048 : n);
        log_line("nvram write fd=%d %zu %s", fd, n, hex);
    }
    return real_write(fd, buf, n);
}

/*
 * A request this node's handler does not know does not answer 0 everywhere:
 * the WMT driver ends its switch with -EINVAL (wmt_dev.c "default: iRet =
 * -EINVAL"), the BT and GPS character devices with -EFAULT (stp_chrdev_bt.c,
 * stp_chrdev_gps.c) and the detect driver with 0 (wmt_detect.c "default:
 * retval = 0").  Defaulting to 0 for all of them would hide a program that
 * issues a request its kernel does not implement.
 */
static long ioctl_unknown_reply(const char* path) {
    if (!strcmp(path, CONNECTIVITY_WMT_DEV)) return -EINVAL;
    if (!strcmp(path, CONNECTIVITY_STP_BT_DEV) || !strcmp(path, CONNECTIVITY_STP_GPS_DEV))
        return -EFAULT;
    return 0;
}

int ioctl(int fd, int __request, ...) {
    va_list ap;
    unsigned long arg = 0;
    struct fake_fd* f;
    struct ioctl_rule* r;
    long reply;

    unsigned long req = (unsigned long)(unsigned int)__request;
    scenario_init();
    va_start(ap, __request);
    arg = va_arg(ap, unsigned long);
    va_end(ap);

    f = find_fake_fd(fd);
    if (!f) return real_ioctl(fd, req, arg);
    if (f->closed) {
        log_line("ioctl %s 0x%lx after close -> -1 EBADF", f->path, req);
        errno = EBADF;
        return -1;
    }

    r = find_ioctl(f->path, req);
    reply = r ? (long)r->ret : ioctl_unknown_reply(f->path);
    {
        int k;
        for (k = 0; k < g_nseq; k++) {
            struct ioseq* q = &g_seq[k];
            if (q->req != req || strcmp(q->path, f->path) || q->n == 0) continue;
            reply = q->ret[q->next < q->n ? q->next : q->n - 1];
            if (q->next < q->n) q->next++;
            break;
        }
    }
    {
        int k;
        for (k = 0; k < g_nargrule; k++)
            if (!strcmp(g_argrule[k].path, f->path) && g_argrule[k].req == req &&
                g_argrule[k].arg == arg) {
                log_line("ioctl %s 0x%lx 0x%lx -> %ld", f->path, req, arg, g_argrule[k].ret);
                return (int)g_argrule[k].ret;
            }
    }
    if (g_ps_path[0] && !strcmp(g_ps_path, f->path) && req == g_ps_req) {
        int ret = 0;
        if (arg == 1) {
            pthread_mutex_lock(&g_ps_lock);
            g_cmd_answer = 0;
            g_cmd_pending = 1;
            while (!g_cmd_answer) pthread_cond_wait(&g_ps_cond, &g_ps_lock);
            g_cmd_pending = 0;
            ret = g_cmd_answer == 1 ? 0 : -1;
            pthread_mutex_unlock(&g_ps_lock);
        }
        log_line("ioctl %s 0x%lx 0x%lx -> %d", f->path, req, arg, ret);
        if (ret) errno = EFAULT;
        return ret;
    }
    if (g_ps_path[0] && req == (unsigned long)WMT_IOCTL_SET_PATCH_INFO) {
        char hex[2 * 264 + 8];
        hexdump_to(hex, sizeof(hex), (const unsigned char*)(uintptr_t)arg, 264);
        log_line("patch_info %s", hex);
    }
    /* Integer arguments print as a number; anything that looks like a user
     * pointer prints as ptr=... so that the harness can mask the address and
     * still compare the pointed-to string.  On AArch64 user pointers live
     * above 4 GiB, so the bound is wider there; the readable-range test is
     * what really decides on both. */
#if defined(__LP64__)
    /* AArch64 user pointers live anywhere below 2^48; the readable-range
     * test below is what really decides. */
    if (arg > 0x1000 && arg < 0x1000000000000UL && addr_is_readable(arg, 97)) {
#else
    if (arg > 0x1000 && arg < 0x80000000UL && addr_is_readable(arg, 97)) {
#endif
        const unsigned char* p = (const unsigned char*)(uintptr_t)arg;
        char printable[97];
        int i, ok = 1;
        for (i = 0; i < 96; i++) {
            unsigned char c = p[i];
            printable[i] = (char)c;
            if (c == 0) break;
            if (c < 32 || c > 126) ok = 0;
        }
        printable[i] = 0;
        if (ok && i > 0 && i < 96)
            log_line("ioctl %s 0x%lx ptr=0x%lx \"%s\" -> %ld", f->path, req, arg, printable, reply);
        else
            log_line("ioctl %s 0x%lx ptr=0x%lx -> %ld", f->path, req, arg, reply);
    } else {
        log_line("ioctl %s 0x%lx 0x%lx -> %ld", f->path, req, arg, reply);
    }
    if (r && r->have_data && arg) memcpy((void*)arg, r->data, r->datalen);
    if (r) return (int)r->ret;
    if (reply < 0 && reply > -4096) errno = (int)-reply;
    return (int)reply;
}

/* Some peers call ioctl64/ioctli through fortify wrappers. */
int __ioctl_chk(int fd, int req, ...) {
    va_list ap;
    unsigned long arg;
    va_start(ap, req);
    arg = va_arg(ap, unsigned long);
    va_end(ap);
    return ioctl(fd, req, arg);
}

int unlink(const char* path) {
    scenario_init();
    log_line("unlink %s -> 0", path);
    return 0;
}

int unlinkat(int dirfd, const char* path, int flags) {
    (void)dirfd;
    (void)flags;
    return unlink(path);
}

int chown(const char* path, uid_t uid, gid_t gid) {
    scenario_init();
    log_line("chown %s %u %u -> 0", path, (unsigned)uid, (unsigned)gid);
    return 0;
}

int chmod(const char* path, mode_t mode) {
    scenario_init();
    log_line("chmod %s 0%o -> 0", path, (unsigned)mode);
    return 0;
}

int init_module(void* module, unsigned long len, const char* args) {
    scenario_init();
    log_line("init_module %lu \"%s\" -> 0", len, args ? args : "");
    (void)module;
    return 0;
}

int delete_module(const char* name, unsigned int flags) {
    (void)flags;
    scenario_init();
    log_line("delete_module %s -> 0", name);
    return 0;
}

/*
 * poll() on an emulated device blocks the way the driver would, instead of
 * returning "no events" at once.  Spinning is not what the WMT driver does,
 * and a spinning reader thread keeps the process busy and races with exit;
 * sleeping keeps the trace independent of run duration.
 *
 * A thread already inside poll() when the main thread closes the device is
 * not something a real process exiting can expose, so it sleeps silently
 * until exit as well.
 */
static int sleep_ms(long ms) {
    struct timespec ts;
    if (ms < 0) ms = 0;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    return syscall(__NR_nanosleep, &ts, NULL) == 0 ? 0 : -1;
}

/* Launcher retry delays (300 ms for a driver answer that is not ready, 1 s
 * between power-on retries, 300 ms reopening the node) are real timers in the
 * stock code (SPEC.md sections 10, 11, 14) but they do not change what it
 * does, only when.  With FWCN_NOSLEEP=1 they complete at once, so the number
 * of retries is decided by the scenario's answers and the harness never has
 * to kill the launcher in the middle of a retry. */
static int fast_sleep(void) {
    const char* v = getenv("FWCN_NOSLEEP");
    return v && v[0] == '1';
}

int nanosleep(const struct timespec* req, struct timespec* rem) {
    if (fast_sleep()) return 0;
    return (int)syscall(__NR_nanosleep, req, rem);
}

int usleep(useconds_t us) {
    struct timespec ts;
    if (fast_sleep()) return 0;
    ts.tv_sec = (time_t)(us / 1000000u);
    ts.tv_nsec = (long)(us % 1000000u) * 1000L;
    return (int)syscall(__NR_nanosleep, &ts, NULL);
}

unsigned int sleep(unsigned int seconds) {
    struct timespec ts;
    if (fast_sleep()) return 0;
    ts.tv_sec = (time_t)seconds;
    ts.tv_nsec = 0;
    return (unsigned int)syscall(__NR_nanosleep, &ts, NULL);
}

static void sleep_forever(void) {
    for (;;) sleep_ms(50);
}

int poll(struct pollfd* fds, nfds_t n, int timeout) {
    int i, any_fake = 0, any_closed = 0;
    long waited = 0;

    scenario_init();
    for (i = 0; i < (int)n; i++) {
        struct fake_fd* f = find_fake_fd(fds[i].fd);
        fds[i].revents = 0;
        if (!f) continue;
        if (f->closed)
            any_closed = 1;
        else
            any_fake = 1;
    }
    if (!any_fake && !any_closed) return real_poll(fds, n, timeout);
    if (any_closed) {
        /* A thread already inside poll() on a closed device: the process is
         * exiting, so sleep until it is gone. */
        sleep_forever();
    }

    /* Real fds may be watched together with emulated ones (a wakeup pipe next
     * to a device node is the usual pattern), so both sets are served. */
    for (;;) {
        struct pollfd real[64];
        int map[64];
        int nreal = 0, ready = 0, k;

        for (i = 0; i < (int)n && nreal < 64; i++) {
            if (find_fake_fd(fds[i].fd)) continue;
            real[nreal] = fds[i];
            real[nreal].revents = 0;
            map[nreal] = i;
            nreal++;
        }
        if (nreal > 0 && real_poll(real, nreal, 0) > 0) {
            for (k = 0; k < nreal; k++) {
                if (real[k].revents) {
                    fds[map[k]].revents = real[k].revents;
                    ready++;
                }
            }
        }
        for (i = 0; i < (int)n; i++) {
            struct fake_fd* f = find_fake_fd(fds[i].fd);
            struct hci_dev* d;
            int is_ready;
            if (!f || f->closed) continue;
            d = hci_for_path(f->path);
            if (d != NULL) {
                /* BT_poll always sets POLLOUT|POLLWRNORM
                 * (stp_chrdev_bt.c:164) and POLLIN|POLLRDNORM while the rx
                 * queue has data (:153-161).  The fake queue is "has an
                 * answer". */
                if (fds[i].events & (POLLOUT | POLLWRNORM))
                    fds[i].revents |= fds[i].events & (POLLOUT | POLLWRNORM);
                is_ready = (d->outlen > 0);
            } else if (g_ps_path[0] && !strcmp(g_ps_path, f->path)) {
                pthread_mutex_lock(&g_ps_lock);
                is_ready = g_cmd_pending;
                pthread_mutex_unlock(&g_ps_lock);
            } else {
                is_ready = (g_poll_ready != 0);
            }
            if (is_ready) {
                fds[i].revents |= fds[i].events & (POLLIN | POLLRDNORM);
            }
            if (fds[i].revents) ready++;
        }
        if (ready > 0) return ready;
        if (timeout == 0) return 0;
        if (timeout > 0 && waited >= (long)timeout) return 0;
        if (sleep_ms(5) < 0) {
            errno = EINTR;
            return -1;
        }
        waited += 5;
    }
}

int access(const char* path, int mode) {
    static int (*real_access)(const char*, int);
    char mapped[MAX_PATH * 2];
    if (!real_access) real_access = dlsym(RTLD_NEXT, "access");
    return real_access(root_path(path, mapped, sizeof(mapped)), mode);
}

/* --- Android logging ----------------------------------------------------
 * The stock binaries log through liblog.  Capturing it turns the run into a
 * readable trace of what they decided; the format keeps priority and tag. */

int __android_log_print(int prio, const char* tag, const char* fmt, ...) {
    char msg[1024];
    char line[1200];
    va_list ap;
    int n;
    scenario_init();
    va_start(ap, fmt);
    n = vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    if (n < 0) n = 0;
    line[0] = 0;
    snprintf(line, sizeof(line), "log[%d] %s: %s", prio, tag ? tag : "?", msg);
    /* strip the trailing newline */
    n = (int)strlen(line);
    while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == ' ')) line[--n] = 0;
    log_line("%s", line);
    return (int)strlen(msg);
}

int __android_log_write(int prio, const char* tag, const char* text) {
    scenario_init();
    log_line("log[%d] %s: %s", prio, tag ? tag : "?", text ? text : "");
    return text ? (int)strlen(text) : 0;
}

int __android_log_vprint(int prio, const char* tag, const char* fmt, va_list ap) {
    char msg[1024];
    scenario_init();
    vsnprintf(msg, sizeof(msg), fmt, ap);
    log_line("log[%d] %s: %s", prio, tag ? tag : "?", msg);
    return (int)strlen(msg);
}

/* gettimeofday/sleep are left alone; the harness bounds the run with timeout. */
