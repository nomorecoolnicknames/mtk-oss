// SPDX-License-Identifier: Apache-2.0
/*
 * isp-dump - read the camera ISP's registers on the phone and print them in the format that
 * components/camera/src/program.c loads, so a capture of a working stock preview can become the
 * register program the open pipe replays (SPEC.md section 9, NOTES.md).
 *
 * What it does to the phone: it opens /dev/camera-isp read only and issues ISP_READ_REGISTER, which
 * reads ISP_ADDR + Addr through the driver (camera_isp_D1.c:3386-3413). It issues no other ioctl,
 * never writes a register, never resets a block, never enqueues or dequeues a buffer, takes no
 * interrupt and no wakelock. Two optional extras exist and both are off by default:
 *
 *   -x   also read the MIPI receiver analog window, which is outside the ISP register aperture and
 *        reaches a process only through mmap (ISP_mmap, camera_isp_D1.c:11261-11336). The mapping
 *        is PROT_READ and nothing is stored into it.
 *   -a   read the whole aperture the program loader accepts (window 0x4000..0x10000) instead of the
 *        ranges below. Most of it is undecoded address space; NOTES.md says what that risks.
 *   -I   also read the interrupt status registers. They are left out by default because a read may
 *        clear them, which would take an interrupt away from a preview that is running.
 *
 * Why there is no libc here: this binary is pushed to a phone and run as root against a vendor
 * stack this project is replacing, so it must not depend on the ROM's linker, its libc or anything
 * else in /system that the open components may replace. It talks to the kernel with svc directly.
 * The differential tests run the same source built with MTKOSS_TEST_EMU, which swaps the kernel calls
 * for libc ones - the emulated kernel is an LD_PRELOAD library and can only interpose those - so the
 * ranges, the batching, the addressing and the output format are the code under test.
 *
 * A dump that fails part way is deleted, not left behind: the loader reads an empty file as a valid
 * program, and a program with no writes would start a pipe configured for nothing.
 *
 * Output: lines "offset value" in hexadecimal, offsets in the 0x15000000 numbering that
 * src/program.c applies to its mapping, comments after '#'. Comment lines start in column 0 because
 * that is what the loader reads without complaint. Lines whose offset is outside the aperture (the
 * -x window) are physical addresses; the loader drops those, which is intended - they are there to
 * be read, not replayed.
 */
#include <asm/unistd.h>
#include <stddef.h>
#include <stdint.h>

#include "camera_isp.h"

/* The numbers the whole tool depends on. The 32-bit ARM EABI numbers come from the kernel's own
 * table as bionic ships it (bionic/libc/kernel/uapi/asm-arm/asm/unistd-common.h:25-298); if a
 * header ever disagrees, the build stops here instead of issuing a number that means something
 * else. */
_Static_assert(__NR_ioctl == 54, "ioctl is 54 on 32-bit ARM EABI");
_Static_assert(__NR_openat == 322, "openat is 322 on 32-bit ARM EABI");
_Static_assert(__NR_nanosleep == 162, "nanosleep is 162 on 32-bit ARM EABI");
_Static_assert(__NR_unlinkat == 328, "unlinkat is 328 on 32-bit ARM EABI");

/* The ISP register aperture: ISP_READ_REGISTER accepts an offset below ISP_RANGE and reads
 * ISP_ADDR + offset (camera_isp_D1.c:135, :225, :227, :3403-3409). In the 0x15000000 numbering of
 * the mapping and of src/program.c that aperture starts at 0x4000. */
#define APERTURE_WINDOW_OFFSET 0x4000u
#define APERTURE_SIZE CAMERA_ISP_MMAP_REGS_SIZE /* ISP_RANGE, camera_isp_D1.c:135 */

/* Largest number of {addr, value} pairs per ioctl: the driver kmallocs the caller's count and reads
 * that many registers (camera_isp_D1.c:3386-3413), so the batch size is ours to choose. */
#define BATCH 128

/* The file and mapping flags this tool uses. The phone build has no headers to get them from, so
 * they are here as the kernel defines them; the test build includes the real headers and keeps
 * theirs, which is also a check that these numbers are the ones libc uses. */
#ifndef PROT_READ
#define PROT_READ 1
#endif
#ifndef MAP_SHARED
#define MAP_SHARED 1
#endif
#ifndef AT_FDCWD
#define AT_FDCWD (-100)
#endif
#ifndef O_RDONLY
#define O_RDONLY 0
#define O_WRONLY 1
#define O_CREAT 0100
#define O_TRUNC 01000
#define O_CLOEXEC 02000000
#endif

static const char dev_path[] = CAMERA_ISP_DEV;

/* ------------------------------------------------------------------------------------------------
 * Kernel calls. A negative return is -errno, so no errno table is needed either.
 *
 * The phone build reaches the kernel with svc and needs nothing from /system. The test build
 * (MTKOSS_TEST_EMU) reaches it through libc instead, because the emulated kernel used by the
 * differential tests is an LD_PRELOAD library and can only interpose libc's calls; everything above
 * this line - the ranges, the batching, the addressing, the format - is the same code in both. The
 * two builds are otherwise identical: same arguments, same order, same return convention.
 */
#ifdef MTKOSS_TEST_EMU
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

static long sys_call(long number, long a1, long a2, long a3, long a4, long a5, long a6)
{
    long r;

    switch (number) {
    case __NR_openat:
        r = openat((int)a1, (const char *)(uintptr_t)a2, (int)a3, (mode_t)a4);
        return r < 0 ? -errno : r;
    case __NR_ioctl:
        r = ioctl((int)a1, (unsigned long)a2, (void *)(uintptr_t)a3);
        return r < 0 ? -errno : r;
    case __NR_write:
        r = (long)write((int)a1, (const void *)(uintptr_t)a2, (size_t)a3);
        return r < 0 ? -errno : r;
    case __NR_close:
        r = close((int)a1);
        return r < 0 ? -errno : r;
    case __NR_unlinkat:
        r = unlinkat((int)a1, (const char *)(uintptr_t)a2, (int)a3);
        return r < 0 ? -errno : r;
    case __NR_mmap2: {
        void *m = mmap(NULL, (size_t)a2, (int)a3, (int)a4, (int)a5, (off_t)a6 << 12);

        return m == MAP_FAILED ? -errno : (long)(uintptr_t)m;
    }
    case __NR_nanosleep: {
        struct timespec *want = (struct timespec *)(uintptr_t)a1;
        struct timespec ts;

        ts.tv_sec = want->tv_sec;
        ts.tv_nsec = want->tv_nsec;
        nanosleep(&ts, NULL);
        want->tv_sec = ts.tv_sec;
        want->tv_nsec = ts.tv_nsec;
        return 0;
    }
    case __NR_exit_group:
        exit((int)a1);
    default:
        return -38; /* -ENOSYS */
    }
}
#else
static long sys_call(long number, long a1, long a2, long a3, long a4, long a5, long a6)
{
    register long r7 __asm__("r7") = number;
    register long r0 __asm__("r0") = a1;
    register long r1 __asm__("r1") = a2;
    register long r2 __asm__("r2") = a3;
    register long r3 __asm__("r3") = a4;
    register long r4 __asm__("r4") = a5;
    register long r5 __asm__("r5") = a6;

    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r7), "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r5)
                     : "memory");
    return r0;
}
#endif

/* open() in the syscall form: the mode argument is only read with O_CREAT, and it has to be given
 * - the file this tool writes is read by a person afterwards. */
static long sys_open(const char *path, int flags)
{
    return sys_call(__NR_openat, AT_FDCWD, (long)path, flags, 0644, 0, 0);
}

static long sys_write(int fd, const void *buf, unsigned long len)
{
    return sys_call(__NR_write, fd, (long)buf, (long)len, 0, 0, 0);
}

static long sys_ioctl(int fd, unsigned long request, void *arg)
{
    return sys_call(__NR_ioctl, fd, (long)request, (long)arg, 0, 0, 0);
}

/* mmap2 takes the offset in pages, and ISP_mmap shifts vm_pgoff back into the physical address it
 * compares against its whitelist (camera_isp_D1.c:11275-11279), which is why the physical address is
 * passed shifted here rather than as a byte offset. */
static long sys_mmap_read(int fd, uint32_t phys, uint32_t length)
{
    return sys_call(__NR_mmap2, 0, (long)length, PROT_READ, MAP_SHARED, fd, (long)(phys >> 12));
}

static void sys_sleep_ms(uint32_t ms)
{
    struct timespec {
        long s;
        long ns;
    } ts;

    ts.s = 0;
    ts.ns = (long)ms * 1000000L;
    /* A signal shortens the sleep and leaves the remainder in ts, so a loop is the honest form. */
    while (sys_call(__NR_nanosleep, (long)&ts, 0, 0, 0, 0, 0) < 0 && ts.ns > 0)
        ;
}

static void sys_exit(int code) __attribute__((noreturn));

static void sys_exit(int code)
{
    sys_call(__NR_exit_group, code, 0, 0, 0, 0, 0);
    for (;;)
        ; /* exit_group does not return */
}

/* ------------------------------------------------------------------------------------------------
 * Output. One buffer, flushed when full; the tool writes a few hundred kilobytes per dump and does
 * not need printf.
 */
static int out_fd = 1;
static char out_buf[4096];
static unsigned out_len;
static int out_error;

static void flush(void)
{
    unsigned done = 0;

    while (done < out_len) {
        long r = sys_write(out_fd, out_buf + done, out_len - done);

        if (r <= 0) {
            out_error = 1;
            break;
        }
        done += (unsigned)r;
    }
    out_len = 0;
}

static void put_str(const char *s)
{
    for (; *s != '\0'; s++) {
        if (out_len == sizeof(out_buf))
            flush();
        out_buf[out_len++] = *s;
    }
}

static void put_dec(long v)
{
    char digits[24];
    int n = 0;

    if (v < 0) {
        put_str("-");
        v = -v;
    }
    do {
        digits[n++] = (char)('0' + (int)(v % 10));
        v /= 10;
    } while (v > 0 && n < (int)sizeof(digits));
    while (n > 0) {
        if (out_len == sizeof(out_buf))
            flush();
        out_buf[out_len++] = digits[--n];
    }
}

/* Fixed-width lowercase hexadecimal, zero padded: 4 digits for an offset, 8 for a value, which is
 * what a reader of the dump expects and what src/program.c parses. */
static void put_hex(uint32_t v, int digits)
{
    static const char hex[] = "0123456789abcdef";

    for (int shift = (digits - 1) * 4; shift >= 0; shift -= 4) {
        if (out_len == sizeof(out_buf))
            flush();
        out_buf[out_len++] = hex[(v >> shift) & 0xfu];
    }
}

/* A line is never split across a flush: an aborted dump then ends on a whole line, and the loader
 * says the file is short rather than that one line is garbage. 21 characters is the longest form;
 * an address outside the aperture needs all eight of its digits to stay readable. */
#define LINE_CHARS 25u /* "0xNNNNNNNN 0xNNNNNNNN\n" */

static void put_line(uint32_t offset, uint32_t value)
{
    if (out_len + LINE_CHARS > sizeof(out_buf))
        flush();
    put_str("0x");
    put_hex(offset, offset > 0xFFFFu ? 8 : 4);
    put_str(" 0x");
    put_hex(value, 8);
    put_str("\n");
}

/* An error goes to stderr with the pending dump bytes dropped: the dump is over at this point, and
 * half a register line in the middle of a message would only confuse whoever reads it. */
static void message(const char *what, uint32_t offset, long err)
{
    out_fd = 2;
    out_len = 0;
    out_error = 0;
    put_str("isp-dump: ");
    put_str(what);
    if (offset != 0) {
        put_str(" at 0x");
        put_hex(offset, offset > 0xFFFFu ? 8 : 4);
    }
    put_str(": ");
    put_dec(err);
    put_str("\n");
    flush();
}

/* ------------------------------------------------------------------------------------------------
 * The ranges. The default set is deliberately not the whole aperture: a read of an address the ISP
 * does not decode is a bus error, and a bus error in the middle of a register read is a kernel oops
 * with a stock preview running underneath, so the tool reads only ranges some evidence says are
 * decoded:
 *
 *   isp     the ISP block itself, ISP_ADDR + 0..0x3FFF. The driver's own register definitions reach
 *           ISP_ADDR + 0xF308 (camera_isp_D1.c:328-343) and its own dumps read inside this block
 *           (ISP_DumpRegToProc, :11990-12034), including the pass-1 DMA registers at +0x3300.
 *   seninf  ISP_ADDR + 0x4000.., which is the SENINF window ISP_mmap hands out separately (:124,
 *           :11289). The extent below is the vendor's own seninf dump, gap-filled (:11989-12030).
 *   mipirx  the MIPI receiver config window (:128), first 16 registers: the kernel defines no field
 *           in it, so nothing says which of its addresses are decoded.
 */
enum source { FROM_IOCTL, FROM_MAP };

struct range {
    const char *name;
    enum source how;
    /* The base the offsets are printed as, and for a mapped range also the physical address to map:
     * a window offset in the 0x15000000 numbering for the aperture, a physical address for the
     * windows outside it. */
    uint32_t base;
    uint32_t start; /* byte offset from base, inclusive */
    uint32_t end;   /* byte offset from base, exclusive */
    const char *note;
};

static const struct range default_ranges[] = {
    {"isp", FROM_IOCTL, APERTURE_WINDOW_OFFSET, 0x0000, 0x4000,
     "the ISP block: module registers, TG, pass-1 DMA block"},
    {"seninf", FROM_IOCTL, APERTURE_WINDOW_OFFSET, 0x4000, 0x4c00,
     "the SENINF window, gap-filled over the vendor's own dump ranges"},
    {"mipirx-config", FROM_IOCTL, APERTURE_WINDOW_OFFSET, 0x8000, 0x8040,
     "the MIPI receiver config window, first 16 registers"},
};

/* Only with -x, and only read: these are outside the aperture, so they arrive through mmap. The two
 * addresses are the ones the driver itself reads in its own dump (camera_isp_D1.c:2583-2590). */
static const struct range analog_ranges[] = {
    {"mipi-analog-0", FROM_MAP, CAMERA_ISP_MMAP_MIPIRX_ANALOG_OFFSET, 0x0800, 0x0840,
     "MIPI receiver analog, the register the driver dumps"},
    {"mipi-analog-1", FROM_MAP, CAMERA_ISP_MMAP_MIPIRX_ANALOG_OFFSET, 0x0c00, 0x0c40,
     "MIPI receiver analog, the second register the driver dumps"},
};

/* Only with -a: everything src/program.c would accept, which is the aperture. */
static const struct range whole_aperture[] = {
    {"isp-all", FROM_IOCTL, APERTURE_WINDOW_OFFSET, 0x0000, APERTURE_SIZE,
     "the whole aperture; an undecoded address in here can fault the bus"},
};

struct batch_pair {
    uint32_t addr;
    uint32_t val;
};

static struct batch_pair pairs[BATCH];

/* Registers a read may clear, and which nothing in a program needs.
 *
 * The driver's interrupt handler reads each of these exactly once per interrupt and keeps the value in
 * software, and no ISP_WR32 to any of these addresses exists in the whole file (camera_isp_D1.c:9087
 * for the first read; the definitions are at :235-242, :249-251, :257, :262). A status register that
 * the driver only ever reads, with the interrupt going away afterwards, is a read-to-clear register -
 * that is the reading the source supports, not a fact it states. If it is right, reading one while the
 * stock stack streams swallows its pass-1-done or SOF interrupt and the stock HAL waits for a frame
 * that has already been reported. So they are left out unless -I asks for them, and a capture says so
 * in place of each line. dmesg.txt and interrupts.txt answer "does the interrupt arrive" without
 * touching a register. */
static const uint32_t may_clear_on_read[] = {
    0x404cu, /* ISP_REG_ADDR_INT_P1_ST */
    0x4054u, /* ISP_REG_ADDR_INT_P1_ST2 */
    0x405cu, /* ISP_REG_ADDR_INT_P1_ST_D */
    0x4064u, /* ISP_REG_ADDR_INT_P1_ST2_D */
    0x406cu, /* ISP_REG_ADDR_INT_P2_ST */
    0x4070u, /* ISP_REG_ADDR_INT_STATUSX */
    0x4074u, /* ISP_REG_ADDR_INT_STATUS2X */
    0x4078u, /* ISP_REG_ADDR_INT_STATUS3X */
    0x444cu, /* ISP_REG_ADDR_TG_INTER_ST */
    0x644cu, /* ISP_REG_ADDR_TG2_INTER_ST */
    0x8128u, /* ISP_REG_ADDR_SENINF1_INT */
    0x900cu, /* ISP_REG_ADDR_CAMSV_INT */
};

static int may_clear(uint32_t window_offset)
{
    for (unsigned i = 0; i < sizeof(may_clear_on_read) / sizeof(may_clear_on_read[0]); i++)
        if (may_clear_on_read[i] == window_offset)
            return 1;
    return 0;
}

/* Reads [start, end) of the range through ISP_READ_REGISTER, one line per register. The ioctl wants
 * the offset measured from the aperture base, which is 0x4000 in the numbering the lines carry
 * (ISP_ADDR - IMGSYS_BASE, camera_isp_D1.c:225). */
static int dump_through_ioctl(int fd, const struct range *r, int include_status)
{
    uint32_t window = r->base + r->start;
    uint32_t end = r->base + r->end;

    while (window < end) {
        uint32_t n = 0;
        struct camera_isp_reg_io io;
        long ret;

        if (!include_status && may_clear(window)) {
            put_str("# not read: 0x");
            put_hex(window, 4);
            put_str(" is a status register a read may clear (-I reads it anyway)\n");
            window += 4;
            continue;
        }
        while (n < BATCH && window + n * 4 < end &&
               (include_status || !may_clear(window + n * 4)))
            n++;
        for (uint32_t i = 0; i < n; i++) {
            pairs[i].addr = window + i * 4 - APERTURE_WINDOW_OFFSET;
            pairs[i].val = 0;
        }
        io.data = (uint32_t)(uintptr_t)pairs;
        io.count = n;
        ret = sys_ioctl(fd, CAMERA_ISP_IOCTL_READ_REG, &io);
        if (ret < 0) {
            message("read", window, ret);
            return -1;
        }
        for (uint32_t i = 0; i < n; i++)
            put_line(window + i * 4, pairs[i].val);
        window += n * 4;
    }
    return 0;
}

static int dump_through_map(int fd, const struct range *r)
{
    long m = sys_mmap_read(fd, r->base, CAMERA_ISP_MMAP_MIPIRX_ANALOG_SIZE);

    if (m < 0) {
        message("mmap", r->base, m);
        return -1;
    }
    for (uint32_t off = r->start; off < r->end; off += 4)
        put_line(r->base + off, *(volatile uint32_t *)(uintptr_t)((uint32_t)m + off));
    /* No munmap: the process exits after the last dump and the kernel drops the mapping with the
     * descriptor. */
    return 0;
}

static int dump_ranges(int fd, const struct range *ranges, unsigned count, int include_status)
{
    for (unsigned i = 0; i < count; i++) {
        const struct range *r = &ranges[i];

        put_str("# range ");
        put_str(r->name);
        put_str(" 0x");
        put_hex(r->base + r->start, 8);
        put_str("..0x");
        put_hex(r->base + r->end, 8);
        put_str(r->how == FROM_IOCTL ? " read-register" : " mapped");
        put_str(": ");
        put_str(r->note);
        put_str("\n");
        if (r->how == FROM_IOCTL) {
            if (dump_through_ioctl(fd, r, include_status) != 0)
                return -1;
        } else if (dump_through_map(fd, r) != 0) {
            return -1;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------------------------------------
 * One file per dump when -n is above one, so every file stays loadable by src/program.c and a
 * frame-to-frame comparison is a diff of two files.
 */
static char path_buf[512];

static const char *dump_path(const char *prefix, int index, int total)
{
    unsigned n = 0;

    if (prefix == NULL)
        return NULL;
    while (prefix[n] != '\0' && n + 16 < sizeof(path_buf) - 1) {
        path_buf[n] = prefix[n];
        n++;
    }
    if (total > 1) {
        path_buf[n++] = '.';
        path_buf[n++] = (char)('0' + index / 10);
        path_buf[n++] = (char)('0' + index % 10);
        path_buf[n++] = '.';
        path_buf[n++] = 't';
        path_buf[n++] = 'x';
        path_buf[n++] = 't';
    }
    path_buf[n] = '\0';
    return path_buf;
}

static void usage(void)
{
    static const char text[] =
        "usage: isp-dump [-n COUNT] [-i MILLISECONDS] [-o FILE] [-x] [-a] [-I]\n"
        "  reads the camera ISP registers through " CAMERA_ISP_DEV " and prints them in the\n"
        "  format components/camera/src/program.c loads; it never writes a register.\n"
        "  -n COUNT   take COUNT dumps, default 1, at most 99\n"
        "  -i MS      MILLISECONDS between dumps, default 33 (one frame at 30 fps)\n"
        "  -o FILE    output file, default stdout; with -n above 1 the dumps are FILE.01.txt..\n"
        "  -x         also read the MIPI receiver analog window (mmap, read only)\n"
        "  -a         read the whole aperture the program loader accepts\n"
        "  -I         also read the interrupt status registers, which a read may clear: only run this\n"
        "             with no preview running, or accept a lost frame in the one that is\n"
        "  -h         this text\n";

    put_str(text);
    flush();
}

static int parse_int(const char *s, long *out)
{
    long v = 0;

    if (s == NULL || *s == '\0')
        return -1;
    for (; *s != '\0'; s++) {
        if (*s < '0' || *s > '9')
            return -1;
        v = v * 10 + (*s - '0');
        if (v > 1000000)
            return -1;
    }
    *out = v;
    return 0;
}

static int is_arg(const char *a, const char *s)
{
    while (*a != '\0' && *s != '\0') {
        if (*a != *s)
            return 0;
        a++;
        s++;
    }
    return *a == *s;
}

/* Called from the entry point below, so the compiler must not drop it as unused. */
static int run(long argc, char **argv) __attribute__((used));

/* A dump that failed is removed rather than left behind: an empty file is a valid program for
 * src/program.c, and a program with no writes would start a pipe that is configured for nothing. */
static void discard(const char *path)
{
    if (path != NULL)
        sys_call(__NR_unlinkat, AT_FDCWD, (long)path, 0, 0, 0, 0);
}

#ifdef MTKOSS_TEST_EMU
/* The test build is meant to be loaded and run like every other test binary, so it enters through
 * main and libc instead of owning the process. */
int main(int argc, char **argv)
{
    return run(argc, argv);
}
#else
/* The entry point: the kernel hands argc and argv on the stack, and there is no libc here to give
 * us main(). A naked function keeps the compiler from moving sp before the arguments are read. */
__attribute__((naked)) void _start(void)
{
    __asm__ volatile("mov r0, sp\n"
                     "ldr r1, [r0]\n"
                     "add r2, r0, #4\n"
                     "mov r0, r1\n"
                     "mov r1, r2\n"
                     "bl run\n"
                     "mov r7, #248\n" /* exit_group, if run ever returns */
                     "svc #0\n");
}
#endif

static int run(long argc, char **argv)
{
    long dumps = 1;
    long interval_ms = 33;
    const char *out_prefix = NULL;
    int wide = 0;
    int whole = 0;
    int include_status = 0;
    int fd;

    for (long i = 1; i < argc; i++) {
        const char *a = argv[i];

        if (is_arg(a, "-h") || is_arg(a, "--help")) {
            out_fd = 1;
            out_len = 0;
            usage();
            sys_exit(0);
        } else if (is_arg(a, "-n")) {
            if (i + 1 >= argc || parse_int(argv[++i], &dumps) != 0 || dumps < 1 || dumps > 99)
                goto bad_args;
        } else if (is_arg(a, "-i")) {
            if (i + 1 >= argc || parse_int(argv[++i], &interval_ms) != 0)
                goto bad_args;
        } else if (is_arg(a, "-o")) {
            if (i + 1 >= argc)
                goto bad_args;
            out_prefix = argv[++i];
        } else if (is_arg(a, "-x")) {
            wide = 1;
        } else if (is_arg(a, "-a")) {
            whole = 1;
        } else if (is_arg(a, "-I")) {
            include_status = 1;
        } else {
            goto bad_args;
        }
    }
    if (dumps > 1 && out_prefix == NULL)
        goto bad_args;

    /* Read only on purpose: a read-only descriptor is enough for ISP_open, which counts users and
     * takes a clock reference (camera_isp_D1.c:10947-11095). */
    fd = (int)sys_open(dev_path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        message("cannot open " CAMERA_ISP_DEV, 0, fd);
        sys_exit(2);
    }

    for (long d = 1; d <= dumps; d++) {
        const char *path = dump_path(out_prefix, (int)d, (int)dumps);

        out_fd = 1;
        out_len = 0;
        out_error = 0;
        if (path != NULL) {
            long f = sys_open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC);

            if (f < 0) {
                message("cannot write", 0, f);
                sys_exit(2);
            }
            out_fd = (int)f;
        }
        put_str("# isp-dump, dump ");
        put_dec(d);
        put_str(" of ");
        put_dec(dumps);
        put_str("; offsets in the 0x");
        put_hex(CAMERA_ISP_MMAP_REGS_OFFSET, 8);
        put_str(" numbering src/program.c applies, read through ISP_READ_REGISTER, nothing written\n");
        put_str("# format: \"offset value\" in hex, comments after '#'; a line outside the ISP\n");
        put_str("# aperture is a physical address and the loader drops it\n");

        if (whole ? dump_ranges(fd, whole_aperture, 1, include_status) != 0
                  : dump_ranges(fd, default_ranges,
                                (unsigned)(sizeof(default_ranges) / sizeof(default_ranges[0])),
                                include_status) != 0) {
            flush();
            discard(path);
            sys_exit(3);
        }
        if (wide && dump_ranges(fd, analog_ranges,
                                (unsigned)(sizeof(analog_ranges) / sizeof(analog_ranges[0])), 1) !=
                        0) {
            flush();
            discard(path);
            sys_exit(3);
        }
        put_str("# end of dump\n");
        flush();
        if (out_error) {
            message("write failed", 0, -1);
            discard(path);
            sys_exit(3);
        }
        if (path != NULL)
            sys_call(__NR_close, out_fd, 0, 0, 0, 0, 0);
        if (d < dumps)
            sys_sleep_ms((uint32_t)interval_ms);
    }
    sys_call(__NR_close, fd, 0, 0, 0, 0, 0);
    sys_exit(0);

bad_args:
    out_fd = 2;
    out_len = 0;
    usage();
    sys_exit(2);
}
