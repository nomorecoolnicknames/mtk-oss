// SPDX-License-Identifier: Apache-2.0
/*
 * Driver for the stateful gralloc scenarios: xproc, cache, errors and free.
 * Each scenario prints compareable answers, handle words and syscall logs.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <hardware/gralloc.h>
#include <hardware/hardware.h>
#include <link.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include "graphics_abi.h"

#define HANDLE_BYTES 152
#define HANDLE_WORDS (HANDLE_BYTES / 4)

/* Handle byte offsets used by the tests. */
#define H_OFF_BASE 80
#define H_OFF_LOCK_USAGE 92
#define H_OFF_OFFSET 112

static int hword(const void* h, int off) {
    int v;
    memcpy(&v, (const char*)h + off, 4);
    return v;
}

typedef int (*emu_owns_word_t)(unsigned int);
typedef int (*emu_buffer_real_fd_t)(int);
typedef int (*emu_adopt_t)(int);
typedef void (*emu_mark_t)(const char*);

static emu_owns_word_t emu_owns;
static emu_buffer_real_fd_t emu_real_fd;
static emu_adopt_t emu_adopt;
static emu_mark_t emu_mark;

static struct { uintptr_t lo, hi; } g_obj[256];
static int g_nobj;

static int phdr_cb(struct dl_phdr_info* info, size_t size, void* data) {
    uintptr_t base = (uintptr_t)info->dlpi_addr;
    (void)size;
    (void)data;
    for (int i = 0; i < info->dlpi_phnum && g_nobj < 256; i++) {
        if (info->dlpi_phdr[i].p_type != PT_LOAD) continue;
        g_obj[g_nobj].lo = base + info->dlpi_phdr[i].p_vaddr;
        g_obj[g_nobj].hi = g_obj[g_nobj].lo + info->dlpi_phdr[i].p_memsz;
        g_nobj++;
    }
    return 0;
}

static void scan_objects(void) {
    g_nobj = 0;
    dl_iterate_phdr(phdr_cb, 0);
}

static void tag_word(unsigned int w, char* out, size_t n) {
    if (w == 0) {
        snprintf(out, n, "0");
        return;
    }
    if (w == (unsigned)getpid()) {
        snprintf(out, n, "PID");
        return;
    }
    for (int i = 0; i < g_nobj; i++)
        if (w >= g_obj[i].lo && w < g_obj[i].hi) {
            snprintf(out, n, "PTR");
            return;
        }
    if (emu_owns && w && emu_owns(w)) {
        snprintf(out, n, "MAP");
        return;
    }
    snprintf(out, n, "%08x", w);
}

static void dump_words(const char* tag, const void* p, int nwords) {
    const unsigned* w = p;
    char b[16];
    printf("%s", tag);
    for (int i = 0; i < nwords; i++) {
        tag_word(w[i], b, sizeof(b));
        printf(" %s", b);
    }
    printf("\n");
}

/* same as dump_words, into a buffer, for the child's report */
static size_t snprint_words(char* dst, size_t cap, const char* tag, const void* p, int nwords) {
    const unsigned* w = p;
    char b[16];
    size_t o = (size_t)snprintf(dst, cap, "%s", tag);
    for (int i = 0; i < nwords && o + 20 < cap; i++) {
        tag_word(w[i], b, sizeof(b));
        o += (size_t)snprintf(dst + o, cap - o, " %s", b);
    }
    if (o + 2 < cap) o += (size_t)snprintf(dst + o, cap - o, "\n");
    return o;
}

/* ---- module loading ---------------------------------------------------- */
static gralloc_module_t* g_mod;
static alloc_device_t* g_dev;

static int load_module(const char* path) {
    void* h = dlopen(path, RTLD_NOW);
    scan_objects();
    if (!h) {
        printf("dlopen %s FAILED %s\n", path, dlerror());
        return -1;
    }
    hw_module_t* m = dlsym(h, "HAL_MODULE_INFO_SYM");
    if (!m) m = dlsym(h, "HMI");
    if (!m) {
        printf("no module symbol\n");
        return -1;
    }
    g_mod = (gralloc_module_t*)m;
    hw_device_t* d = 0;
    if (g_mod->common.methods->open(&g_mod->common, GRALLOC_HARDWARE_GPU0, &d) || !d) {
        printf("open gpu0 failed\n");
        return -1;
    }
    g_dev = (alloc_device_t*)d;
    return 0;
}

static int alloc_one(int w, int h, int fmt, int usage, gfx_private_handle_t** out_handle,
                     int* out_stride) {
    buffer_handle_t bh = 0;
    int st = -1;
    int r = g_dev->alloc(g_dev, w, h, fmt, usage, &bh, &st);
    *out_handle = (gfx_private_handle_t*)bh;
    *out_stride = st;
    return r;
}

/* ---- xproc ------------------------------------------------------------- */
static int send_handle(int sock, const void* bytes, int fd) {
    struct msghdr msg;
    struct iovec iov;
    char cbuf[CMSG_SPACE(sizeof(int))];
    struct cmsghdr* cmsg;

    memset(&msg, 0, sizeof(msg));
    iov.iov_base = (void*)bytes;
    iov.iov_len = HANDLE_BYTES;
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;
    if (fd >= 0) {
        msg.msg_control = cbuf;
        msg.msg_controllen = sizeof(cbuf);
        cmsg = CMSG_FIRSTHDR(&msg);
        cmsg->cmsg_level = SOL_SOCKET;
        cmsg->cmsg_type = SCM_RIGHTS;
        cmsg->cmsg_len = CMSG_LEN(sizeof(int));
        memcpy(CMSG_DATA(cmsg), &fd, sizeof(int));
    }
    return sendmsg(sock, &msg, 0);
}

static int recv_handle(int sock, void* bytes, int* fd) {
    struct msghdr msg;
    struct iovec iov;
    char cbuf[CMSG_SPACE(sizeof(int))];

    memset(&msg, 0, sizeof(msg));
    iov.iov_base = bytes;
    iov.iov_len = HANDLE_BYTES;
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;
    msg.msg_control = cbuf;
    msg.msg_controllen = sizeof(cbuf);
    if (recvmsg(sock, &msg, 0) != HANDLE_BYTES) return -1;
    *fd = -1;
    for (struct cmsghdr* c = CMSG_FIRSTHDR(&msg); c; c = CMSG_NXTHDR(&msg, c))
        if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS)
            memcpy(fd, CMSG_DATA(c), sizeof(int));
    return 0;
}

/* The second process: has the descriptor and the 152 bytes, nothing else. */
static int child_xproc(const char* gar, int sock) {
    unsigned char bytes[HANDLE_BYTES];
    gfx_private_handle_t* h;
    int fd = -1, stride = 0, r;
    char out[4096];
    size_t o = 0;
    void* vaddr = 0;

    if (recv_handle(sock, bytes, &fd)) {
        printf("child: recvmsg failed\n");
        return 1;
    }
    if (emu_adopt) emu_adopt(fd);
    if (load_module(gar)) return 1;
    /* The receiving side rebuilds the handle with its own fd number. */
    h = malloc(HANDLE_BYTES);
    memcpy(h, bytes, HANDLE_BYTES);
    h->fd = fd;

    o += (size_t)snprintf(out + o, sizeof(out) - o, "child fd=%s\n",
                          fd >= 0 ? "received" : "missing");
    o += (size_t)snprintf(out + o, sizeof(out) - o, "child handle as received\n");
    {
        /* Two words still describe the allocating process: base is its
         * mapping and pid is its pid. This process cannot use either, and both
         * differ on every run, so they are printed as tokens here. */
        int base = h->base, pid = h->pid;
        int base_own = base && emu_owns && emu_owns((unsigned)base);
        h->base = 0;
        h->pid = 0;
        o += snprint_words(out + o, sizeof(out) - o, "  H", h, HANDLE_WORDS);
        h->base = base;
        h->pid = pid;
        o += (size_t)snprintf(out + o, sizeof(out) - o, "child received base=%s pid=%s\n",
                              base ? (base_own ? "own" : "foreign") : "null",
                              pid == (int)getppid() ? "sender" : (pid ? "other" : "null"));
    }

    r = g_mod->registerBuffer(g_mod, (buffer_handle_t)h);
    o += (size_t)snprintf(out + o, sizeof(out) - o, "child register ret=%d\n", r);
    o += snprint_words(out + o, sizeof(out) - o, "  H", h, HANDLE_WORDS);

    r = g_mod->lock(g_mod, (buffer_handle_t)h, 0x33, 0, 0, 64, 64, &vaddr);
    o += (size_t)snprintf(
            out + o, sizeof(out) - o, "child lock ret=%d vaddr=%s is_base=%d first_byte=%02x\n", r,
            vaddr ? "set" : "null", vaddr && (unsigned)(uintptr_t)vaddr == (unsigned)h->base,
            vaddr ? (unsigned)((unsigned char*)vaddr)[0] : 0);
    if (vaddr) memcpy((unsigned char*)vaddr + 64, "CHILD", 5);
    r = g_mod->unlock(g_mod, (buffer_handle_t)h);
    o += (size_t)snprintf(out + o, sizeof(out) - o, "child unlock ret=%d\n", r);
    o += snprint_words(out + o, sizeof(out) - o, "  H", h, HANDLE_WORDS);

    r = g_mod->unregisterBuffer(g_mod, (buffer_handle_t)h);
    o += (size_t)snprintf(out + o, sizeof(out) - o, "child unregister ret=%d\n", r);
    o += snprint_words(out + o, sizeof(out) - o, "  H", h, HANDLE_WORDS);

    vaddr = (void*)0xdeadbeef;
    r = g_mod->lock(g_mod, (buffer_handle_t)h, 0x33, 0, 0, 64, 64, &vaddr);
    o += (size_t)snprintf(out + o, sizeof(out) - o, "child lock after unregister ret=%d vaddr=%s\n",
                          r, vaddr ? "set" : "null");
    free(h);
    (void)send(sock, out, o, 0);
    return 0;
}

static int scenario_xproc(const char* gar, const char* self) {
    gfx_private_handle_t* h = 0;
    int stride = 0, sp[2], st = 0, r;
    char buf[4096];
    ssize_t n;
    pid_t pid;

    if (load_module(gar)) return 1;
    r = alloc_one(240, 320, 1, 0x33, &h, &stride);
    printf("parent alloc ret=%d stride=%d\n", r, stride);
    if (r) return 1;
    memcpy((void*)(uintptr_t)h->base, "PARENT", 7);
    if (socketpair(AF_UNIX, SOCK_DGRAM, 0, sp)) {
        printf("socketpair failed\n");
        return 1;
    }
    /* a child that dies before it reports must not hang the run */
    {
        struct timeval tv = {10, 0};
        setsockopt(sp[0], SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    }
    pid = fork();
    if (pid == 0) {
        char fdbuf[16];
        close(sp[0]);
        snprintf(fdbuf, sizeof(fdbuf), "%d", sp[1]);
        execl(self, self, "child-xproc", gar, fdbuf, (char*)0);
        _exit(127);
    }
    close(sp[1]);
    {
        int fd = emu_real_fd ? emu_real_fd(h->fd) : -1;
        printf("parent sends handle bytes=%d real_fd=%s\n", HANDLE_BYTES, fd >= 0 ? "yes" : "no");
        if (send_handle(sp[0], h, fd) < 0) printf("parent send failed\n");
    }
    n = recv(sp[0], buf, sizeof(buf) - 1, 0);
    if (n > 0) {
        buf[n] = 0;
        printf("%s", buf);
    } else {
        printf("parent: no report from the child\n");
    }
    waitpid(pid, &st, 0);
    printf("child status=0x%x\n", st);
    printf("parent buffer after the child wrote: %.5s at 0, %.5s at 64\n",
           (char*)(uintptr_t)h->base, (char*)(uintptr_t)h->base + 64);
    printf("parent free ret=%d\n", g_dev->free(g_dev, (buffer_handle_t)h));
    return 0;
}

/* ---- cache ------------------------------------------------------------- */
static void one_lock_cycle(const char* what, int w, int h, int fmt, int alloc_usage, int lock_usage,
                           int twice, int ycbcr) {
    gfx_private_handle_t* bh = 0;
    int stride = 0, r, lr, ur;
    buffer_handle_t handle;

    if (emu_mark) emu_mark(what);
    r = alloc_one(w, h, fmt, alloc_usage, &bh, &stride);
    handle = (buffer_handle_t)bh;
    printf("cache %s alloc fmt=0x%x usage=0x%x ret=%d stride=%d base=%s\n", what, fmt, alloc_usage,
           r, stride, bh && bh->base ? "mapped" : "unmapped");
    if (r) return;
    for (int i = 0; i < (twice ? 2 : 1); i++) {
        if (ycbcr) {
            struct android_ycbcr y;
            memset(&y, 0, sizeof(y));
            lr = g_mod->lock_ycbcr(g_mod, handle, lock_usage, 0, 0, w, h, &y);
            printf("  ycbcr lock usage=0x%x ret=%d y=%s ystride=%zu cstride=%zu step=%zu "
                   "cb=%s cr=%s\n",
                   lock_usage, lr, y.y ? "set" : "null", y.ystride, y.cstride, y.chroma_step,
                   y.cb ? "set" : "null", y.cr ? "set" : "null");
        } else {
            void* vaddr = (void*)0xdeadbeef;
            lr = g_mod->lock(g_mod, handle, lock_usage, 0, 0, w, h, &vaddr);
            printf("  lock usage=0x%x ret=%d vaddr=%s eq_base=%d\n", lock_usage, lr,
                   vaddr && vaddr != (void*)0xdeadbeef ? "set" : "null",
                   bh->base && (unsigned)(uintptr_t)vaddr == (unsigned)bh->base);
        }
        ur = g_mod->unlock(g_mod, handle);
        printf("  unlock ret=%d lock_usage_field=0x%x\n", ur, hword(bh, H_OFF_LOCK_USAGE));
    }
    printf("  free ret=%d\n", g_dev->free(g_dev, handle));
}

static int scenario_cache(const char* gar) {
    static const int alloc_usages[] = {0x0, 0x33, 0x30, 0x03, 0x4000, 0x4000 | 0x30, 0x100};
    static const int lock_usages[] = {0x0, 0x01, 0x03, 0x30, 0x33, 0x02};

    if (load_module(gar)) return 1;
    printf("module lock=%s unlock=%s lock_ycbcr=%s\n", g_mod->lock ? "set" : "null",
           g_mod->unlock ? "set" : "null", g_mod->lock_ycbcr ? "set" : "null");
    for (unsigned i = 0; i < sizeof(alloc_usages) / sizeof(alloc_usages[0]); i++)
        for (unsigned j = 0; j < sizeof(lock_usages) / sizeof(lock_usages[0]); j++) {
            char tag[32];
            snprintf(tag, sizeof(tag), "rgba[%u,%u]", i, j);
            one_lock_cycle(tag, 64, 64, 1, alloc_usages[i], lock_usages[j], 0, 0);
        }
    /* twice: the lock usage field is never cleared, so the second unlock of a
     * buffer that was locked for writing must behave like the first one */
    one_lock_cycle("twice", 64, 64, 1, 0x0, 0x30, 1, 0);
    one_lock_cycle("twice-protected", 64, 64, 1, 0x4000, 0x30, 1, 0);
    /* YUV through lock_ycbcr, unmapped and mapped */
    one_lock_cycle("yv12", 64, 64, 0x32315659, 0x0, 0x33, 1, 1);
    one_lock_cycle("yv12-prot", 64, 64, 0x32315659, 0x4000, 0x33, 1, 1);
    one_lock_cycle("nv21", 64, 64, 0x11, 0x0, 0x33, 0, 1);
    one_lock_cycle("yuv420", 64, 64, 0x23, 0x0, 0x33, 0, 1);
    one_lock_cycle("yuyv", 64, 64, 0x10c, 0x0, 0x33, 0, 1);
    one_lock_cycle("rgba-ycbcr", 64, 64, 1, 0x0, 0x33, 0, 1);
    return 0;
}

/* ---- errors ------------------------------------------------------------ */
static void craft(gfx_private_handle_t* h, int heap_flags, int fd) {
    memset(h, 0, HANDLE_BYTES);
    h->version = 12;
    h->num_fds = 1;
    h->num_ints = 34;
    h->magic = 0x3141592;
    h->fd = fd;
    h->ion_handle = 0;
    h->heap_flags = heap_flags;
    h->usage = 0x33;
    h->format = 1;
    h->width = 64;
    h->height = 64;
    h->stride = 64;
    h->byte_stride = 256;
    h->size = 64 * 64 * 4;
    h->size_2 = h->size;
    h->pid = (int)getpid();
}

static void probe_entry(const char* name, gfx_private_handle_t* h) {
    void* vaddr = 0;
    int rr, lr, ur, urr;
    struct android_ycbcr y;

    rr = h ? g_mod->registerBuffer(g_mod, (buffer_handle_t)h) : -999;
    lr = g_mod->lock(g_mod, (buffer_handle_t)h, 0x33, 0, 0, 64, 64, &vaddr);
    memset(&y, 0, sizeof(y));
    ur = g_mod->lock_ycbcr ? g_mod->lock_ycbcr(g_mod, (buffer_handle_t)h, 0x33, 0, 0, 64, 64, &y)
                           : -999;
    urr = g_mod->unlock(g_mod, (buffer_handle_t)h);
    printf("  %-22s register=%d lock=%d lock_ycbcr=%d unlock=%d vaddr=%s\n", name, rr, lr, ur, urr,
           vaddr ? "set" : "null");
    if (h)
        printf("  %-22s unregister=%d\n", "", g_mod->unregisterBuffer(g_mod, (buffer_handle_t)h));
}

static int scenario_errors(const char* gar) {
    gfx_private_handle_t *live = 0, crafted;
    int stride = 0, r;

    if (load_module(gar)) return 1;
    printf("method table: register=%s unregister=%s lock=%s unlock=%s perform=%s "
           "lock_ycbcr=%s lockAsync=%s unlockAsync=%s lockAsync_ycbcr=%s\n",
           g_mod->registerBuffer ? "set" : "null", g_mod->unregisterBuffer ? "set" : "null",
           g_mod->lock ? "set" : "null", g_mod->unlock ? "set" : "null",
           g_mod->perform ? "set" : "null", g_mod->lock_ycbcr ? "set" : "null",
           g_mod->lockAsync ? "set" : "null", g_mod->unlockAsync ? "set" : "null",
           g_mod->lockAsync_ycbcr ? "set" : "null");

    /*
     * The stock blob dereferences the handle while it logs a validation
     * failure (.text:0x2166: it prints h->version after the null check), so
     * every entry point given a NULL handle kills the process. Each of these
     * runs in a child: the parent prints the child's status, which is how the
     * difference shows up instead of taking the whole run down.
     */
    printf("NULL handles, one child each\n");
    for (int which = 0; which < 6; which++) {
        static const char* names[] = {"register", "unregister", "lock",
                                      "unlock",   "lock_ycbcr", "free"};
        pid_t pid = fork();
        if (pid == 0) {
            void* v;
            struct android_ycbcr y;
            int r = 0;
            memset(&y, 0, sizeof(y));
            switch (which) {
                case 0:
                    r = g_mod->registerBuffer(g_mod, 0);
                    break;
                case 1:
                    r = g_mod->unregisterBuffer(g_mod, 0);
                    break;
                case 2:
                    r = g_mod->lock(g_mod, 0, 0x33, 0, 0, 64, 64, &v);
                    break;
                case 3:
                    r = g_mod->unlock(g_mod, 0);
                    break;
                case 4:
                    r = g_mod->lock_ycbcr ? g_mod->lock_ycbcr(g_mod, 0, 0x33, 0, 0, 64, 64, &y)
                                          : -999;
                    break;
                case 5:
                    r = g_dev->free(g_dev, 0);
                    break;
            }
            printf("  %-12s NULL ret=%d\n", names[which], r);
            _exit(0);
        }
        {
            int st = 0;
            waitpid(pid, &st, 0);
            printf("  %-12s NULL child status=0x%x\n", names[which], st);
        }
    }

    printf("broken header fields, heap_flags=4 fd=-1 base=0\n");
    craft(&crafted, 4, -1);
    crafted.magic = 0x3141593;
    probe_entry("bad magic", &crafted);
    craft(&crafted, 4, -1);
    crafted.version = 11;
    probe_entry("bad version", &crafted);
    craft(&crafted, 4, -1);
    crafted.num_ints = 33;
    probe_entry("bad numInts", &crafted);
    craft(&crafted, 4, -1);
    crafted.num_fds = 0;
    probe_entry("bad numFds", &crafted);

    printf("heap_flags combinations, fd=-1 base=0\n");
    craft(&crafted, 0, -1);
    probe_entry("flags=0 unknown", &crafted);
    craft(&crafted, 1, -1);
    probe_entry("flags=1 framebuffer", &crafted);
    craft(&crafted, 2, -1);
    probe_entry("flags=2 ump", &crafted);
    craft(&crafted, 4, -1);
    probe_entry("flags=4 ion, bad fd", &crafted);
    craft(&crafted, 8, -1);
    probe_entry("flags=8 secure", &crafted);

    printf("a live buffer, then the same bytes with one field broken\n");
    r = alloc_one(64, 64, 1, 0x33, &live, &stride);
    printf("  alloc ret=%d stride=%d\n", r, stride);
    if (!r) {
        void* v = 0;
        printf("  lock(live)=%d vaddr=%s\n",
               g_mod->lock(g_mod, (buffer_handle_t)live, 0x33, 0, 0, 64, 64, &v),
               v ? "set" : "null");
        printf("  unlock(live)=%d\n", g_mod->unlock(g_mod, (buffer_handle_t)live));
        v = 0;
        printf("  lock(live, usage=0)=%d vaddr=%s\n",
               g_mod->lock(g_mod, (buffer_handle_t)live, 0, 0, 0, 64, 64, &v), v ? "set" : "null");
        printf("  free ret=%d\n", g_dev->free(g_dev, (buffer_handle_t)live));
    }

    printf("lock_ycbcr failures\n");
    {
        struct android_ycbcr y;
        gfx_private_handle_t* b = 0;

        r = alloc_one(64, 64, 0x11, 0x33, &b, &stride);
        printf("  nv21 alloc ret=%d\n", r);
        if (!r) {
            printf("  ycbcr=NULL -> %d\n",
                   g_mod->lock_ycbcr(g_mod, (buffer_handle_t)b, 0x33, 0, 0, 64, 64, 0));
            printf("  usage=0x33 -> %d\n",
                   g_mod->lock_ycbcr(g_mod, (buffer_handle_t)b, 0x33, 0, 0, 64, 64, &y));
            g_mod->unlock(g_mod, (buffer_handle_t)b);
            printf("  free ret=%d\n", g_dev->free(g_dev, (buffer_handle_t)b));
        }
    }
    return 0;
}

/* ---- free -------------------------------------------------------------- */
static int child_free(const char* gar, int sock) {
    unsigned char bytes[HANDLE_BYTES];
    char out[4096];
    size_t o = 0;
    int mode, r;

    if (load_module(gar)) return 1;
    /* mode 0 frees an unregistered handle, mode 1 after register and lock. */
    for (mode = 0; mode < 2; mode++) {
        gfx_private_handle_t* h;
        int fd = -1;
        void* vaddr = 0;
        int zeroed = 1;

        if (recv_handle(sock, bytes, &fd)) {
            o += (size_t)snprintf(out + o, sizeof(out) - o, "child mode=%d recv failed\n", mode);
            break;
        }
        if (emu_adopt) emu_adopt(fd);
        /* the handle the transport rebuilt in this process */
        h = malloc(HANDLE_BYTES);
        memcpy(h, bytes, HANDLE_BYTES);
        h->fd = fd;
        o += (size_t)snprintf(out + o, sizeof(out) - o, "child mode=%d base=%s\n", mode,
                              h->base ? "set" : "null");
        if (mode) {
            r = g_mod->registerBuffer(g_mod, (buffer_handle_t)h);
            o += (size_t)snprintf(out + o, sizeof(out) - o, "child register ret=%d\n", r);
            r = g_mod->lock(g_mod, (buffer_handle_t)h, 0x33, 0, 0, 64, 64, &vaddr);
            o += (size_t)snprintf(out + o, sizeof(out) - o, "child lock ret=%d vaddr=%s\n", r,
                                  vaddr ? "set" : "null");
            g_mod->unlock(g_mod, (buffer_handle_t)h);
        }
        r = g_dev->free(g_dev, (buffer_handle_t)h);
        o += (size_t)snprintf(out + o, sizeof(out) - o, "child free mode=%d ret=%d\n", mode, r);
        /* The stock zeroes the handle before releasing it; check the tail. */
        for (int i = 16; i < HANDLE_BYTES; i++)
            if (((unsigned char*)h)[i]) zeroed = 0;
        o += (size_t)snprintf(out + o, sizeof(out) - o, "child mode=%d handle zeroed=%s\n", mode,
                              zeroed ? "yes" : "no");
        /* the device's free() took ownership of the handle: nothing to do */
    }
    (void)send(sock, out, o, 0);
    return 0;
}

static int scenario_free(const char* gar, const char* self) {
    gfx_private_handle_t* h = 0;
    int stride = 0, sp[2], st = 0, r, fd;
    char buf[4096];
    ssize_t n;
    pid_t pid;

    if (load_module(gar)) return 1;
    r = alloc_one(64, 64, 1, 0x33, &h, &stride);
    printf("parent alloc ret=%d stride=%d\n", r, stride);
    if (r) return 1;
    if (socketpair(AF_UNIX, SOCK_DGRAM, 0, sp)) return 1;
    {
        struct timeval tv = {10, 0};
        setsockopt(sp[0], SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    }
    pid = fork();
    if (pid == 0) {
        char fdbuf[16];
        close(sp[0]);
        snprintf(fdbuf, sizeof(fdbuf), "%d", sp[1]);
        execl(self, self, "child-free", gar, fdbuf, (char*)0);
        _exit(127);
    }
    close(sp[1]);
    fd = emu_real_fd ? emu_real_fd(h->fd) : -1;
    printf("parent sends handle twice, real_fd=%s\n", fd >= 0 ? "yes" : "no");
    /* both rounds get the same buffer; the child takes its own duplicate of the
     * descriptor from the socket, so the parent's copy stays open */
    send_handle(sp[0], h, fd);
    send_handle(sp[0], h, fd);
    n = recv(sp[0], buf, sizeof(buf) - 1, 0);
    if (n > 0) {
        buf[n] = 0;
        printf("%s", buf);
    } else {
        printf("parent: no report from the child\n");
    }
    waitpid(pid, &st, 0);
    printf("child status=0x%x\n", st);
    printf("parent free ret=%d\n", g_dev->free(g_dev, (buffer_handle_t)h));
    return 0;
}

static int scenario_layout(const char* path) {
    int stride;

    if (load_module(path)) return 1;

    /* The layout query (SPEC.md section 10): the stock answers -22, the
     * replacement the offsets a CPU lock gives, and leaves the lock state alone. */
    {
        static const int fmts[] = {0x11, 0x32315659, 0x32315669};
        for (unsigned k = 0; k < sizeof(fmts) / sizeof(fmts[0]); k++) {
            struct android_ycbcr q, y;
            gfx_private_handle_t* b = 0;
            int rq, rl, before, after;
            if (alloc_one(640, 480, fmts[k], 0x33, &b, &stride)) continue;
            memset(&q, 0xff, sizeof(q));
            memset(&y, 0, sizeof(y));
            rl = g_mod->lock_ycbcr(g_mod, (buffer_handle_t)b, 0x33, 0, 0, 640, 480, &y);
            before = hword(b, H_OFF_LOCK_USAGE);
            rq = g_mod->lock_ycbcr(g_mod, (buffer_handle_t)b, 0, 0, 0, 0, 0, &q);
            after = hword(b, H_OFF_LOCK_USAGE);
            printf("LAYOUT fmt=0x%x query=%d", fmts[k], rq);
            if (!rq)
                printf(" y=%zu cb=%zu cr=%zu stride=%zu/%zu same=%d kept=%d", (size_t)q.y,
                       (size_t)q.cb, (size_t)q.cr, q.ystride, q.cstride,
                       !rl && (char*)y.cb - (char*)y.y == (ptrdiff_t)(size_t)q.cb &&
                               (char*)y.cr - (char*)y.y == (ptrdiff_t)(size_t)q.cr &&
                               y.ystride == q.ystride && y.cstride == q.cstride &&
                               y.chroma_step == q.chroma_step,
                       before == after);
            printf("\n");
            g_mod->unlock(g_mod, (buffer_handle_t)b);
            g_dev->free(g_dev, (buffer_handle_t)b);
        }
    }
    return 0;
}

int main(int argc, char** argv) {
    setvbuf(stdout, 0, _IONBF, 0);
    emu_owns = (emu_owns_word_t)dlsym(RTLD_DEFAULT, "emu_owns_word");
    emu_real_fd = (emu_buffer_real_fd_t)dlsym(RTLD_DEFAULT, "emu_buffer_real_fd");
    emu_adopt = (emu_adopt_t)dlsym(RTLD_DEFAULT, "emu_adopt_buffer_fd");
    emu_mark = (emu_mark_t)dlsym(RTLD_DEFAULT, "emu_mark");
    scan_objects();

    if (argc < 3) {
        printf("usage: %s <scenario> <gralloc.so> [args]\n", argv[0]);
        return 1;
    }
    if (!strcmp(argv[1], "child-xproc")) return child_xproc(argv[2], atoi(argv[3]));
    if (!strcmp(argv[1], "child-free")) return child_free(argv[2], atoi(argv[3]));
    if (!strcmp(argv[1], "xproc")) return scenario_xproc(argv[2], argv[0]);
    if (!strcmp(argv[1], "cache")) return scenario_cache(argv[2]);
    if (!strcmp(argv[1], "errors")) return scenario_errors(argv[2]);
    if (!strcmp(argv[1], "layout")) return scenario_layout(argv[2]);
    if (!strcmp(argv[1], "free")) return scenario_free(argv[2], argv[0]);
    printf("unknown scenario %s\n", argv[1]);
    return 1;
}
