// SPDX-License-Identifier: Apache-2.0
/*
 * Argument spy for the libmtk_drvb entry points (components/drvb tests).
 *
 * LD_PRELOAD interposer for sec_drv_base_check and sec_drv_info_update: logs
 * the four argument registers of every call, then chains to the real
 * definition (RTLD_NEXT, i.e. the stock libmtk_drvb.so) so the caller's
 * behavior is unchanged.  Used to learn what the real users of the library
 * (ccci_mdinit, mobile_log_d, the codec libraries) actually pass.
 *
 * The log goes to the file named by DRVB_SPY_LOG, or stdout when unset.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

typedef unsigned int (*fn4_t)(unsigned int, unsigned int, unsigned int,
                              unsigned int);

static int g_logfd = -2;

static void spy_log(const char* func, unsigned int a0, unsigned int a1,
                    unsigned int a2, unsigned int a3) {
    char buf[256];
    int n;

    if (g_logfd == -2) {
        const char* p = getenv("DRVB_SPY_LOG");
        g_logfd = p ? open(p, O_WRONLY | O_CREAT | O_APPEND, 0644) : 1;
        if (g_logfd < 0) g_logfd = 1;
    }
    n = snprintf(buf, sizeof(buf), "SPY %s(0x%08x, 0x%08x, 0x%08x, 0x%08x)\n",
                 func, a0, a1, a2, a3);
    if (n > 0) write(g_logfd, buf, n);
}

/* Hexdump memory behind an argument when it looks like a mapped guest
 * pointer (qemu-arm loads the guest at 0x40000000 and up). */
static void spy_dump(const char* tag, unsigned int addr, int len) {
    char buf[520];
    int n = 0, i;
    unsigned char* p = (unsigned char*)(uintptr_t)addr;

    if (addr < 0x40000000 || addr >= 0xc0000000) return;
    n += snprintf(buf + n, sizeof(buf) - n, "SPY %s @0x%08x: ", tag, addr);
    for (i = 0; i < len && n < (int)sizeof(buf) - 4; i++)
        n += snprintf(buf + n, sizeof(buf) - n, "%02x", p[i]);
    n += snprintf(buf + n, sizeof(buf) - n, "\n");
    write(g_logfd, buf, n);
}

unsigned int sec_drv_base_check(unsigned int a0, unsigned int a1,
                                 unsigned int a2, unsigned int a3) {
    static fn4_t real;
    unsigned int ret;
    if (!real) real = (fn4_t)dlsym(RTLD_NEXT, "sec_drv_base_check");
    spy_log("sec_drv_base_check", a0, a1, a2, a3);
    spy_dump("in.a1", a1, 96);
    spy_dump("in.a3", a3, 96);
    if (real) ret = real(a0, a1, a2, a3);
    else ret = 0;
    spy_dump("out.a1", a1, 96);
    spy_dump("out.a3", a3, 96);
    {
        char buf[64];
        int n = snprintf(buf, sizeof(buf), "SPY ret=0x%08x\n", ret);
        if (n > 0) write(g_logfd, buf, n);
    }
    return ret;
}

unsigned int sec_drv_info_update(unsigned int a0, unsigned int a1,
                                 unsigned int a2, unsigned int a3) {
    static fn4_t real;
    if (!real) real = (fn4_t)dlsym(RTLD_NEXT, "sec_drv_info_update");
    spy_log("sec_drv_info_update", a0, a1, a2, a3);
    if (real) return real(a0, a1, a2, a3);
    return 0;
}
