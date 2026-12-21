// SPDX-License-Identifier: Apache-2.0
/*
 * Emulated kernel side of /dev/Vcodec, ION and M4U/BWC, for the differential
 * tests.  Loaded with LD_PRELOAD next to the stock blobs or the replacements.
 *
 * Four different things live here, and the tests keep them apart:
 *
 * 1. The kernel ABI (AUDIT.md section 1): the ioctl numbers, the argument
 *    structures, the return values, the hardware-lock ownership rules and the
 *    mmap window check are copies of
 *    drivers/misc/mediatek/videocodec/mt6735/videocodec_kernel_driver_D1.c and
 *    are answered as that file does.
 * 2. ION and M4U allocation, which the kernel driver does not implement (it is
 *    done in userspace through libion_mtk and libm4u).  The answers are a
 *    model: the addresses are handed out in a fixed increasing order so that
 *    two runs can be compared, and nothing here claims to match the phone's
 *    ION heap layout.
 * 3. A hardware model (AUDIT.md section 5): the register values the closed
 *    H.264 library polls, the self-clearing status bits, and the bit reader the
 *    closed library expects the hardware to provide.  Nothing here is a kernel
 *    fact; the model exists so the closed library runs to completion and its
 *    register program can be compared with the open one.
 * 4. The register access layer of the closed library (AUDIT.md section 6): its
 *    H264_HAL_Write and H264_HAL_Read functions are replaced by direct accesses
 *    to the mapped windows, so that both libraries' writes land in the same
 *    place and can be dumped and compared.
 *
 * Output (one file per run, compared by tests/run.sh):
 *   EMU_LOG    events: opens, mmaps, ioctls with their argument fields, ION
 *              allocations.
 *   EMU_REG    the non-zero words of every mapped register window, dumped at
 *              the hardware lock, at every WAIT_ISR and at the unlock.
 *   EMU_BUF    a hash of every ION buffer mapped by the process, at every
 *              WAIT_ISR: what the hardware would have read and written.
 *   EMU_TRACE  every register write and read in program order, with the
 *              ioctls and cache operations between them (tests/trace_cmp.py).
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <link.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#include "vcodec_abi.h"

/* The four mmap windows the driver accepts (D1.c:2239-2243). */
#define VENC_BASE 0x17002000UL
#define VENC_REGION 0x1000UL
#define VDEC_BASE 0x16000000UL
#define VDEC_REGION 0x29000UL
#define HW_BASE 0x07fff000UL
#define HW_REGION 0x2000UL
#define INFO_BASE 0x10000000UL
#define INFO_REGION 0x1000UL

/* Offset of each register window, as the drivers map it (SPEC.md 2.4). */
#define WIN_SYS 0x16000000UL
#define WIN_MISC 0x16020000UL
#define WIN_VLD 0x16021000UL
#define WIN_MC 0x16022000UL
#define WIN_AVCVLD 0x16023000UL
#define WIN_AVCMV 0x16024000UL

#define MAX_VFD 8
#define MAX_WIN 24
#define MAX_ION 256

static void *(*real_mmap)(void *, size_t, int, int, int, off_t);
static void *(*real_mmap64)(void *, size_t, int, int, int, off64_t);
static int (*real_munmap)(void *, size_t);
static int (*real_open)(const char *, int, ...);
static int (*real_open64)(const char *, int, ...);
static int (*real_close)(int);
static int (*real_ioctl)(int, int, ...);

static FILE *g_log;
static FILE *g_reg;
static FILE *g_buf;
static FILE *g_trace;

static int g_vfd[MAX_VFD];
static int g_nvfd;

struct win {
    void *va;
    size_t len;
    unsigned long pa;
};
static struct win g_win[MAX_WIN];
static int g_nwin;

/* An ION buffer as the tests see it: the MVA the kernel hands out is also what
 * the closed library calls the physical address. */
struct ion {
    int handle;
    unsigned long len;
    unsigned long mva;
    void *va;
};
static struct ion g_ion[MAX_ION];
static int g_nion;
/* The model's MVA allocator.  Consecutive buffers are a page apart from their
 * own length, so a stale pointer to a freed buffer cannot alias the next
 * allocation; the values are arbitrary and only constant across runs. */
static unsigned long g_next_mva = 0x20000000UL;

/* D1.c:812/:1130/:1213: the hardware lock is held by one instance at a time and
 * the interrupt wait must come from the holder. */
static uint32_t g_lock_owner;
static uint32_t g_dec_emi;
static uint32_t g_enc_emi;

static void logf_(const char *fmt, ...)
{
    va_list ap;
    if (!g_log)
        return;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
}

static void tracef(const char *fmt, ...)
{
    va_list ap;
    if (!g_trace)
        return;
    va_start(ap, fmt);
    vfprintf(g_trace, fmt, ap);
    va_end(ap);
    fputc('\n', g_trace);
}

/* The register address a pointer into a mapped window stands for. */
static unsigned long win_pa(const volatile void *p)
{
    int i;
    for (i = 0; i < g_nwin; i++) {
        const char *b = g_win[i].va;
        if ((const char *)p >= b && (const char *)p < b + g_win[i].len)
            return g_win[i].pa + (unsigned long)((const char *)p - b);
    }
    return 0;
}

static void trace_reg(int rd, const volatile void *p, uint32_t v)
{
    tracef("%c 0x%08lx 0x%08x", rd ? 'R' : 'W', win_pa(p), v);
}

static volatile uint32_t *win_va(unsigned long pa)
{
    int i;
    for (i = 0; i < g_nwin; i++)
        if (pa >= g_win[i].pa && pa < g_win[i].pa + g_win[i].len)
            return (volatile uint32_t *)((char *)g_win[i].va + (pa - g_win[i].pa));
    return NULL;
}

static void paint_picture(void);

/* Set by WAITISR, cleared by LOCKHW: a decoder that has interrupted is no
 * longer active, so VDEC_SYS stops reading as the busy 0x111 (bit 4). */
static int g_dec_idle;

static void init_real(void)
{
    if (real_mmap)
        return;
    real_mmap = dlsym(RTLD_NEXT, "mmap");
    real_mmap64 = dlsym(RTLD_NEXT, "mmap64");
    real_munmap = dlsym(RTLD_NEXT, "munmap");
    real_open = dlsym(RTLD_NEXT, "open");
    real_open64 = dlsym(RTLD_NEXT, "open64");
    real_close = dlsym(RTLD_NEXT, "close");
    real_ioctl = dlsym(RTLD_NEXT, "ioctl");
}

/* The open driver configures the decoder's M4U ports through /proc/m4u itself;
 * the stock one through libm4u, modelled below.  Both end in m4u_log_ports. */
#define M4U_FD 300
#define M4U_T_CONFIG_PORT_ARRAY 0x4004671aUL /* _IOW('g', 26, int) */
#define M4U_PORT_ARRAY_LEN 51

static void m4u_log_ports(const unsigned char *a)
{
    char buf[256];
    size_t n = 0;
    int i;

    buf[0] = 0;
    for (i = 0; i < M4U_PORT_ARRAY_LEN && n + 16 < sizeof(buf); i++)
        if (a[i])
            n += (size_t)snprintf(buf + n, sizeof(buf) - n, " %d=%d", i, a[i]);
    logf_("m4u config_port_array%s", buf);
    tracef("M4U config_port_array%s", buf);
}

static int m4u_ioctl(unsigned long req, unsigned long arg)
{
    if (req == M4U_T_CONFIG_PORT_ARRAY && arg) {
        m4u_log_ports((const unsigned char *)arg);
        return 0;
    }
    logf_("m4u ioctl 0x%08lx UNKNOWN", req);
    errno = ENOTTY;
    return -1;
}

static int is_vfd(int fd)
{
    int i;
    for (i = 0; i < g_nvfd; i++)
        if (g_vfd[i] == fd)
            return 1;
    return 0;
}

int open(const char *path, int flags, ...)
{
    va_list ap;
    mode_t mode = 0;
    int fd;

    init_real();
    if (flags & O_CREAT) {
        va_start(ap, flags);
        mode = va_arg(ap, int);
        va_end(ap);
    }
    if (path && !strcmp(path, "/dev/Vcodec")) {
        fd = g_nvfd < MAX_VFD ? 100 + g_nvfd : -1;
        if (fd < 0) {
            errno = EMFILE;
            return -1;
        }
        g_vfd[g_nvfd++] = fd;
        logf_("open /dev/Vcodec fd=%d flags=%d", fd, flags);
        return fd;
    }
    if (path && !strcmp(path, "/proc/m4u")) {
        logf_("model: open /proc/m4u fd=%d", M4U_FD);
        return M4U_FD;
    }
    if (path && !strncmp(path, "/proc/chip/", 11)) {
        /* Fake the chip-id proc files (mt_chip_common.c: hex2str "%04X"). */
        const char *tag = strrchr(path, '/');
        char env[128];
        const char *content;
        char tmpl[] = "/tmp/ct07emuXXXXXX";
        int cfd;
        tag = tag ? tag + 1 : path;
        snprintf(env, sizeof env, "EMU_%s", tag);
        content = getenv(env);
        if (!content) { errno = ENOENT; return -1; }
        cfd = mkstemp(tmpl);
        if (cfd < 0) return -1;
        unlink(tmpl);
        if (write(cfd, content, strlen(content)) < 0) { close(cfd); return -1; }
        lseek(cfd, 0, SEEK_SET);
        logf_("model: open %s -> fake fd=%d", path, cfd);
        return cfd;
    }
    if (path && !strcmp(path, "/sys/bus/platform/drivers/dev_info/dev_info")) {
        /* The eFuse/dev_info node: a u32 entry count followed by that many
         * u32 entries (ccci shim.c).  Entry 20 is the hardware code, entry 47
         * the function code (__chip_func_code, mt_chip.c). */
        char tmpl[] = "/tmp/ct07emuXXXXXX";
        unsigned char rec[4 + 48 * 4];
        unsigned int i, hw = 0, func = 0;
        const char *e;
        int cfd;
        e = getenv("EMU_DEVINFO_HW");
        if (e) hw = (unsigned int)strtoul(e, NULL, 16);
        e = getenv("EMU_DEVINFO_FUNC");
        if (e) func = (unsigned int)strtoul(e, NULL, 16);
        memset(rec, 0, sizeof rec);
        rec[0] = 48;
        for (i = 0; i < 48; i++) {
            unsigned int v = (i == 20) ? hw : (i == 47) ? func : 0;
            size_t o = 4 + i * 4;
            rec[o + 0] = (unsigned char)v;
            rec[o + 1] = (unsigned char)(v >> 8);
            rec[o + 2] = (unsigned char)(v >> 16);
            rec[o + 3] = (unsigned char)(v >> 24);
        }
        cfd = mkstemp(tmpl);
        if (cfd < 0) return -1;
        unlink(tmpl);
        if (write(cfd, rec, sizeof rec) < 0) { close(cfd); return -1; }
        lseek(cfd, 0, SEEK_SET);
        logf_("model: open dev_info -> fake fd=%d hw=0x%x func=0x%x", cfd, hw, func);
        return cfd;
    }
    if (path && !strcmp(path, "/dev/ion")) {
        logf_("open /dev/ion");
        errno = ENOENT; /* the tests use mt_ion_open, like the blobs */
        return -1;
    }
    if (path && (!strcmp(path, "/dev/devmap") || !strcmp(path, "/dev/swvcodec"))) {
        /* The H.264 path does not use them and they are absent on this
         * phone (SPEC.md 3.6). */
        logf_("open %s absent", path);
        errno = ENOENT;
        return -1;
    }
    fd = real_open(path, flags, mode);
    return fd;
}

int open64(const char *path, int flags, ...)
{
    va_list ap;
    mode_t mode = 0;

    init_real();
    if (flags & O_CREAT) {
        va_start(ap, flags);
        mode = va_arg(ap, int);
        va_end(ap);
    }
    return open(path, flags, mode);
}

int close(int fd)
{
    int i;
    init_real();
    if (fd == M4U_FD)
        return 0;
    for (i = 0; i < g_nvfd; i++) {
        if (g_vfd[i] == fd) {
            logf_("close /dev/Vcodec fd=%d", fd);
            g_vfd[i] = g_vfd[--g_nvfd];
            /* D1.c:2116-2210: the last close clears the hardware owner. */
            g_lock_owner = 0;
            return 0;
        }
    }
    return real_close(fd);
}

/* D1.c:2234-2258: the window check, `||` quirk included. */
static int window_ok(size_t len, unsigned long pa)
{
    if ((len > VENC_REGION) || (pa < VENC_BASE) || (pa > VENC_BASE + VENC_REGION)) {
        if ((len > VDEC_REGION) || (pa < VDEC_BASE) || (pa > VDEC_BASE + VDEC_REGION)) {
            if ((len > HW_REGION) || (pa < HW_BASE) || (pa > HW_BASE + HW_REGION)) {
                if ((len > INFO_REGION) || (pa < INFO_BASE) || (pa > INFO_BASE + INFO_REGION))
                    return 0;
            }
        }
    }
    return 1;
}

static void *map_window(size_t len, unsigned long pa)
{
    void *va;

    if (!window_ok(len, pa)) {
        logf_("mmap pa=0x%08lx len=0x%zx FAIL EAGAIN", pa, len);
        errno = EAGAIN;
        return MAP_FAILED;
    }
    va = real_mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (va == MAP_FAILED)
        return MAP_FAILED;
    if (g_nwin < MAX_WIN) {
        g_win[g_nwin].va = va;
        g_win[g_nwin].len = len;
        g_win[g_nwin].pa = pa;
        g_nwin++;
    }
    /*
     * The hardware model (AUDIT.md section 5).  The decoder's registers are
     * memory here and nothing runs it, so the status words the drivers expect
     * to see are seeded when the window is mapped:
     *   VDEC_SYS+0    0x111, the fetch-ok pattern the reset waits for
     *   VDEC_MISC+0x104 0x11, the decoder idle status the post-ISR path polls
     *   VDEC_VLD+0xe8  bit 0, the "barrel shifter done" flag
     */
    if (pa == WIN_SYS && len >= 4)
        *(uint32_t *)va = 0x111;
    if (pa == WIN_MISC && len >= 0x108)
        *(uint32_t *)((char *)va + 0x104) = 0x11;
    if (pa == WIN_VLD && len >= 0xec)
        ((uint32_t *)va)[0xe8 / 4] = 1;
    logf_("mmap pa=0x%08lx len=0x%zx ok", pa, len);
    return va;
}

void *mmap64(void *addr, size_t len, int prot, int flags, int fd, off64_t off)
{
    init_real();
    if (is_vfd(fd))
        return map_window(len, (unsigned long)off);
    return real_mmap64(addr, len, prot, flags, fd, off);
}

void *mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off)
{
    init_real();
    if (is_vfd(fd))
        return map_window(len, (unsigned long)off);
    return real_mmap(addr, len, prot, flags, fd, off);
}

int munmap(void *addr, size_t len)
{
    int i;
    init_real();
    for (i = 0; i < g_nwin; i++) {
        if (g_win[i].va == addr) {
            logf_("munmap pa=0x%08lx len=0x%zx", g_win[i].pa, g_win[i].len);
            g_win[i] = g_win[--g_nwin];
            return real_munmap(addr, len);
        }
    }
    return real_munmap(addr, len);
}

/* ---- what the hardware would have seen --------------------------------- */

static void dump_windows(const char *tag)
{
    int i;
    size_t n;
    const uint32_t *w;

    if (!g_reg)
        return;
    fprintf(g_reg, "=== %s\n", tag);
    for (i = 0; i < g_nwin; i++) {
        w = g_win[i].va;
        fprintf(g_reg, "map off=0x%lx len=0x%zx\n", g_win[i].pa, g_win[i].len);
        for (n = 0; n < g_win[i].len / 4; n++) {
            if (w[n])
                fprintf(g_reg, "  0x%08lx: 0x%08x\n", g_win[i].pa + n * 4, w[n]);
        }
    }
    fflush(g_reg);
}

static uint64_t fnv1a(const uint8_t *data, size_t len)
{
    uint64_t h = 1469598103934665603ULL;
    size_t i;

    for (i = 0; i < len; i++) {
        h ^= data[i];
        h *= 1099511628211ULL;
    }
    return h;
}

static void dump_buffers(void)
{
    int i;

    if (!g_buf)
        return;
    fprintf(g_buf, "=== WAIT\n");
    for (i = 0; i < g_nion; i++) {
        if (!g_ion[i].va || !g_ion[i].len)
            continue;
        /* The driver-private context and lock blocks are never read by the
         * hardware, and their contents are implementation detail that
         * differs between the stock driver and the open one: the decoder's
         * 840-byte handle, the encoder's 872- and 256-byte context buffers,
         * and the 200-byte lock handle (SPEC.md 4, 7.2). */
        if (g_ion[i].len == 840 || g_ion[i].len == 872 ||
            g_ion[i].len == 256 || g_ion[i].len == 200)
            continue;
        fprintf(g_buf, "BUF mva=0x%lx len=%lu hash=%016llx\n", g_ion[i].mva, g_ion[i].len,
                (unsigned long long)fnv1a(g_ion[i].va, g_ion[i].len));
    }
    fflush(g_buf);
}

/* ---- the /dev/Vcodec ioctls ------------------------------------------- */

/* Driver-type classification, after the kernel's own lists: the decoder
 * types that take the VDEC lock (D1.c:836-842) and the encoder types that
 * take the VENC lock (D1.c:951-953).  Numbers per val_types_public.h:122-157
 * (MP4_DEC=2, H264_DEC=6, MP1_MP2_DEC=10, VP8_DEC=21, VC1_ADV_DEC=25,
 * VC1_DEC=26, HEVC_DEC=29; H264_ENC=5, JPEG_ENC=27, HEVC_ENC=28).
 * Only type 5 (H264_ENC) is ever passed by the venc tests. */
static int is_dec_type(int t)
{
    return t == 2 || t == 29 || t == 6 || t == 10 || t == 26 || t == 25 || t == 21;
}

static int is_enc_type(int t)
{
    return t == 5 || t == 28 || t == 27;
}

/* The instance the lock is held by.  The kernel keys the owner on
 * pmem_user_v2p_video(pvHandle) — the physical address of the handle
 * (D1.c:1149, 1179, 1240, 1265) — not on the pointer itself; the model
 * hashes the pointer instead, which is equivalent for the single-instance
 * tests here. */
static uint32_t owner_of(const void *handle)
{
    return 0x40000000u | (((uint32_t)(uintptr_t)handle) & 0xffff0u);
}

static void log_ioc(unsigned long cmd, const char *name, const char *arg)
{
    logf_("ioctl 0x%08lx %s%s", cmd, name, arg);
    tracef("IOCTL %s%s", name, arg);
}

static long handle_vioctl(unsigned long cmd, unsigned long arg)
{
    char buf[160];

    switch (cmd) {
    case VCODEC_LOCKHW:
    case VCODEC_UNLOCKHW: {
        const uint32_t *p = (const uint32_t *)arg;
        int type;
        uint32_t owner;

        if (!p) {
            logf_("ioctl 0x%08lx LOCKHW null", cmd);
            errno = EFAULT;
            return -1;
        }
        type = (int)p[6];
        owner = owner_of((const void *)(uintptr_t)p[0]);
        /*
         * D1.c:836-846 and :1150-1160: only the decoder and encoder types take
         * the hardware lock; anything else (the command engine locks with type
         * 0) is accepted and changes nothing.  Contention is not modelled: the
         * kernel blocks until the other instance releases the lock
         * (D1.c:850-960), and every test here runs one instance.
         */
        if (is_dec_type(type) || is_enc_type(type)) {
            if (cmd == VCODEC_LOCKHW) {
                g_dec_idle = 0;
                if (g_lock_owner && g_lock_owner != owner)
                    logf_("model: hw lock contention, granted");
                g_lock_owner = owner;
            } else if (g_lock_owner == owner) {
                g_lock_owner = 0;
            } else if (is_enc_type(type)) {
                /* D1.c:1169-1205: an encoder unlock by another instance fails;
                 * a decoder unlock does not (D1.c:1149-1160). */
                logf_("ioctl UNLOCKHW not owner");
                errno = EFAULT;
                return -1;
            }
        }
        /* The stock code leaves pvLock, pvReserved and u4ReservedSize
         * uninitialised (SPEC.md 3.7), so they are not logged. */
        snprintf(buf, sizeof(buf), " handle=%s size=%u timeout=%u type=%d secure=%d",
                 p[0] ? "set" : "null", p[1], p[3], type, (int)((const uint8_t *)p)[28]);
        log_ioc(cmd, cmd == VCODEC_LOCKHW ? "LOCKHW" : "UNLOCKHW", buf);
        dump_windows(cmd == VCODEC_LOCKHW ? "LOCKHW" : "UNLOCKHW");
        return 0xFF;
    }
    case VCODEC_WAITISR: {
        const uint32_t *p = (const uint32_t *)arg;
        /* u4IrqStatusNum is uninitialised in the stock caller, so the status
         * array is neither logged nor written here. */
        if (!p) {
            logf_("ioctl 0x%08lx WAITISR null", cmd);
            errno = EFAULT;
            return -1;
        }
        if ((is_dec_type((int)p[2]) || is_enc_type((int)p[2])) &&
            g_lock_owner != owner_of((const void *)(uintptr_t)p[0])) {
            /* D1.c:1236-1247: the wait must come from the lock holder. */
            logf_("ioctl WAITISR not owner");
            errno = EFAULT;
            return -1;
        }
        snprintf(buf, sizeof(buf), " type=%d timeout=%u", (int)p[2], p[6]);
        g_dec_idle = 1;
        if (is_dec_type((int)p[2]))
            paint_picture();
        if (is_enc_type((int)p[2])) {
            /* The kernel copies gu4HwVencIrqStatus back into
             * u4IrqStatus[0] (D1.c:1286-1295).  The model raises the
             * frame-done bit (VENC_IRQ_STATUS_FRM, D2.c:286); the value
             * comes from EMU_VENC_IRQ_STATUS if set. */
            VAL_ISR_T *isr = (VAL_ISR_T *)arg;
            const char *e = getenv("EMU_VENC_IRQ_STATUS");
            uint32_t st = e ? (uint32_t)strtoul(e, NULL, 0)
                            : 0x4u /* FRM */;
            isr->u4IrqStatusNum = 1;
            isr->u4IrqStatus[0] = st;
            snprintf(buf, sizeof(buf), " type=%d timeout=%u status=0x%x",
                     (int)p[2], p[6], st);
        }
        log_ioc(cmd, "WAITISR", buf);
        dump_windows("WAITISR");
        dump_buffers();
        return 0xFF;
    }
    case VCODEC_INC_PWR_USER:
    case VCODEC_DEC_PWR_USER: {
        const uint32_t *p = (const uint32_t *)arg;
        /* fgEnable is read by the library, not by the kernel, and the stock
         * caller leaves eDriverType and the following fields uninitialised on
         * the power-down path (SPEC.md 3.7), so only the request is logged. */
        snprintf(buf, sizeof(buf), " type=%d", p && cmd == VCODEC_INC_PWR_USER ? (int)p[2] : -1);
        if (cmd == VCODEC_DEC_PWR_USER)
            buf[0] = 0;
        log_ioc(cmd, cmd == VCODEC_INC_PWR_USER ? "INC_PWR" : "DEC_PWR", buf);
        return 0xFF;
    }
    case VCODEC_INC_DEC_EMI_USER:
    case VCODEC_DEC_DEC_EMI_USER:
    case VCODEC_INC_ENC_EMI_USER:
    case VCODEC_DEC_ENC_EMI_USER: {
        uint32_t *p = (uint32_t *)arg;
        int is_dec = cmd == VCODEC_INC_DEC_EMI_USER || cmd == VCODEC_DEC_DEC_EMI_USER;
        int is_inc = cmd == VCODEC_INC_DEC_EMI_USER || cmd == VCODEC_INC_ENC_EMI_USER;
        /* D1.c:1349-1432: the kernel keeps its own counter, adds or subtracts
         * one (unsigned, so it wraps) and copies the result back. */
        if (is_dec)
            g_dec_emi += is_inc ? 1u : (uint32_t)-1;
        else
            g_enc_emi += is_inc ? 1u : (uint32_t)-1;
        if (p)
            *p = is_dec ? g_dec_emi : g_enc_emi;
        snprintf(buf, sizeof(buf), " value=%u", p ? *p : 0);
        log_ioc(cmd, cmd == VCODEC_INC_DEC_EMI_USER ? "INC_DEC_EMI"
                     : cmd == VCODEC_DEC_DEC_EMI_USER ? "DEC_DEC_EMI"
                     : cmd == VCODEC_INC_ENC_EMI_USER ? "INC_ENC_EMI" : "DEC_ENC_EMI",
                buf);
        return 0xFF;
    }
    case VCODEC_INITHWLOCK:
    case VCODEC_DEINITHWLOCK:
        log_ioc(cmd, cmd == VCODEC_INITHWLOCK ? "INITHWLOCK" : "DEINITHWLOCK", "");
        return 0xFF; /* D1.c:1525-1535: log only */
    case VCODEC_MB:
        log_ioc(cmd, "MB", "");
        return 0xFF; /* D1.c:1619: a memory barrier and nothing else */
    default:
        logf_("ioctl 0x%08lx UNKNOWN", cmd);
        return 0xFF; /* D1.c:1624-1630 */
    }
}

int ioctl(int fd, int req, ...)
{
    va_list ap;
    unsigned long arg;

    init_real();
    va_start(ap, req);
    arg = va_arg(ap, unsigned long);
    va_end(ap);
    if (is_vfd(fd))
        return (int)handle_vioctl((unsigned long)(uint32_t)req, arg);
    if (fd == M4U_FD)
        return m4u_ioctl((unsigned long)(uint32_t)req, arg);
    return real_ioctl(fd, req, arg);
}

/* ---- ION (model, not the kernel) -------------------------------------- */

int mt_ion_open(const char *name)
{
    logf_("ion open name=%s", name ? name : "(null)");
    return 200;
}

int ion_alloc_mm(int fd, size_t len, size_t align, unsigned int flags, int *handle)
{
    unsigned long mva;

    if (g_nion >= MAX_ION || !handle || len == 0)
        return -1;
    mva = (g_next_mva + 0xfff) & ~0xfffUL;
    g_ion[g_nion].handle = 1000 + g_nion;
    g_ion[g_nion].len = len;
    g_ion[g_nion].mva = mva;
    g_ion[g_nion].va = NULL;
    g_next_mva = mva + (((unsigned long)len + 0x1fffUL) & ~0xfffUL);
    *handle = g_ion[g_nion].handle;
    logf_("ion alloc fd=%d len=%zu align=%zu flags=%u handle=%d mva=0x%08lx", fd, len, align,
          flags, g_ion[g_nion].handle, mva);
    g_nion++;
    return 0;
}

int ion_share(int fd, int handle, int *share_fd)
{
    (void)fd;
    logf_("ion share handle=%d", handle);
    if (share_fd)
        *share_fd = 3000 + handle - 1000;
    return 0;
}

void *ion_mmap(int fd, unsigned char *addr, size_t length, int prot, int flags, int share_fd,
               off_t offset)
{
    int i;
    void *va;
    (void)fd;
    (void)addr;
    (void)prot;
    (void)flags;
    (void)offset;
    va = real_mmap(NULL, length, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    for (i = 0; i < g_nion; i++) {
        if (g_ion[i].handle == 1000 + (share_fd - 3000))
            g_ion[i].va = va;
    }
    logf_("ion mmap share_fd=%d len=%zu", share_fd, length);
    return va;
}

int ion_munmap(int fd, void *addr, size_t length)
{
    int i;
    (void)fd;
    for (i = 0; i < g_nion; i++) {
        if (g_ion[i].va == addr)
            g_ion[i].va = NULL;
    }
    logf_("ion munmap len=%zu", length);
    return real_munmap(addr, length);
}

int ion_share_close(int fd, int share_fd)
{
    (void)fd;
    logf_("ion share_close share_fd=%d", share_fd);
    return 0;
}

int ion_free(int fd, int handle)
{
    (void)fd;
    logf_("ion free handle=%d", handle);
    return 0;
}

int ion_custom_ioctl(int fd, unsigned int cmd, void *arg)
{
    int *a = arg;
    (void)fd;
    if (cmd == 1 && a[0] != 0) {
        logf_("ion mm cmd=%d unknown", a[0]);
        return -1;
    }
    if (cmd == 1) { /* ION_CMD_MULTIMEDIA, ION_MM_CONFIG_BUFFER */
        logf_("ion mm_config handle=%d module=%d security=%u coherent=%u", a[1], a[2],
              (unsigned)a[3], (unsigned)a[4]);
        return 0;
    }
    if (cmd == 0 && a[0] == 0) {
        /* ION_CMD_SYSTEM, ION_SYS_CACHE_SYNC (ion_drv.h:25-43); the *_ALL types
         * (6..8) take no handle and flush the whole data cache (ion_drv.c:255-272). */
        if (a[4] >= 6) {
            logf_("ion cache_sync type=%d", a[4]);
            tracef("ION cache_sync type=%d", a[4]);
        } else {
            logf_("ion cache_sync type=%d handle=%d size=%u", a[4], a[1], (unsigned)a[3]);
            tracef("ION cache_sync type=%d size=%u", a[4], (unsigned)a[3]);
        }
        return 0;
    }
    if (cmd == 0 && a[0] == 1) { /* ION_CMD_SYSTEM, ION_SYS_GET_PHYS */
        int i;
        for (i = 0; i < g_nion; i++) {
            if (g_ion[i].handle == a[1]) {
                a[2] = (int)g_ion[i].mva;
                a[3] = (int)g_ion[i].len;
                logf_("ion get_phys handle=%d mva=0x%08lx", a[1], g_ion[i].mva);
                return 0;
            }
        }
        logf_("ion get_phys handle=%d unknown", a[1]);
        return -1;
    }
    logf_("ion custom cmd=%u sub=%d unknown", cmd, a[0]);
    return -1;
}

/* ---- M4U and BWC (model) ---------------------------------------------- */

static unsigned long g_m4u_next = 0x30000000UL;

int m4u_alloc(void *self, int port, unsigned long va, unsigned int size, unsigned int prot,
              unsigned int lock, unsigned int *mva)
    __asm__("_ZN9MTKM4UDrv13m4u_alloc_mvaEimjjjPj");
int m4u_alloc(void *self, int port, unsigned long va, unsigned int size, unsigned int prot,
              unsigned int lock, unsigned int *mva)
{
    (void)self;
    (void)prot;
    (void)lock;
    if (mva)
        *mva = (unsigned int)g_m4u_next;
    logf_("model: m4u alloc port=%d va=0x%lx size=%u mva=0x%08lx", port, va, size, g_m4u_next);
    g_m4u_next += (size + 0xfff) & ~0xfffUL;
    return 0;
}

int m4u_dealloc(void *self, int port, unsigned long va, unsigned int size, unsigned int mva)
    __asm__("_ZN9MTKM4UDrv15m4u_dealloc_mvaEimjj");
int m4u_dealloc(void *self, int port, unsigned long va, unsigned int size, unsigned int mva)
{
    (void)self;
    logf_("model: m4u dealloc port=%d va=0x%lx size=%u mva=0x%08x", port, va, size, mva);
    return 0;
}

int m4u_cache_sync(void *self, int port, int sync, unsigned int mva, unsigned int size,
                   unsigned int cache_op, unsigned int param)
    __asm__("_ZN9MTKM4UDrv14m4u_cache_syncEi19M4U_CACHE_SYNC_ENUMmjj");
int m4u_cache_sync(void *self, int port, int sync, unsigned int mva, unsigned int size,
                   unsigned int cache_op, unsigned int param)
{
    (void)self;
    (void)cache_op;
    (void)param;
    logf_("model: m4u cache_sync port=%d direction=%d mva=0x%08x size=%u", port, sync, mva, size);
    return 0;
}

int m4u_config_port(void *self, void *p) __asm__("_ZN9MTKM4UDrv15m4u_config_portEP9_M4U_PORT");
int m4u_config_port(void *self, void *p)
{
    (void)self;
    (void)p;
    logf_("model: m4u config_port");
    return 0;
}

int m4u_port_array_init(void *self, void *a) __asm__("_ZN9MTKM4UDrv19m4u_port_array_initEP14m4u_port_array");
int m4u_port_array_init(void *self, void *a)
{
    (void)self;
    if (a)
        memset(a, 0, M4U_PORT_ARRAY_LEN);
    logf_("model: m4u port_array_init");
    return 0;
}

int m4u_port_array_add(void *self, void *a, int port, int value, int secure)
    __asm__("_ZN9MTKM4UDrv18m4u_port_array_addEP14m4u_port_arrayiii");
int m4u_port_array_add(void *self, void *a, int port, int value, int secure)
{
    (void)self;
    /* libm4u: EN | (VIRTUAL if value) | (SEC if secure), m4u_v2.h:42-46 */
    if (a && port >= 0 && port < M4U_PORT_ARRAY_LEN)
        ((unsigned char *)a)[port] = (unsigned char)(1 | (value ? 2 : 0) | (secure ? 4 : 0));
    logf_("model: m4u port_array_add port=%d", port);
    return 0;
}

int m4u_config_port_array(void *self, void *a)
    __asm__("_ZN9MTKM4UDrv21m4u_config_port_arrayEP14m4u_port_array");
int m4u_config_port_array(void *self, void *a)
{
    (void)self;
    if (a)
        m4u_log_ports((const unsigned char *)a);
    return 0;
}

/* BWC (libbwc.so) */
int bwc_vdec_set(int t) __asm__("_ZN3BWC20VideoDecodeCodec_SetE15BWC_VCODEC_TYPE");
int bwc_vdec_set(int t)
{
    (void)t;
    logf_("model: bwc decode_codec_set");
    return 0;
}

int bwc_venc_set(int t) __asm__("_ZN3BWC20VideoEncodeCodec_SetE15BWC_VCODEC_TYPE");
int bwc_venc_set(int t)
{
    (void)t;
    logf_("model: bwc encode_codec_set");
    return 0;
}

int bwc_profile_change(int p, char on) __asm__("_ZN3BWC14Profile_ChangeE16BWC_PROFILE_TYPEb");
int bwc_profile_change(int p, char on)
{
    (void)p;
    (void)on;
    logf_("model: bwc profile_change");
    return 0;
}

/* ---- the closed library's register access layer ------------------------ */

/*
 * The closed libvcodecdrv.so reaches the decoder through its own H264_HAL_*
 * functions: a write puts a word into the mapped window, a read takes one back
 * and is where the driver checks for hardware status.  The window bases live in
 * its HAL handle at the offsets below (read from its H264_HAL_WriteSYS and
 * friends).  Replacing them here means both libraries' register programs land
 * in the same emulated windows and appear in the same dump, and lets the model
 * answer the two status reads described in AUDIT.md section 5.
 */
/* Status reads both drivers wait on (AUDIT.md section 5), keyed by address. */
static uint32_t model_read(unsigned long pa, uint32_t v)
{
    if (pa == WIN_SYS && v == 1 && !g_dec_idle)
        return 0x111; /* fetch ok; bit 4 = decoder active until its interrupt */
    if (pa == WIN_AVCVLD + 0x228)
        return 0; /* the slice start bit clears itself */
    if (pa == WIN_AVCVLD + 0x2d8)
        return 0; /* the start code search finished */
    return v;
}

static int reg_access(void *h, const char *name, int field, unsigned off, uint32_t val, int rw)
{
    uint32_t base = *(uint32_t *)((char *)h + field);
    volatile uint32_t *p = (volatile uint32_t *)(uintptr_t)(base + off);

    if (!rw) {
        *p = val;
        trace_reg(0, p, val);
        return 0;
    }
    {
        uint32_t v = model_read(win_pa(p), *p);
        (void)name;
        trace_reg(1, p, v);
        return (int)v;
    }
}

#define DEF_RW(NAME, FIELD)                                                                    \
    int H264_HAL_Write##NAME(void *h, unsigned off, uint32_t val, void *dbg)                    \
    {                                                                                          \
        (void)dbg;                                                                             \
        return reg_access(h, #NAME, FIELD, off, val, 0);                                        \
    }                                                                                          \
    int H264_HAL_Read##NAME(void *h, unsigned off, uint32_t *out, void *dbg)                    \
    {                                                                                          \
        int v;                                                                                 \
        (void)dbg;                                                                             \
        v = reg_access(h, #NAME, FIELD, off, 0, 1);                                             \
        if (out)                                                                               \
            *out = (uint32_t)v;                                                                 \
        return 0;                                                                              \
    }
DEF_RW(SYS, 4)
DEF_RW(MISC, 8)
DEF_RW(VLD, 12)
DEF_RW(VLDTOP, 16)
DEF_RW(MC, 20)
DEF_RW(AVCVLD, 24)
DEF_RW(AVCMV, 28)
DEF_RW(PP, 32)
#undef DEF_RW

/* ---- the closed library's hardware bit reader (model) ------------------ */

/*
 * AUDIT.md section 5: on the phone the H.264 parser of the closed library reads
 * the slice header through the decoder's own bit reader, which is fed from the
 * work buffer the driver just filled.  Nothing runs the decoder here, so the
 * emulator reads the same bytes itself: it takes the RBSP of the access unit
 * the driver handed over, unescapes it, and answers the library's bit reads.
 * The three internal functions it has to call into the library are reached at
 * fixed offsets, which belong to this firmware's libvcodecdrv.so; a different
 * library makes the stock run crash rather than silently pass.
 */
static void *mva_to_va(uint32_t mva)
{
    int i;

    for (i = 0; i < g_nion; i++) {
        if (g_ion[i].va && mva >= g_ion[i].mva && mva < g_ion[i].mva + g_ion[i].len)
            return (char *)g_ion[i].va + (mva - g_ion[i].mva);
    }
    return NULL;
}

/*
 * EMU_PIXELS=<file>:<width>:<height> names I420 pictures in decode order.  At
 * each decoder interrupt the next one is written where the program pointed the
 * hardware, in the MM21 block layout (src/c2/mtkoss_detile.h): luma at
 * MC 0x224 << 9 in 16x32 tiles, CbCr at MC 0x228 << 8 in 16x16 tiles, pitch
 * MC 0x22c macroblocks.  Padding is left as it was.
 */
static void paint_picture(void)
{
    static FILE *f;
    static unsigned w, h, n;
    const char *env = getenv("EMU_PIXELS");
    volatile uint32_t *r224 = win_va(WIN_MC + 0x224), *r228 = win_va(WIN_MC + 0x228);
    volatile uint32_t *r22c = win_va(WIN_MC + 0x22c);
    uint8_t *luma, *chroma, *pic;
    uint32_t pitch, rows;
    size_t cw, ch, x, y;

    if (!env || !r224 || !r228 || !r22c)
        return;
    if (!f) {
        char path[512];
        const char *c1 = strchr(env, ':');
        if (!c1 || (size_t)(c1 - env) >= sizeof(path) || sscanf(c1 + 1, "%u:%u", &w, &h) != 2)
            return;
        memcpy(path, env, (size_t)(c1 - env));
        path[c1 - env] = 0;
        f = fopen(path, "rb");
        if (!f)
            return;
    }
    pitch = *r22c * 16;
    luma = mva_to_va(*r224 << 9);
    chroma = mva_to_va(*r228 << 8);
    if (!luma || !chroma || chroma <= luma || !pitch || w > pitch)
        return;
    rows = (uint32_t)(chroma - luma) / pitch;
    if (h > rows)
        return;
    cw = (w + 1) / 2;
    ch = (h + 1) / 2;
    pic = malloc((size_t)w * h + 2 * cw * ch);
    if (!pic)
        return;
    if (fseek(f, (long)(n * ((size_t)w * h + 2 * cw * ch)), SEEK_SET) == 0 &&
        fread(pic, 1, (size_t)w * h + 2 * cw * ch, f) == (size_t)w * h + 2 * cw * ch) {
        const uint8_t *cb = pic + (size_t)w * h, *cr = cb + cw * ch;
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++)
                luma[(y / 32) * pitch * 32 + (x / 16) * 512 + (y % 32) * 16 + x % 16] =
                        pic[y * w + x];
        for (y = 0; y < ch; y++)
            for (x = 0; x < cw; x++) {
                size_t o = (y / 16) * pitch * 16 + (2 * x / 16) * 256 + (y % 16) * 16 +
                           (2 * x) % 16;
                chroma[o] = cb[y * cw + x];
                chroma[o + 1] = cr[y * cw + x];
            }
        logf_("model: picture %u painted %ux%u pitch=%u rows=%u", n, w, h, pitch, rows);
    }
    n++;
    free(pic);
}

static const unsigned char *g_rbsp;
static int g_rbsp_len;
static int g_bitpos;
static unsigned char g_rbsp_buf[1024 * 1024];

static uintptr_t g_drv_base;

static int find_drv(struct dl_phdr_info *info, size_t sz, void *data)
{
    (void)sz;
    (void)data;
    if (info->dlpi_name && strstr(info->dlpi_name, "libvcodecdrv")) {
        g_drv_base = (uintptr_t)info->dlpi_addr;
        return 1;
    }
    return 0;
}

static void *drv_fn(uintptr_t off)
{
    if (!g_drv_base)
        dl_iterate_phdr(find_drv, NULL);
    return (void *)(g_drv_base + off + 1);
}

static int bit(void)
{
    int b;
    if (g_bitpos >= g_rbsp_len * 8) {
        g_bitpos++;
        return 0; /* past the end the hardware reader returns zeros */
    }
    b = (g_rbsp[g_bitpos >> 3] >> (7 - (g_bitpos & 7))) & 1;
    g_bitpos++;
    return b;
}

static uint32_t bits(int n)
{
    uint32_t v = 0;
    int i;
    for (i = 0; i < n; i++)
        v = (v << 1) | (uint32_t)bit();
    return v;
}

static uint32_t ue(void)
{
    int z = 0;
    while (!bit()) {
        z++;
        if (z > 31)
            return 0;
    }
    return z ? ((1u << z) - 1) + bits(z) : 0;
}

static int se(void)
{
    uint32_t u = ue();
    return (u & 1) ? (int)((u + 1) >> 1) : -(int)(u >> 1);
}

/* The trace records the register reads the replaced accessors make on the
 * phone: a peek at AVCVLD+0 and a shift by reading AVCVLD+4n (0x1c79e, 0x1c7c2),
 * Exp-Golomb values at AVCVLD+0x23c and +0x240 (0x1c7d0, 0x1c7ea). */
#define AVCVLD_PA 0x16023000UL

int H264_HAL_GetRealBitStream(void *h, uint32_t nbits, void *dbg)
{
    uint32_t v;
    (void)h;
    (void)dbg;
    v = bits((int)nbits);
    tracef("R 0x%08lx 0x%08x", AVCVLD_PA, 0u);
    tracef("R 0x%08lx 0x%08x", AVCVLD_PA + 4 * nbits, v);
    return (int)v;
}

int H264_HAL_GetBitStreamFlg(void *h, void *dbg)
{
    int v;
    (void)h;
    (void)dbg;
    v = bit();
    tracef("R 0x%08lx 0x%08x", AVCVLD_PA, 0u);
    tracef("R 0x%08lx 0x%08x", AVCVLD_PA + 4, (uint32_t)v);
    return v;
}

int H264_HAL_UeCodeNum(void *h, void *dbg)
{
    uint32_t v;
    (void)h;
    (void)dbg;
    v = ue();
    tracef("R 0x%08lx 0x%08x", AVCVLD_PA + 0x23c, v);
    return (int)v;
}

int H264_HAL_SeCodeNum(void *h, void *dbg)
{
    int v;
    (void)h;
    (void)dbg;
    v = se();
    tracef("R 0x%08lx 0x%08x", AVCVLD_PA + 0x240, (uint32_t)v);
    return v;
}

static void setup_rbsp(uint32_t addr, uint32_t approx_len);
static void walk_ref_pic_list_mod(uint32_t st);
static void walk_pred_weight_table(int st, int l0, int l1);

/*
 * The open driver's register accessors call this when built with
 * MTKOSS_VDEC_EMU (src/drv/h264_pic.c).  Besides the status words it reads
 * the slice header through the decoder's bit reader, which this models: the
 * reader is primed from the bitstream address (VLD+0xb0, end at VLD+0x110)
 * when the driver steps over the start code (AVCVLD+0x80), then +0 peeks
 * 32 bits, +4n consumes n, +0x23c / +0x240 decode ue(v) / se(v).
 */
static uint32_t g_bs_start, g_bs_end;
static int g_bs_armed;

static uint32_t peek32(void)
{
    int save = g_bitpos;
    uint32_t v = bits(32);
    g_bitpos = save;
    return v;
}

__attribute__((visibility("default"))) uint32_t mtkoss_vdec_emu_reg(int rd, volatile uint32_t *p,
                                                                  uint32_t v)
{
    unsigned long pa = win_pa(p);

    if (!rd) {
        if (pa == WIN_VLD + 0xb0)
            g_bs_start = v;
        else if (pa == WIN_VLD + 0x110)
            g_bs_end = v;
        else if (pa == WIN_VLD + 0x8c && v == 0x100000)
            g_bs_armed = 0; /* the reader restarts from the buffer */
        else if (g_bs_armed && (pa == WIN_AVCVLD + 0x22c || pa == WIN_AVCVLD + 0x230) && v == 1) {
            /* The decoder's own parsers take the slice type and the active
             * reference counts from AVCVLD+0x98, as programmed just before. */
            volatile uint32_t *r98 = win_va(WIN_AVCVLD + 0x98);
            uint32_t c = r98 ? *r98 : 0;
            if (pa == WIN_AVCVLD + 0x22c)
                walk_ref_pic_list_mod((c >> 13) & 0xf);
            else
                walk_pred_weight_table((int)((c >> 13) & 0xf), (int)((c >> 20) & 31),
                                       (int)((c >> 25) & 31));
        }
        trace_reg(0, p, v);
        return v;
    }
    v = model_read(pa, v);
    if (pa >= WIN_AVCVLD && pa <= WIN_AVCVLD + 0x80 && !(pa & 3)) {
        unsigned n = (unsigned)(pa - WIN_AVCVLD) / 4;
        if (!g_bs_armed && n == 32) {
            setup_rbsp(g_bs_start, g_bs_end > g_bs_start ? g_bs_end - g_bs_start : 0);
            g_bs_armed = 1;
        } else if (g_bs_armed) {
            v = peek32();
            if (n)
                (void)bits((int)n);
        }
    } else if (g_bs_armed && pa == WIN_AVCVLD + 0x23c) {
        v = ue();
    } else if (g_bs_armed && pa == WIN_AVCVLD + 0x240) {
        v = (uint32_t)se();
    }
    trace_reg(1, p, v);
    return v;
}

/*
 * The stock driver's command lists (eHalCmdProc in libvcodec_utility) write
 * registers through that library's own mapping, which nothing here sees.  The
 * lists it builds for the H.264 path are lock, unlock and "wait, then write":
 * their register records are traced after the list ran, and the utility's
 * VDEC_SYS activity check (before an unlock, after a wait) as a read.  Record
 * layout from H264_HAL_WaitISR (0x1f8b6): five words, type first.
 */
VAL_RESULT_T eHalCmdProc(VAL_HANDLE_T *h, HAL_CMD_T op, VAL_VOID_T *in, VAL_VOID_T *out)
{
    static VAL_RESULT_T (*real)(VAL_HANDLE_T *, HAL_CMD_T, VAL_VOID_T *, VAL_VOID_T *);
    const VCODEC_DRV_CMD_T *q = op == HAL_CMD_SET_CMD_QUEUE ? in : NULL, *r;
    VAL_RESULT_T ret;
    int n;

    if (!real)
        real = dlsym(RTLD_NEXT, "eHalCmdProc");
    for (r = q, n = 0; r && n < 200 && r->type != END_CMD; r++, n++)
        if (r->type == DISABLE_HW_CMD)
            tracef("R 0x%08lx 0x%08x", WIN_SYS, 0u);
    ret = real ? real(h, op, in, out) : VAL_RESULT_INVALID_PARAMETER;
    for (r = q, n = 0; r && n < 200 && r->type != END_CMD; r++, n++) {
        unsigned long pa = (unsigned long)(r->address + r->offset);
        volatile uint32_t *va = win_va(pa);

        if (r->type == WAIT_ISR_CMD) {
            tracef("R 0x%08lx 0x%08x", WIN_SYS, 0u);
        } else if (r->type == WRITE_REG_CMD) {
            tracef("W 0x%08lx 0x%08x", pa, (uint32_t)r->value);
        } else if (r->type == MASTER_WRITE_CMD) {
            tracef("R 0x%08lx 0x%08x", pa, 0u);
            tracef("W 0x%08lx 0x%08x", pa, va ? *va : 0u);
        }
    }
    return ret;
}

int __android_log_print(int prio, const char *tag, const char *fmt, ...)
{
    va_list ap;
    (void)prio;
    fprintf(stderr, "[log:%s] ", tag ? tag : "?");
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    return 0;
}

int __android_log_vprint(int prio, const char *tag, const char *fmt, va_list ap)
{
    (void)prio;
    (void)tag;
    (void)fmt;
    (void)ap;
    return 0;
}

/* The stock blobs were built against Android 6 bionic, which exported this;
 * Android 11 does not (its own callers use pthread_gettid_np). */
pid_t __pthread_gettid(void *t)
{
    (void)t;
    return (pid_t)syscall(__NR_gettid);
}

int property_get(const char *key, char *value, const char *default_value)
{
    const char *v = default_value ? default_value : "";

    if (key && (!strcmp(key, "ro.hardware") || !strcmp(key, "ro.product.board")))
        v = getenv("EMU_RO_HARDWARE") ? getenv("EMU_RO_HARDWARE") : "mt6737t";
    if (key && !strcmp(key, "mtk.vcodec.1080p"))
        v = getenv("EMU_VCODEC_1080P") ? getenv("EMU_VCODEC_1080P") : v;
    if (key && !strcmp(key, "ro.config.low_ram"))
        v = getenv("EMU_LOW_RAM") ? getenv("EMU_LOW_RAM") : v;
    if (key && (strstr(key, "dump") || strstr(key, "debug") || strstr(key, "log") ||
                strstr(key, "prof")))
        v = "0";
    fprintf(stderr, "[prop] %s = %s\n", key ? key : "(null)", v);
    if (value) {
        size_t l = strlen(v);
        if (l > 91)
            l = 91;
        memcpy(value, v, l);
        value[l] = 0;
    }
    return (int)strlen(v);
}

static void setup_rbsp(uint32_t addr, uint32_t approx_len)
{
    const unsigned char *p = mva_to_va(addr);
    unsigned char *dst = g_rbsp_buf;
    size_t n = 0;
    uint32_t i, maxlen;
    int start = 0, zeros = 0;

    g_rbsp = g_rbsp_buf;
    g_rbsp_len = 0;
    g_bitpos = 0;
    if (!p)
        return;
    if (p[0] == 0 && p[1] == 0 && p[2] == 0 && p[3] == 1)
        start = 5;
    else if (p[0] == 0 && p[1] == 0 && p[2] == 1)
        start = 4;
    maxlen = approx_len + 16;
    if (maxlen > sizeof(g_rbsp_buf))
        maxlen = sizeof(g_rbsp_buf);
    for (i = (uint32_t)start; i < maxlen && n < sizeof(g_rbsp_buf); i++) {
        unsigned char c = p[i];
        if (zeros >= 2 && c == 3) {
            zeros = 0;
            continue;
        }
        dst[n++] = c;
        zeros = (c == 0) ? zeros + 1 : 0;
    }
    g_rbsp_len = (int)n;
    logf_("model: bit reader primed with %zu bits of rbsp", n * 8);
}

int parseSliceHeaderHW(void *h, void *sl, void *r2, void *r3, void *dbg)
{
    static int (*real)(void *, void *, void *, void *, void *);

    if (!real)
        real = drv_fn(0x224c0);
    setup_rbsp((uint32_t)(uintptr_t)r2, (uint32_t)(uintptr_t)r3);
    tracef("# parseSliceHeaderHW");
    return real ? real(h, sl, r2, r3, dbg) : 0;
}

/* The reference-list modification and weighted-prediction tables are consumed
 * by the library's own parser; the emulator walks them as well so that its bit
 * position stays in step with the library's.  The context offsets it reads are
 * the closed library's (AUDIT.md section 5), not ours. */
static void walk_ref_pic_list_mod(uint32_t st)
{
    int is_p, is_b, list;

    is_p = (st == 0 || st == 3 || st == 5 || st == 8);
    is_b = (st == 1 || st == 6);
    if (!is_p && !is_b)
        return;
    for (list = 0; list < (is_b ? 2 : 1); list++) {
        if (bit()) {
            int n;
            for (n = 0; n < 64; n++) {
                uint32_t idc = ue();
                if (idc == 3)
                    break;
                if (idc <= 2)
                    (void)ue();
            }
        }
    }
}

static void skip_ref_pic_list_mod(void *h)
{
    void *sp = *(void **)((char *)h + 0x60);

    if (sp)
        walk_ref_pic_list_mod(*(uint32_t *)((char *)sp + 8));
}

static void walk_pred_weight_table(int st, int l0, int l1)
{
    int is_b = (st % 5 == 1), i, j;

    if (!is_b)
        l1 = 0;
    if (l0 < 0 || l0 > 31)
        l0 = 31;
    if (l1 < 0 || l1 > 31)
        l1 = 31;
    (void)ue();
    (void)ue();
    for (i = 0; i <= l0; i++) {
        if (bit()) {
            (void)se();
            (void)se();
        }
        if (bit()) {
            for (j = 0; j < 2; j++) {
                (void)se();
                (void)se();
            }
        }
    }
    if (is_b) {
        for (i = 0; i <= l1; i++) {
            if (bit()) {
                (void)se();
                (void)se();
            }
            if (bit()) {
                for (j = 0; j < 2; j++) {
                    (void)se();
                    (void)se();
                }
            }
        }
    }
}

static void skip_pred_weight_table(void *h)
{
    void *sp = *(void **)((char *)h + 0x60);

    if (sp)
        walk_pred_weight_table(*(int *)((char *)sp + 8), *(int *)((char *)sp + 0x3c),
                               *(int *)((char *)sp + 0x40));
}

int H264_HAL_PredWeightTable(void *h, void *dbg)
{
    static int (*real)(void *, void *);
    if (!real)
        real = drv_fn(0x1cd3c);
    skip_pred_weight_table(h);
    tracef("# PredWeightTable");
    return real ? real(h, dbg) : 1;
}

int H264_HAL_Reording(void *h, void *dbg)
{
    static int (*real)(void *, void *);
    if (!real)
        real = drv_fn(0x1e6fc);
    skip_ref_pic_list_mod(h);
    tracef("# Reording");
    return real ? real(h, dbg) : 1;
}

__attribute__((constructor)) static void emu_init(void)
{
    const char *p;

    init_real();
    p = getenv("EMU_LOG");
    if (p && *p) {
        g_log = fopen(p, "w");
        if (g_log)
            setvbuf(g_log, NULL, _IOLBF, 0);
    }
    p = getenv("EMU_REG");
    if (p && *p)
        g_reg = fopen(p, "w");
    p = getenv("EMU_BUF");
    if (p && *p)
        g_buf = fopen(p, "w");
    p = getenv("EMU_TRACE");
    if (p && *p)
        g_trace = fopen(p, "w");
}

/* ---- probe extras: properties, dlopen trace, Android 6 compat ---------- */

void *dlopen(const char *path, int flags)
{
    static void *(*real)(const char *, int);
    void *h;
    if (!real)
        real = dlsym(RTLD_NEXT, "dlopen");
    h = real ? real(path, flags) : NULL;
    fprintf(stderr, "[dlopen] %s -> %p %s\n", path ? path : "(null)", h,
            h ? "" : (dlerror() ? dlerror() : ""));
    logf_("dlopen %s -> %s", path ? path : "(null)", h ? "ok" : "FAIL");
    return h;
}

#include <sys/syscall.h>

/* ---- function-level trace of the VAL/OAL calls (probe only) ------------ */
#define WRAP0(rettype, name) \
    rettype name(void) { \
        static rettype (*real)(void); \
        rettype r; \
        if (!real) real = dlsym(RTLD_NEXT, #name); \
        fprintf(stderr, "[call] %s()\n", #name); \
        r = real ? real() : (rettype)0; \
        fprintf(stderr, "[call] %s() = %d\n", #name, (int)r); \
        return r; \
    }

VAL_RESULT_T eValInit(VAL_HANDLE_T *h)
{
    static VAL_RESULT_T (*real)(VAL_HANDLE_T *);
    VAL_RESULT_T r;
    if (!real) real = dlsym(RTLD_NEXT, "eValInit");
    fprintf(stderr, "[call] eValInit(%p)\n", h);
    r = real ? real(h) : VAL_RESULT_UNKNOWN_ERROR;
    fprintf(stderr, "[call] eValInit() = %d handle=%lu\n", r, h ? *h : 0);
    return r;
}

VAL_RESULT_T eHalInit(VAL_HANDLE_T *h, int type)
{
    static VAL_RESULT_T (*real)(VAL_HANDLE_T *, int);
    VAL_RESULT_T r;
    if (!real) real = dlsym(RTLD_NEXT, "eHalInit");
    fprintf(stderr, "[call] eHalInit(%p, %d)\n", h, type);
    r = real ? real(h, type) : VAL_RESULT_UNKNOWN_ERROR;
    fprintf(stderr, "[call] eHalInit() = %d\n", r);
    return r;
}

VAL_RESULT_T probe_pwr(VAL_POWER_T *p, VAL_UINT32_T sz) __asm__("eHalHwPowerCtrl");
VAL_RESULT_T probe_pwr(VAL_POWER_T *p, VAL_UINT32_T sz)
{
    static VAL_RESULT_T (*real)(VAL_POWER_T *, VAL_UINT32_T);
    VAL_RESULT_T r;
    if (!real) real = dlsym(RTLD_NEXT, "eHalHwPowerCtrl");
    fprintf(stderr, "[call] eHalHwPowerCtrl(type=%d enable=%d sz=%u)\n",
            p ? (int)p->eDriverType : -1, p ? (int)p->fgEnable : -1, sz);
    r = real ? real(p, sz) : VAL_RESULT_UNKNOWN_ERROR;
    fprintf(stderr, "[call] eHalHwPowerCtrl() = %d\n", r);
    return r;
}

VAL_RESULT_T eVideoLockHW(VAL_HW_LOCK_T *p, VAL_UINT32_T sz)
{
    static VAL_RESULT_T (*real)(VAL_HW_LOCK_T *, VAL_UINT32_T);
    VAL_RESULT_T r;
    if (!real) real = dlsym(RTLD_NEXT, "eVideoLockHW");
    fprintf(stderr, "[call] eVideoLockHW(type=%d timeout=%u sz=%u)\n",
            p ? (int)p->eDriverType : -1, p ? p->u4TimeoutMs : 0, sz);
    r = real ? real(p, sz) : VAL_RESULT_UNKNOWN_ERROR;
    fprintf(stderr, "[call] eVideoLockHW() = %d\n", r);
    return r;
}

VAL_RESULT_T eVideoUnLockHW(VAL_HW_LOCK_T *p, VAL_UINT32_T sz)
{
    static VAL_RESULT_T (*real)(VAL_HW_LOCK_T *, VAL_UINT32_T);
    VAL_RESULT_T r;
    if (!real) real = dlsym(RTLD_NEXT, "eVideoUnLockHW");
    fprintf(stderr, "[call] eVideoUnLockHW(type=%d)\n", p ? (int)p->eDriverType : -1);
    r = real ? real(p, sz) : VAL_RESULT_UNKNOWN_ERROR;
    fprintf(stderr, "[call] eVideoUnLockHW() = %d\n", r);
    return r;
}

VAL_RESULT_T probe_waitisr(VAL_ISR_T *p, VAL_UINT32_T sz) __asm__("WaitISR");
VAL_RESULT_T probe_waitisr(VAL_ISR_T *p, VAL_UINT32_T sz)
{
    static VAL_RESULT_T (*real)(VAL_ISR_T *, VAL_UINT32_T);
    VAL_RESULT_T r;
    if (!real) real = dlsym(RTLD_NEXT, "WaitISR");
    fprintf(stderr, "[call] WaitISR(type=%d timeout=%u n=%u)\n",
            p ? (int)p->eDriverType : -1, p ? p->u4TimeoutMs : 0,
            p ? p->u4IrqStatusNum : 0);
    r = real ? real(p, sz) : VAL_RESULT_UNKNOWN_ERROR;
    fprintf(stderr, "[call] WaitISR() = %d status0=%u\n", r,
            p ? p->u4IrqStatus[0] : 0);
    return r;
}

VAL_RESULT_T eVideoMMAP(VAL_MMAP_T *p, VAL_UINT32_T sz)
{
    static VAL_RESULT_T (*real)(VAL_MMAP_T *, VAL_UINT32_T);
    VAL_RESULT_T r;
    if (!real) real = dlsym(RTLD_NEXT, "eVideoMMAP");
    fprintf(stderr, "[call] eVideoMMAP(pa=%p size=%u)\n",
            p ? p->pvMemPa : 0, p ? p->u4MemSize : 0);
    r = real ? real(p, sz) : VAL_RESULT_UNKNOWN_ERROR;
    fprintf(stderr, "[call] eVideoMMAP() = %d va=%p\n", r, p ? p->pvMemVa : 0);
    return r;
}

VAL_RESULT_T eVideoMemAlloc(VAL_MEMORY_T *p, VAL_UINT32_T sz)
{
    static VAL_RESULT_T (*real)(VAL_MEMORY_T *, VAL_UINT32_T);
    VAL_RESULT_T r;
    if (!real) real = dlsym(RTLD_NEXT, "eVideoMemAlloc");
    fprintf(stderr, "[call] eVideoMemAlloc(size=%lu align=%lu sz=%u)\n",
            p ? (unsigned long)p->u4MemSize : 0, p ? (unsigned long)p->eAlignment : 0, sz);
    r = real ? real(p, sz) : VAL_RESULT_UNKNOWN_ERROR;
    fprintf(stderr, "[call] eVideoMemAlloc() = %d va=%p pa=%p\n", r,
            p ? p->pvMemVa : 0, p ? p->pvMemPa : 0);
    return r;
}

VAL_RESULT_T eVideoMemCpy(VAL_MEMORY_T *dst, VAL_UINT32_T dstSz,
                           VAL_MEMORY_T *src, VAL_UINT32_T srcSz,
                           VAL_UINT32_T size)
{
    static VAL_RESULT_T (*real)(VAL_MEMORY_T *, VAL_UINT32_T,
                                VAL_MEMORY_T *, VAL_UINT32_T, VAL_UINT32_T);
    VAL_RESULT_T r;
    if (!real) real = dlsym(RTLD_NEXT, "eVideoMemCpy");
    fprintf(stderr, "[call] eVideoMemCpy(dst va=%p pa=%p <- src va=%p pa=%p size=%u)\n",
            dst ? dst->pvMemVa : 0, dst ? dst->pvMemPa : 0,
            src ? src->pvMemVa : 0, src ? src->pvMemPa : 0, size);
    if (src && src->pvMemVa && size >= 16) {
        const unsigned char *s = src->pvMemVa;
        fprintf(stderr, "[call]   src[0..15]: %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x\n",
                s[0], s[1], s[2], s[3], s[4], s[5], s[6], s[7],
                s[8], s[9], s[10], s[11], s[12], s[13], s[14], s[15]);
    }
    r = real ? real(dst, dstSz, src, srcSz, size) : VAL_RESULT_UNKNOWN_ERROR;
    fprintf(stderr, "[call] eVideoMemCpy() = %d\n", r);
    return r;
}

int VCodecOALInit(void)
{
    static int (*real)(void);
    int r;
    if (!real) real = dlsym(RTLD_NEXT, "VCodecOALInit");
    fprintf(stderr, "[call] VCodecOALInit()\n");
    r = real ? real() : -1;
    fprintf(stderr, "[call] VCodecOALInit() = %d\n", r);
    return r;
}

/* ---- crash locator (probe only) ----------------------------------------- */
#include <signal.h>
#include <ucontext.h>
static void crash_handler(int sig, siginfo_t *si, void *uc)
{
    ucontext_t *c = uc;
    fprintf(stderr, "[crash] sig=%d addr=%p pc=0x%08lx lr=0x%08lx\n",
            sig, si->si_addr,
            (unsigned long)c->uc_mcontext.arm_pc,
            (unsigned long)c->uc_mcontext.arm_lr);
    {
        FILE *m = fopen("/proc/self/maps", "r");
        char line[256];
        unsigned long pc = (unsigned long)c->uc_mcontext.arm_pc;
        while (m && fgets(line, sizeof line, m)) {
            unsigned long a, b;
            if (sscanf(line, "%lx-%lx", &a, &b) == 2 && pc >= a && pc < b)
                fprintf(stderr, "[crash] map: %s", line);
        }
        if (m) fclose(m);
    }
    _exit(99);
}
__attribute__((constructor)) static void crash_init(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = crash_handler;
    sa.sa_flags = SA_SIGINFO;
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);
}

/* ---- the closed venc driver's register access layer --------------------- */
/* H264_WriteHW(handle, offset, value) writes *(u32*)(handle->base + offset)
 * = value with a dsb after each write (libvcodecdrv.so 0x34a38); handle+4 is
 * the mapped VENC window base.  H264_ReadHW(handle, offset) reads it back
 * (0x34a80).  Interposing both gives the register program in order. */
static uint32_t g_venc_byte_count = 100;   /* model, EMU_VENC_BYTE_COUNT */

/* EMU_VENC_BYTE_SEQ="a,b,c,...": the produced-size model answers the reads of
 * register 0x98 from this list in order (the last value repeats), so the
 * driver's software rate control can be characterized against a scripted
 * hardware.  Without it the constant EMU_VENC_BYTE_COUNT answers. */
static uint32_t g_byte_seq[256];
static int g_byte_seq_n = -1;   /* -1: not initialized, 0: absent */
static int g_byte_seq_i;

static uint32_t model_byte_count(void)
{
    if (g_byte_seq_n < 0) {
        const char *e = getenv("EMU_VENC_BYTE_SEQ");
        g_byte_seq_n = 0;
        if (e && *e) {
            char *copy = strdup(e), *p = copy, *tok;
            while (g_byte_seq_n < 256 && (tok = strsep(&p, ",")) != NULL)
                g_byte_seq[g_byte_seq_n++] = (uint32_t)strtoul(tok, NULL, 0);
            free(copy);
        }
    }
    if (g_byte_seq_n > 0) {
        uint32_t v = g_byte_seq[g_byte_seq_i < g_byte_seq_n ? g_byte_seq_i
                                                            : g_byte_seq_n - 1];
        g_byte_seq_i++;
        return v;
    }
    {
        const char *e = getenv("EMU_VENC_BYTE_COUNT");
        return e ? (uint32_t)strtoul(e, NULL, 0) : g_venc_byte_count;
    }
}

int H264_WriteHW(void *h, uint32_t off, uint32_t val)
{
    static int (*real)(void *, uint32_t, uint32_t);
    uint32_t base;
    if (!real)
        real = dlsym(RTLD_NEXT, "H264_WriteHW");
    base = *(uint32_t *)((char *)h + 4);
    tracef("W 0x%08lx 0x%08x", win_pa((char *)(uintptr_t)base + off), val);
    return real ? real(h, off, val) : 1;
}

uint32_t H264_ReadHW(void *h, uint32_t off)
{
    static uint32_t (*real)(void *, uint32_t);
    uint32_t base, v;
    if (!real)
        real = dlsym(RTLD_NEXT, "H264_ReadHW");
    base = *(uint32_t *)((char *)h + 4);
    v = real ? real(h, off) : 0;
    /* The hardware model: the byte count register reports the size of the
     * bitstream the model "encoded" (EMU_VENC_BYTE_COUNT, default 100).
     * The kernel names VENC_BYTE_COUNT at +0x680 (D2.c:276, "hybrid");
     * the H.264 encoder driver reads the produced size at +0x98
     * (libvcodecdrv.so H264_EncodeFrameEnc 0x39254, stored to the result
     * struct and fed to H264_BitRateAdjustment), so model both. */
    {
        uint32_t pa = win_pa((char *)(uintptr_t)base + off);
        if (pa == VENC_BASE + 0x680 || pa == VENC_BASE + 0x98) {
            v = model_byte_count();
        }
    }
    tracef("R 0x%08lx 0x%08x", win_pa((char *)(uintptr_t)base + off), v);
    return v;
}
