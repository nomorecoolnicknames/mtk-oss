// SPDX-License-Identifier: Apache-2.0
/*
 * LD_PRELOAD emulator for /dev/ion, the framebuffer and /dev/mali0 used by the
 * differential tests. It answers and logs every call deterministically so the
 * stock modules and the replacements can be compared.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#include "graphics_config.h"
#include "graphics_fb.h"
#include "graphics_ion.h"
#include "mtkoss_config.h"

/* The ion struct sizes are pinned in the platform header (graphics_ion.h)
 * itself, next to the declarations they check. */

/* ---- the heaps of this phone ------------------------------------------
 * ion_drv.c:617-649 registers a system-contiguous heap (id 1) and the
 * multimedia heap (id 10); the carveout heap (id 2) is skipped because its
 * base is 0 (ion_drv.c:579-583); mtkfb.c:2765 adds the framebuffer heap
 * (id 11) with the size of the framebuffer carveout. ion_alloc() walks them in
 * descending id order (ion.c:579-586, priority -id at ion.c:1818), skips every
 * heap the mask does not name, and returns the error of the last matching heap
 * or -ENODEV when the mask names no heap at all (ion.c:589-591).
 */
#define HEAP_CONTIG ION_HEAP_ID_SYSTEM_CONTIG
#define HEAP_MM ION_HEAP_ID_MULTIMEDIA
#define HEAP_FB ION_HEAP_ID_FB
#define HEAP_UNKNOWN (-1)

#ifdef ION_HEAP_ID_MULTIMEDIA_FOR_CAMERA
/* This kernel registers ion_mm_heap_for_camera (id 12, type MULTIMEDIA, so
 * ion_mm_heap_create: ion_drv.c ion_mtk_heap_create and the platform heap
 * list at ion_drv.c:739-792); a mask naming it reaches the mm heap's
 * allocate instead of answering -ENODEV. */
#define HEAP_CAMERA ION_HEAP_ID_MULTIMEDIA_FOR_CAMERA
#define HEAP_IS_MM(id) ((id) == HEAP_MM || (id) == HEAP_CAMERA)
#else
#define HEAP_IS_MM(id) ((id) == HEAP_MM)
#endif

static long g_fb_pool = -1; /* bytes left in the framebuffer heap, -1 = as much as asked */
static long g_ram_pages = MTK_GRAPHICS_DEFAULT_RAM_BYTES / 4096; /* EMU_RAM overrides */

/* Board model from graphics.conf; defaults match the reference test board. */
static struct mtkoss_config* g_cfg;
static int g_cfg_loaded;
static uint32_t g_fb_width = MTK_GRAPHICS_DEFAULT_FB_WIDTH;
static uint32_t g_fb_height = MTK_GRAPHICS_DEFAULT_FB_HEIGHT;
static uint32_t g_fb_virtual_height = MTK_GRAPHICS_DEFAULT_FB_VIRTUAL_HEIGHT;
static uint32_t g_fb_bpp = MTK_GRAPHICS_DEFAULT_FB_BPP;
static uint32_t g_fb_smem_start = MTK_GRAPHICS_DEFAULT_FB_SMEM_START;
static uint32_t g_fb_smem_length = MTK_GRAPHICS_DEFAULT_FB_SMEM_LENGTH;
static uint32_t g_fb_mmio_start = MTK_GRAPHICS_DEFAULT_FB_MMIO_START;

static void ensure_cfg(void);
static void emu_env(void);

/* ---- model state ------------------------------------------------------- */
#define MAXFDS 64
#define MAXHND 256
#define MAXMAP 8192
enum node { NODE_NONE, NODE_ION, NODE_FB, NODE_MALI };

struct fakefd {
    int used;
    int node;
    int ref;
    int real;   /* a real descriptor behind this synthetic number, or -1 */
    int bufidx; /* index into g_hnd when this descriptor is a mapped buffer, else -1 */
};
struct hnd {
    int used;
    int real; /* the memfd that stands for the dma-buf, or -1 */
    int id;
    int refs;       /* ion_handle references; import of a known buffer reuses the id */
    int heap;       /* HEAP_CONTIG / HEAP_MM / HEAP_FB */
    int configured; /* ION_MM_CONFIG_BUFFER has been sent for this buffer */
    int mva;        /* an M4U mapping exists: ion_mm_heap.c:352-366 only */
    int eModuleID;
    unsigned int security, coherent;
    size_t len, align;
    unsigned int heap_mask, flags;
    unsigned int sf_info[ION_MM_SF_BUF_INFO_LEN];
    unsigned int dbg_value[4];
    char dbg_name[ION_MM_SF_BUF_INFO_LEN];
};

static struct fakefd g_fd[MAXFDS];
static struct hnd g_hnd[MAXHND];
static void* g_map[MAXMAP];
static size_t g_maplen[MAXMAP];
static int g_nmap;
static FILE* g_log;
static int g_inited;
static int g_dbg;
static int (*real_open)(const char*, int, ...);
static int (*real_openat)(int, const char*, int, ...);
static int (*real_close)(int);
static int (*real_ioctl)(int, unsigned long, ...);
static void* (*real_mmap)(void*, size_t, int, int, int, off_t);
static int (*real_munmap)(void*, size_t);
static int (*real_dup)(int);
static int (*real_dup2)(int, int);
static int (*real_ftruncate)(int, off_t);
static off_t (*real_lseek)(int, off_t, int);

/* environ is NULL until bionic has run __libc_init; read knobs only after. */
extern char** environ;
static int g_env_done;

static void emu_env(void) {
    const char* p;

    if (g_env_done || !environ) return;
    g_env_done = 1;
    ensure_cfg();
    g_dbg = getenv("EMU_DEBUG") != 0;
    /* the framebuffer heap is as large as the framebuffer carveout
     * (mtkfb.c:2765 passes mtkfb_get_fb_size() - DAL_GetLayerSize(), and the
     * size of that carveout on this phone is not in the sources this stream
     * has). Unset means "as much as anybody asks for"; a test that wants the
     * heap to refuse sets EMU_FB_SIZE. */
    if ((p = getenv("EMU_FB_SIZE")) != 0) g_fb_pool = strtol(p, 0, 0);
    if ((p = getenv("EMU_RAM")) != 0) g_ram_pages = strtol(p, 0, 0) / 4096;
    if ((p = getenv("EMU_LOG")) != 0) {
        FILE* f = fopen(p, "a");

        if (f) g_log = f;
    }
}

static void emu_init(void) {
    if (g_inited) return;
    g_inited = 1;
    real_open = dlsym(RTLD_NEXT, "open");
    real_openat = dlsym(RTLD_NEXT, "openat");
    real_close = dlsym(RTLD_NEXT, "close");
    real_ioctl = dlsym(RTLD_NEXT, "ioctl");
    real_mmap = dlsym(RTLD_NEXT, "mmap");
    real_munmap = dlsym(RTLD_NEXT, "munmap");
    real_dup = dlsym(RTLD_NEXT, "dup");
    real_dup2 = dlsym(RTLD_NEXT, "dup2");
    real_ftruncate = dlsym(RTLD_NEXT, "ftruncate");
    real_lseek = dlsym(RTLD_NEXT, "lseek");
}

static void ensure_cfg(void) {
    unsigned long default_smem_len;

    if (g_cfg_loaded) return;
    g_cfg_loaded = 1;
    emu_init();
    g_cfg = mtkoss_config_load(GRAPHICS_CONFIG_NAME);
    g_fb_width = (uint32_t)mtkoss_config_int(g_cfg, GRAPHICS_CFG_FB_WIDTH,
                                             MTK_GRAPHICS_DEFAULT_FB_WIDTH);
    g_fb_height = (uint32_t)mtkoss_config_int(g_cfg, GRAPHICS_CFG_FB_HEIGHT,
                                              MTK_GRAPHICS_DEFAULT_FB_HEIGHT);
    g_fb_virtual_height = (uint32_t)mtkoss_config_int(g_cfg, GRAPHICS_CFG_FB_VIRTUAL_HEIGHT,
                                                      MTK_GRAPHICS_DEFAULT_FB_VIRTUAL_HEIGHT);
    g_fb_bpp = (uint32_t)mtkoss_config_int(g_cfg, GRAPHICS_CFG_FB_BPP, MTK_GRAPHICS_DEFAULT_FB_BPP);
    default_smem_len = (unsigned long)((uint64_t)g_fb_width * g_fb_virtual_height * g_fb_bpp / 8u);
    g_fb_smem_start = (uint32_t)mtkoss_config_int(g_cfg, GRAPHICS_CFG_FB_SMEM_START,
                                                  (long)MTK_GRAPHICS_DEFAULT_FB_SMEM_START);
    g_fb_smem_length =
            (uint32_t)mtkoss_config_int(g_cfg, GRAPHICS_CFG_FB_SMEM_LENGTH, (long)default_smem_len);
    g_fb_mmio_start = (uint32_t)mtkoss_config_int(g_cfg, GRAPHICS_CFG_FB_MMIO_START,
                                                  (long)MTK_GRAPHICS_DEFAULT_FB_MMIO_START);
    /* The platform default can exceed 32 bits (4 GiB on MT6757), so it is
     * narrowed after the division, never before; a configured ram_bytes
     * fits in a long on every board modelled here. */
    g_ram_pages = mtkoss_config_int(g_cfg, GRAPHICS_CFG_RAM_BYTES, -1);
    if (g_ram_pages >= 0)
        g_ram_pages /= 4096;
    else
        g_ram_pages = (long)((unsigned long long)MTK_GRAPHICS_DEFAULT_RAM_BYTES / 4096u);
}

static void L(const char* fmt, ...) {
    va_list ap;

    emu_init();
    emu_env();
    if (!g_log) g_log = stderr;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
}

/* The kernel hands the lowest free descriptor to the next open()/ioctl, so
 * descriptors are small and get reused. The model does the same: a process on
 * this phone never has a descriptor above a few hundred, and a blob that
 * indexes a table by descriptor behaves differently when they only grow. */
static int new_fd(int node) {
    for (int n = 300; n < 300 + MAXFDS; n++) {
        int busy = 0;
        for (int i = 0; i < MAXFDS; i++)
            if (g_fd[i].used && g_fd[i].ref == n) busy = 1;
        if (busy) continue;
        for (int i = 0; i < MAXFDS; i++)
            if (!g_fd[i].used) {
                g_fd[i].used = 1;
                g_fd[i].node = node;
                g_fd[i].ref = n;
                g_fd[i].real = -1;
                g_fd[i].bufidx = -1;
                return n;
            }
    }
    return -1;
}

static struct fakefd* lookup(int fd) {
    for (int i = 0; i < MAXFDS; i++)
        if (g_fd[i].used && g_fd[i].ref == fd) return &g_fd[i];
    return 0;
}

static struct hnd* hnd_by_id(int id) {
    for (int i = 0; i < MAXHND; i++)
        if (g_hnd[i].used && g_hnd[i].id == id) return &g_hnd[i];
    return 0;
}

/* Ion user handles are opaque kernel cookies; the kernel reuses them once the
 * buffer is freed, and the first id it hands out is 1 (idr_alloc(&client->idr,
 * handle, 1, 0, GFP_KERNEL) at ion.c:518). The model does the same: ids start
 * at 1 and the lowest free one is handed out next. */
static struct hnd* hnd_new(size_t len, size_t align, unsigned heap_mask, unsigned flags, int heap) {
    for (int i = 0; i < MAXHND; i++)
        if (!g_hnd[i].used) {
            int id;
            for (id = 1; id < MAXHND; id++) {
                int busy = 0;
                for (int j = 0; j < MAXHND; j++)
                    if (g_hnd[j].used && g_hnd[j].id == id) busy = 1;
                if (!busy) break;
            }
            memset(&g_hnd[i], 0, sizeof(g_hnd[i]));
            g_hnd[i].used = 1;
            g_hnd[i].real = -1;
            g_hnd[i].id = id;
            g_hnd[i].refs = 1;
            g_hnd[i].heap = heap;
            g_hnd[i].eModuleID = -1;
            g_hnd[i].len = len;
            g_hnd[i].align = align;
            g_hnd[i].heap_mask = heap_mask;
            g_hnd[i].flags = flags;
            /* a fresh buffer's debug info, ion_mm_heap.c:231-235 */
            memcpy(g_hnd[i].dbg_name, "nothing", 8);
            return &g_hnd[i];
        }
    return 0;
}

/*
 * A dma-buf descriptor is a real descriptor on the phone: that is what makes a
 * buffer usable in a second process at all (the fd is passed with SCM_RIGHTS
 * and both processes map the same pages). The model therefore backs every
 * shared buffer with a memfd of the right length, so mmap() here maps real,
 * shared memory and a forked and exec'ed process sees what the first one wrote.
 * The synthetic number stays the identity in the log, so the log is the same
 * as before.
 */
#ifndef __NR_memfd_create
#define __NR_memfd_create 356
#endif

static int make_memfd(size_t len) {
    int fd = (int)syscall(__NR_memfd_create, "mtkion", 0);
    if (fd < 0) return -1;
    if (real_ftruncate && real_ftruncate(fd, (off_t)(len ? len : 1))) {
        real_close(fd);
        return -1;
    }
    return fd;
}

static int open_node(const char* path) {
    if (!path) return -1;
    if (!strcmp(path, ION_DEVICE_PATH)) {
        int fd = new_fd(NODE_ION);
        L("open /dev/ion -> fd=%d", fd);
        return fd;
    }
    if (!strcmp(path, MTK_GRAPHICS_FB_DEVICE) || !strcmp(path, MTK_GRAPHICS_FB_DEVICE_ALT)) {
        int fd = new_fd(NODE_FB);
        L("open %s -> fd=%d", path, fd);
        return fd;
    }
    if (!strcmp(path, MTK_MALI_DEVICE_PATH)) {
        int fd = new_fd(NODE_MALI);
        L("open %s -> fd=%d", MTK_MALI_DEVICE_PATH, fd);
        return fd;
    }
    return -1;
}

int open(const char* path, int flags, ...) {
    mode_t m = 0;
    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        m = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    int fd = open_node(path);
    if (fd >= 0) return fd;
    emu_init();
    if (g_dbg) fprintf(stderr, "emu: open(%s)\n", path);
    return real_open(path, flags, m);
}

int open64(const char* path, int flags, ...) {
    mode_t m = 0;
    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        m = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    int fd = open_node(path);
    if (fd >= 0) return fd;
    emu_init();
    if (g_dbg) fprintf(stderr, "emu: open(%s)\n", path);
    return real_open(path, flags, m);
}

int openat(int dirfd, const char* path, int flags, ...) {
    mode_t m = 0;
    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        m = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    if (dirfd == AT_FDCWD) {
        int fd = open_node(path);
        if (fd >= 0) return fd;
    }
    emu_init();
    return real_openat(dirfd, path, flags, m);
}

/* bionic routes two-argument open() through the fortified __open_2 helpers
 * (libion.so in the phone tree calls __open_2, not open). */
int gfx_open_2(const char* path, int flags) __asm__("__open_2");
int gfx_open_2(const char* path, int flags) {
    int fd = open_node(path);
    if (fd >= 0) return fd;
    emu_init();
    if (g_dbg) fprintf(stderr, "emu: open_2(%s)\n", path);
    return real_open(path, flags, 0);
}

int gfx_openat_2(int dirfd, const char* path, int flags) __asm__("__openat_2");
int gfx_openat_2(int dirfd, const char* path, int flags) {
    if (dirfd == AT_FDCWD) {
        int fd = open_node(path);
        if (fd >= 0) return fd;
    }
    emu_init();
    return real_openat(dirfd, path, flags, 0);
}

int close(int fd) {
    struct fakefd* f = lookup(fd);
    if (f) {
        L("close fd=%d", fd);
        if (f->real >= 0) real_close(f->real);
        f->real = -1;
        f->used = 0;
        return 0;
    }
    emu_init();
    return real_close(fd);
}

int dup(int fd) {
    struct fakefd* f = lookup(fd);
    if (f) {
        int n = new_fd(f->node);
        L("dup fd=%d -> %d", fd, n);
        return n;
    }
    emu_init();
    return real_dup(fd);
}

int dup2(int o, int n) {
    struct fakefd* f = lookup(o);
    if (f) {
        struct fakefd* t = lookup(n);
        if (t) t->used = 0;
        L("dup2 fd=%d -> %d", o, n);
        return n;
    }
    emu_init();
    return real_dup2(o, n);
}

/* ---- framebuffer model -------------------------------------------------
 * Panel and memory model from graphics.conf (defaults: 240x320 RGB565 panel
 * with three buffers); it is a fixed reference for comparison, not a
 * measurement of the hardware. */
static void fb_var(struct fb_var_screeninfo_m* v) {
    ensure_cfg();
    memset(v, 0, sizeof(*v));
    v->xres = v->xres_virtual = g_fb_width;
    v->yres = g_fb_height;
    v->yres_virtual = g_fb_virtual_height;
    v->bits_per_pixel = g_fb_bpp;
    v->red.offset = 11;
    v->red.length = 5;
    v->green.offset = 5;
    v->green.length = 6;
    v->blue.offset = 0;
    v->blue.length = 5;
    v->pixclock = 1;
    v->left_margin = v->right_margin = 1;
    v->upper_margin = v->lower_margin = 1;
    v->hsync_len = v->vsync_len = 1;
}

static void dump_hex(const char* tag, const void* p, size_t n) {
    const unsigned char* b = p;
    char buf[600];
    size_t o = 0;
    for (size_t i = 0; i < n && o + 3 < sizeof(buf); i++)
        o += (size_t)sprintf(buf + o, "%02x", b[i]);
    L("%s%s", tag, buf);
}

/* ---- the ion heaps and the custom sub-commands -------------------------
 * Every answer below is the one ion.c / ion_drv.c / ion_mm_heap.c /
 * ion_fb_heap.c gives for the same request; the line is written next to it so
 * that the model can be checked against the kernel. Where the kernel returns a
 * value this machine cannot produce (a physical address, an M4U MVA, the
 * kernel's client pointer) the model returns a token and says so here.
 */
static const int k_heap_order[] = {
#ifdef HEAP_CAMERA
    HEAP_CAMERA,
#endif
    HEAP_FB, HEAP_MM, HEAP_CONTIG}; /* descending id */

/* One heap's allocate() method. */
static long heap_alloc(int id, size_t len, size_t align, unsigned heap_mask, unsigned flags,
                       struct hnd** out) {
    *out = 0;
    if (HEAP_IS_MM(id)) {
        if (align > 4096) return -EINVAL; /* ion_mm_heap.c:175-177 */
        /* ion_mm_heap.c:181-186: the multimedia heap refuses a request larger
         * than half of total memory. The board has 512 MiB, so anything above
         * 256 MiB is -ENOMEM; EMU_RAM sets another size (bytes). */
        if (len / 4096 > (size_t)(g_ram_pages / 2)) return -ENOMEM;
    } else if (id == HEAP_FB) {
        if (align > 4096) return -EINVAL; /* ion_fb_heap.c:113-114 */
        if (g_fb_pool >= 0) {
            /* gen_pool_alloc() returns 0 when the carveout is used up */
            if (len > (size_t)g_fb_pool) return -ENOMEM; /* ion_fb_heap.c:44-50, 150 */
            g_fb_pool -= (long)len;
        }
    }
    /* the contiguous heap takes any alignment: kmalloc picks the order
     * (ion_system_heap.c:321) */
    *out = hnd_new(len, align, heap_mask, flags, id);
    if (!*out) {
        if (id == HEAP_FB && g_fb_pool >= 0) g_fb_pool += (long)len;
        return -ENOMEM;
    }
    return 0;
}

/* Imported buffers are accepted by the mm-heap-only commands. */
static int heap_takes_debug_info(const struct hnd* h) {
    return h->heap == HEAP_UNKNOWN || HEAP_IS_MM(h->heap) || h->heap == HEAP_FB;
}

static long ion_sys(void* arg) {
    ion_sys_data_t* p = arg;

    switch (p->sys_cmd) {
        case ION_SYS_CACHE_SYNC: {
            struct hnd* h = hnd_by_id(p->cache_sync_param.handle);

            L("ioctl ion CUSTOM SYS cmd=0 handle=0x%x va=%s size=%u type=%u",
              p->cache_sync_param.handle, p->cache_sync_param.va ? "set" : "null",
              p->cache_sync_param.size, p->cache_sync_param.sync_type);
            /* types 0..5 resolve the handle before they do anything
             * (ion_drv.c:129-134); 6..8 and anything above never look at it
             * (ion_drv.c:252-274) and answer 0 */
            if (p->cache_sync_param.sync_type < 6 && !h) {
                L("  CACHE_SYNC -> -EINVAL (" ION_CITE_CACHE_SYNC_EINVAL ")");
                return -EINVAL;
            }
            return 0;
        }
        case ION_SYS_GET_PHYS: {
            struct hnd* h = hnd_by_id(p->get_phys_param.handle);

            L("ioctl ion CUSTOM SYS cmd=1 handle=0x%x", p->get_phys_param.handle);
            if (!h) {
                L("  GET_PHYS -> -EINVAL (" ION_CITE_GET_PHYS_EINVAL ")");
                return -EINVAL;
            }
            if (!heap_takes_debug_info(h)) {
                /* the contiguous heap has a real physical address
                 * (ion_system_heap.c:380-381); no other heap is contiguous */
                p->get_phys_param.phy_addr = 0x40000000u + (unsigned)h->id * 0x1000u;
                p->get_phys_param.len = (unsigned long)h->len;
                L("  GET_PHYS -> 0 phy=0x%x len=%lu (token address)", p->get_phys_param.phy_addr,
                  (unsigned long)p->get_phys_param.len);
                return 0;
            }
            if (!h->configured) {
                /* ion_mm_heap.c:347-351: no eModuleID yet, so no MVA */
                p->get_phys_param.phy_addr = 0;
                p->get_phys_param.len = 0;
                L("  GET_PHYS -> -EFAULT, phy=0 len=0 (" ION_CITE_GET_PHYS_EFAULT ")");
                return -EFAULT;
            }
            /*
             * ion_mm_heap.c:352-366: the first GET_PHYS allocates the M4U mapping
             * (m4u_alloc_mva_sg) and caches it in the buffer; from then on the
             * configuration is locked, and this is the only place in this kernel
             * that ever sets MVA (grep of ion_mm_heap.c: 229, 276-280, 348-367,
             * 775-800). The address itself cannot be reproduced here.
             */
            if (!h->mva) h->mva = 0x10000000 + h->id * 0x1000;
            p->get_phys_param.phy_addr = (unsigned)h->mva;
            p->get_phys_param.len = (unsigned long)h->len;
            L("  GET_PHYS -> 0 mva=0x%x len=%lu (token address)", p->get_phys_param.phy_addr,
              (unsigned long)p->get_phys_param.len);
            return 0;
        }
        case ION_SYS_GET_CLIENT:
            /* ion_drv.c:455-457 hands back the kernel's client pointer; the model
             * returns a token */
            p->get_client_param = 0x100;
            L("ioctl ion CUSTOM SYS cmd=2 -> 0 client=0x%x (token)", p->get_client_param);
            return 0;
        case ION_SYS_SET_HANDLE_BACKTRACE:
            /* ION_RUNTIME_DEBUGGER is 0 for this build (mtk/Makefile:12), so the
             * case body is compiled out and nothing is read (ion_drv.c:464-487) */
            L("ioctl ion CUSTOM SYS cmd=3 -> 0 (compiled out)");
            return 0;
        case ION_SYS_SET_CLIENT_NAME: {
            char name[ION_MM_SF_BUF_INFO_LEN];

            memcpy(name, p->client_name_param.name, sizeof(name));
            name[ION_MM_SF_BUF_INFO_LEN - 1] = 0;
            L("ioctl ion CUSTOM SYS cmd=4 name=%s -> 0", name);
            return 0;
        }
        case ION_SYS_DMA_OP:
            /*
             * ion_drv.c:461-463 drops the callee's return value, so every dma_type
             * answers 0, valid or not. The log prints only the words the kernel
             * reads for that dma_type (ion_sys_dma_op, ion_drv.c:381-410): the
             * handle for MAP_AREA/UNMAP_AREA, va and size for the *_VA forms and
             * nothing at all for CACHE_FLUSH_ALL. The stock libion_mtk leaves the
             * other words of its ion_sys_data_t on the stack unwritten
             * (.text:0xc94-cae, 0xcd0, 0xd10, 0xd50, 0xd90), so printing them would
             * compare uninitialised stack, not behaviour.
             */
            switch (p->dma_param.dma_type) {
                case ION_DMA_MAP_AREA:
                case ION_DMA_UNMAP_AREA:
                    L("ioctl ion CUSTOM SYS cmd=5 type=%u dir=%u handle=0x%x -> 0 (" ION_CITE_DMA_OP_DROP ")",
                      p->dma_param.dma_type, p->dma_param.dma_dir, p->dma_param.handle);
                    break;
                case ION_DMA_MAP_AREA_VA:
                case ION_DMA_UNMAP_AREA_VA:
                    /* The stock never writes the size word, so it is not printed. */
                    L("ioctl ion CUSTOM SYS cmd=5 type=%u dir=%u va=%d -> 0 (" ION_CITE_DMA_OP_DROP ")",
                      p->dma_param.dma_type, p->dma_param.dma_dir, p->dma_param.va ? 1 : 0);
                    break;
#ifdef ION_DMA_FLUSH_BY_RANGE_USE_VA
                case ION_DMA_FLUSH_BY_RANGE_USE_VA:
                    /* ion_drv.c:439-441 reads va and size; the stock writes
                     * both (.text:0xdfc-0xe16), so they are printed. */
                    L("ioctl ion CUSTOM SYS cmd=5 type=%u va=0x%x size=%u -> 0 (ion_drv.c:462)",
                      p->dma_param.dma_type, (unsigned)(uintptr_t)p->dma_param.va,
                      p->dma_param.size);
                    break;
#endif
                default:
                    L("ioctl ion CUSTOM SYS cmd=5 type=%u -> 0 (" ION_CITE_DMA_OP_DROP ")",
                      p->dma_param.dma_type);
                    break;
            }
            return 0;
        default:
            L("ioctl ion CUSTOM SYS cmd=%u -> -EFAULT (" ION_CITE_SYS_CMD_EFAULT ")", p->sys_cmd);
            return -EFAULT;
    }
}

static long ion_mm(void* arg) {
    ion_mm_data_t* p = arg;

    if (p->mm_cmd == ION_MM_CONFIG_BUFFER) {
        struct hnd* h = hnd_by_id(p->config_buffer_param.handle);

        L("ioctl ion CUSTOM MM cmd=0 handle=0x%x module=%d sec=%u coh=%u",
          p->config_buffer_param.handle, p->config_buffer_param.eModuleID,
          p->config_buffer_param.security, p->config_buffer_param.coherent);
        if (!p->config_buffer_param.handle) {
            L("  CONFIG_BUFFER -> -EFAULT (" ION_CITE_CONFIG_EFAULT ")");
            return -EFAULT;
        }
        if (!h) {
            L("  CONFIG_BUFFER -> -EINVAL (" ION_CITE_CONFIG_EINVAL ")");
            return -EINVAL;
        }
        if (!heap_takes_debug_info(h)) {
            L("  CONFIG_BUFFER -> 0, buffer not from the mm/fb heap (" ION_CITE_CONFIG_NOTMM ")");
            return 0;
        }
#if ION_MM_CONFIG_NEG_MODULE_EFAULT
        /* 4.9 ion_mm_heap.c:1240-1246: a negative module_id on the
         * multimedia heap answers -EFAULT before the MVA gate; the fb heap
         * branch has no such check. An imported buffer's real heap type is
         * not modelled, so the check applies to it as if it were mm. */
        if (h->heap != HEAP_FB && p->config_buffer_param.eModuleID < 0) {
            L("  CONFIG_BUFFER -> -EFAULT (negative module_id, " ION_CITE_CONFIG_NEG_MODULE ")");
            return -EFAULT;
        }
#endif
#if ION_MM_CONFIG_LOCKED_ON_RECONFIG
        /* 3.18 ion_mm_heap.c: once the MVA exists, a security/coherent
         * change is refused with -ION_ERROR_CONFIG_LOCKED. */
        if (h->configured && h->mva &&
            (h->security != p->config_buffer_param.security ||
             h->coherent != p->config_buffer_param.coherent)) {
            L("  CONFIG_BUFFER -> -65536 (ION_ERROR_CONFIG_LOCKED, " ION_CITE_CONFIG_LOCKED ")");
            return -65536;
        }
#else
        /* 4.9 ion_mm_heap.c:1247-1250 (mm heap) / :1273 (fb heap): the
         * config is written only while MVA == 0; a later call keeps the old
         * values and answers 0, there is no locked error anymore. */
        if (h->mva) return 0;
#endif
        h->configured = 1;
        h->eModuleID = p->config_buffer_param.eModuleID;
        h->security = p->config_buffer_param.security;
        h->coherent = p->config_buffer_param.coherent;
        return 0;
    }
    if (p->mm_cmd == ION_MM_SET_DEBUG_INFO || p->mm_cmd == ION_MM_GET_DEBUG_INFO) {
        struct hnd* h = hnd_by_id(p->buf_debug_info_param.handle);
        char name[ION_MM_SF_BUF_INFO_LEN];

        memcpy(name, p->buf_debug_info_param.dbg_name, sizeof(name));
        name[sizeof(name) - 1] = 0;
        /*
         * Only a SET carries data the kernel can observe; on a GET the caller's
         * structure is whatever was in its memory and the kernel overwrites it.
         * Printing that on the GET too would put unobservable stack bytes into
         * a compared log - the two blobs fill the buffer differently and the
         * kernel cannot tell - so a GET is logged as cmd and handle only.
         */
        if (p->mm_cmd == ION_MM_SET_DEBUG_INFO)
            L("ioctl ion CUSTOM MM cmd=%u handle=0x%x name=%s values=%08x %08x %08x %08x",
              p->mm_cmd, p->buf_debug_info_param.handle, name, p->buf_debug_info_param.value1,
              p->buf_debug_info_param.value2, p->buf_debug_info_param.value3,
              p->buf_debug_info_param.value4);
        else
            L("ioctl ion CUSTOM MM cmd=%u handle=0x%x", p->mm_cmd, p->buf_debug_info_param.handle);
        if (!p->buf_debug_info_param.handle) return -EFAULT; /* ion_mm_heap.c:868, 907 */
        if (!h) return -EINVAL;                              /* ion_mm_heap.c:843, 883 */
        if (!heap_takes_debug_info(h)) return -EFAULT;       /* ion_mm_heap.c:860-863 */
        if (p->mm_cmd == ION_MM_SET_DEBUG_INFO) {
            memcpy(h->dbg_name, p->buf_debug_info_param.dbg_name, sizeof(h->dbg_name));
            h->dbg_value[0] = p->buf_debug_info_param.value1;
            h->dbg_value[1] = p->buf_debug_info_param.value2;
            h->dbg_value[2] = p->buf_debug_info_param.value3;
            h->dbg_value[3] = p->buf_debug_info_param.value4;
        } else {
            memcpy(p->buf_debug_info_param.dbg_name, h->dbg_name,
                   sizeof(p->buf_debug_info_param.dbg_name));
            p->buf_debug_info_param.dbg_name[sizeof(p->buf_debug_info_param.dbg_name) - 1] =
                    0; /* ion_mm_heap.c:722 */
            p->buf_debug_info_param.value1 = h->dbg_value[0];
            p->buf_debug_info_param.value2 = h->dbg_value[1];
            p->buf_debug_info_param.value3 = h->dbg_value[2];
            p->buf_debug_info_param.value4 = h->dbg_value[3];
        }
        return 0;
    }
    if (p->mm_cmd == ION_MM_SET_SF_BUF_INFO || p->mm_cmd == ION_MM_GET_SF_BUF_INFO) {
        struct hnd* h = hnd_by_id(p->sf_buf_info_param.handle);

        if (p->mm_cmd == ION_MM_SET_SF_BUF_INFO) /* a GET carries nothing observable */
            L("ioctl ion CUSTOM MM cmd=%u handle=0x%x info=%08x %08x %08x %08x %08x %08x "
              "%08x %08x %08x %08x %08x %08x %08x %08x %08x %08x",
              p->mm_cmd, p->sf_buf_info_param.handle, p->sf_buf_info_param.info[0],
              p->sf_buf_info_param.info[1], p->sf_buf_info_param.info[2],
              p->sf_buf_info_param.info[3], p->sf_buf_info_param.info[4],
              p->sf_buf_info_param.info[5], p->sf_buf_info_param.info[6],
              p->sf_buf_info_param.info[7], p->sf_buf_info_param.info[8],
              p->sf_buf_info_param.info[9], p->sf_buf_info_param.info[10],
              p->sf_buf_info_param.info[11], p->sf_buf_info_param.info[12],
              p->sf_buf_info_param.info[13], p->sf_buf_info_param.info[14],
              p->sf_buf_info_param.info[15]);
        else
            L("ioctl ion CUSTOM MM cmd=%u handle=0x%x", p->mm_cmd, p->sf_buf_info_param.handle);
        if (!p->sf_buf_info_param.handle) {
            L("  SF_BUF_INFO -> -EFAULT (" ION_CITE_SFINFO_EFAULT ")");
            return -EFAULT;
        }
        if (!h) {
            L("  SF_BUF_INFO -> -EINVAL (" ION_CITE_SFINFO_EINVAL ")");
            return -EINVAL;
        }
        if (!heap_takes_debug_info(h)) {
            L("  SF_BUF_INFO -> -EFAULT, buffer not from the mm/fb heap");
            return -EFAULT;
        }
        if (p->mm_cmd == ION_MM_SET_SF_BUF_INFO)
            memcpy(h->sf_info, p->sf_buf_info_param.info, sizeof(h->sf_info));
        else
            memcpy(p->sf_buf_info_param.info, h->sf_info, sizeof(h->sf_info));
        return 0;
    }
    L("ioctl ion CUSTOM MM cmd=%u -> -EFAULT (" ION_CITE_MM_CMD_EFAULT ")", p->mm_cmd);
    return -EFAULT;
}

/*
 * emulate() answers with what the kernel returns to do_vfs_ioctl(): 0 or a
 * negative errno. The interposer below turns that into what a caller of
 * ioctl(2) actually sees, -1 with errno set, or the value itself when it is
 * below -4095 (the one errno the kernel hands back unchanged is
 * -ION_ERROR_CONFIG_LOCKED, -65536, because bionic only converts values in the
 * [-4095, -1] range).
 */
static long emulate(int fd, struct fakefd* f, unsigned long req, void* arg);

/* bionic declares ioctl() with __attribute__((overloadable)), so the
 * interposer is named differently and exported under the real symbol name. */
int gfx_ioctl(int fd, int req_i, ...) __asm__("ioctl");
int gfx_ioctl(int fd, int req_i, ...) {
    unsigned long req = (unsigned long)(unsigned)req_i;
    va_list ap;
    void* arg;
    long ret;
    va_start(ap, req_i);
    arg = va_arg(ap, void*);
    va_end(ap);

    struct fakefd* f = lookup(fd);
    emu_init();
    if (!f) return real_ioctl(fd, req, arg);
    ret = emulate(fd, f, req, arg);
    if (ret < 0 && ret > -4096) {
        errno = (int)-ret;
        return -1;
    }
    return (int)ret;
}

static long emulate(int fd, struct fakefd* f, unsigned long req, void* arg) {
    ensure_cfg();
    if (f->node == NODE_ION) {
        if (req == ION_IOC_ALLOC) {
            struct ion_allocation_data* d = arg;
            size_t len = (d->len + 4095u) & ~(size_t)4095; /* PAGE_ALIGN, ion.c:563 */
            struct hnd* h = 0;
            long last = 0;
            int tried = 0;

            L("ioctl ion ALLOC len=%zu align=%zu heap=0x%x flags=0x%x", d->len, d->align,
              d->heap_id_mask, d->flags);
            if (!len) {
                /* ion.c:565-567 */
                L("  ALLOC len=0 -> -EINVAL (" ION_CITE_ALLOC_LEN0 ")");
                return -EINVAL;
            }
            if (len > 1024u * 1024u * 1024u) {
                /* ion.c:571-573 */
                L("  ALLOC len=%zu > 1G -> -EINVAL (" ION_CITE_ALLOC_1G ")", len);
                return -EINVAL;
            }
            /* descending heap id, skipping the heaps the mask does not name
             * (ion.c:579-586, priority -id at ion.c:1818) */
            for (unsigned i = 0; i < sizeof(k_heap_order) / sizeof(k_heap_order[0]); i++) {
                int id = k_heap_order[i];

                if (!((1u << id) & d->heap_id_mask)) continue;
                tried = 1;
                last = heap_alloc(id, len, d->align, d->heap_id_mask, d->flags, &h);
                L("  ALLOC heap %d -> %ld", id, last);
                if (last == 0) break;
            }
            if (!tried) {
                L("  ALLOC no heap matches 0x%x -> -ENODEV (" ION_CITE_ALLOC_ENODEV ")", d->heap_id_mask);
                return -ENODEV;
            }
            if (!h) return last ? (int)last : -ENOMEM;
            d->handle = h->id;
            L("  ALLOC -> handle=0x%x len=%zu", d->handle, h->len);
            return 0;
        }
        if (req == ION_IOC_FREE) {
            struct ion_handle_data* d = arg;
            struct hnd* h = hnd_by_id(d->handle);

            L("ioctl ion FREE handle=0x%x -> %d", d->handle, h ? 0 : -EINVAL);
            if (!h) return -EINVAL;
            if (h->refs > 1) {
                /* ion_free_nolock drops one reference; the id stays valid */
                h->refs--;
                return 0;
            }
            if (h->heap == HEAP_FB && g_fb_pool >= 0) g_fb_pool += (long)h->len;
            h->used = 0;
            return 0;
        }
        if (req == ION_IOC_SHARE || req == ION_IOC_MAP) {
            struct ion_fd_data* d = arg;
            struct hnd* h = hnd_by_id(d->handle);

            if (!h) {
                L("ioctl ion %s handle=0x%x -> -EINVAL", req == ION_IOC_SHARE ? "SHARE" : "MAP",
                  d->handle);
                return -EINVAL;
            }
            d->fd = new_fd(NODE_ION);
            if (h->real < 0) h->real = make_memfd(h->len);
            if (h->real >= 0 && real_dup) lookup(d->fd)->real = real_dup(h->real);
            lookup(d->fd)->bufidx = (int)(h - g_hnd);
            L("ioctl ion %s handle=0x%x -> fd=%d", req == ION_IOC_SHARE ? "SHARE" : "MAP",
              d->handle, d->fd);
            return 0;
        }
        if (req == ION_IOC_IMPORT) {
            struct ion_fd_data* d = arg;
            struct fakefd* bf = lookup(d->fd);
            struct hnd* h = 0;

            /* dma_buf_get(): the descriptor must be open (dma-buf.c:386
             * -EBADF); dma_buf_get() also hands back any other exporter's
             * buffer, which ion then refuses with -EINVAL (ion.c:1374). Every
             * buffer this model hands out is an ion one. */
            if (!bf || bf->real < 0) {
                L("ioctl ion IMPORT fd=%d -> -EBADF (not a buffer descriptor)", d->fd);
                return -EBADF;
            }
            /* a buffer this process already holds keeps its handle
             * (ion.c:1384-1389) */
            if (bf->bufidx >= 0 && g_hnd[bf->bufidx].used) h = &g_hnd[bf->bufidx];
            if (h) {
                h->refs++;
                d->handle = h->id;
                L("ioctl ion IMPORT fd=%d -> handle=0x%x (same buffer, refs=%d)", d->fd, h->id,
                  h->refs);
                return 0;
            }
            /* a buffer that arrived from another process: its length is the
             * length of the descriptor, its heap is unknown */
            {
                off_t sz = real_lseek ? real_lseek(bf->real, 0, SEEK_END) : -1;

                h = hnd_new(sz > 0 ? (size_t)sz : 0, 0, 0, 0, HEAP_UNKNOWN);
                if (!h) return -ENOMEM;
                h->real = real_dup ? real_dup(bf->real) : -1;
                bf->bufidx = (int)(h - g_hnd);
                d->handle = h->id;
                L("ioctl ion IMPORT fd=%d -> handle=0x%x len=%zu", d->fd, h->id, h->len);
            }
            return 0;
        }
        if (req == ION_IOC_SYNC) {
            struct ion_fd_data* d = arg;
            struct fakefd* bf = lookup(d->fd);

            L("ioctl ion SYNC fd=%d handle=0x%x", d->fd, d->handle);
            if (!bf || bf->real < 0) return -EBADF;
            return 0;
        }
        if (req == ION_IOC_CUSTOM) {
            struct ion_custom_data* c = arg;

            if (c->cmd == ION_CMD_MULTIMEDIA) return ion_mm((void*)(uintptr_t)c->arg);
            if (c->cmd == ION_CMD_SYSTEM) return ion_sys((void*)(uintptr_t)c->arg);
            /* _ion_ioctl() has no default branch (ion_drv.c:506-516) */
            L("ioctl ion CUSTOM cmd=%u -> 0 (no case at " ION_CITE_CUSTOM_NOCASE ")", c->cmd);
            return 0;
        }
        /* unknown request: compat_ion_ioctl() returns -ENOIOCTLCMD
         * (compat_ion.c:820-823) and fs/compat_ioctl.c turns that into
         * -ENOTTY before the syscall returns */
        L("ioctl ion req=0x%lx unmodelled -> -ENOTTY (" ION_CITE_REQ_NOTTY ")", req);
        return -ENOTTY;
    }

    if (f->node == NODE_FB) {
        if (req == FBIOGET_VSCREENINFO) {
            struct fb_var_screeninfo_m* v = arg;
            fb_var(v);
            L("ioctl fb GET_VSCREENINFO -> %ux%u virt %ux%u bpp %u", v->xres, v->yres,
              v->xres_virtual, v->yres_virtual, v->bits_per_pixel);
            return 0;
        }
        if (req == FBIOPUT_VSCREENINFO) {
            struct fb_var_screeninfo_m* v = arg;
            L("ioctl fb PUT_VSCREENINFO %ux%u virt %ux%u off %u,%u bpp %u activate=%u vmode=%u",
              v->xres, v->yres, v->xres_virtual, v->yres_virtual, v->xoffset, v->yoffset,
              v->bits_per_pixel, v->activate, v->vmode);
            fb_var(v);
            return 0;
        }
        if (req == FBIOGET_FSCREENINFO) {
            struct fb_fix_screeninfo_m* fi = arg;
            memset(fi, 0, sizeof(*fi));
            strcpy(fi->id, "mtkfb");
            ensure_cfg();
            fi->smem_start = g_fb_smem_start;
            fi->smem_len = g_fb_smem_length;
            fi->visual = 2;
            fi->line_length = g_fb_width * g_fb_bpp / 8u;
            fi->mmio_start = g_fb_mmio_start;
            fi->mmio_len = 0x1000;
            L("ioctl fb GET_FSCREENINFO id=%s line_length=%u smem_len=%u", fi->id, fi->line_length,
              fi->smem_len);
            return 0;
        }
        if (req == FBIOBLANK) {
            L("ioctl fb BLANK arg=0x%lx", (unsigned long)arg);
            return 0;
        }
        L("ioctl fb req=0x%lx", req);
        return -EINVAL;
    }

    if (f->node == NODE_MALI) {
        unsigned sz = _IOC_SIZE(req);
        char tag[96];
        snprintf(tag, sizeof(tag), "ioctl mali req=0x%lx size=%u data=", req, sz);
        dump_hex(tag, arg, sz > 64 ? 64 : sz);
        return 0;
    }
    return -EINVAL;
}

void* mmap(void* addr, size_t len, int prot, int flags, int fd, off_t off) {
    struct fakefd* f = lookup(fd);
    emu_init();
    if (f) {
        void* p;

        if (f->real < 0) {
            /* /dev/ion has no .mmap at all (ion.c:1627-1633): only the dma-buf
             * descriptor from ION_IOC_MAP/SHARE can be mapped */
            errno = ENODEV;
            L("mmap ion client fd=%d -> FAILED (ion_fops has no mmap)", fd);
            return MAP_FAILED;
        }
        /* dma_buf_mmap_internal rejects a mapping that runs past the end of the
         * buffer (dma-buf.c:89-91); the buffer's length is the descriptor's */
        {
            off_t blen = real_lseek ? real_lseek(f->real, 0, SEEK_END) : -1;

            if (blen >= 0 && (off < 0 || (off_t)len + off > blen)) {
                errno = EINVAL;
                L("mmap ion len=%zu off=%ld -> FAILED (past the end of a %ld-byte buffer, "
                  "dma-buf.c:89)",
                  len, (long)off, (long)blen);
                return MAP_FAILED;
            }
        }
        p = real_mmap(addr, len, prot, flags, f->real, off);
        if (p != MAP_FAILED && g_nmap < MAXMAP) {
            g_maplen[g_nmap] = len;
            g_map[g_nmap++] = p;
        }
        L("mmap ion len=%zu prot=%d flags=0x%x off=%ld -> %s", len, prot, flags, (long)off,
          p == MAP_FAILED ? "FAILED" : "ok");
        return p;
    }
    return real_mmap(addr, len, prot, flags, fd, off);
}

/* EMU_GRALLOC names the gralloc module hw_get_module("gralloc") answers with. */
static const char* g_gralloc_path;
static void* g_gralloc_module;

int hw_get_module(const char* id, const void** module) {
    emu_init();
    if (!g_gralloc_path) g_gralloc_path = getenv("EMU_GRALLOC");
    if (!module) return -1;
    if (id && g_gralloc_path && !strcmp(id, "gralloc")) {
        if (!g_gralloc_module) {
            void* h = dlopen(g_gralloc_path, RTLD_NOW);
            if (h) {
                void* m = dlsym(h, "HMI");
                if (!m) m = dlsym(h, "HAL_MODULE_INFO_SYM");
                g_gralloc_module = m;
            }
        }
        if (g_gralloc_module) {
            *module = g_gralloc_module;
            L("hw_get_module(\"%s\") -> module", id);
            return 0;
        }
    }
    L("hw_get_module(\"%s\") -> -1", id ? id : "(null)");
    return -1;
}

int hw_get_module_by_class(const char* class_id, const char* inst, const void** module) {
    if (inst) return hw_get_module(class_id, module);
    return hw_get_module(class_id, module);
}

/* munmap: logged without the address (it differs per run), with the length and
 * the result, because the order of munmap/close/ion_free in a free path is part
 * of what the tests compare. */
int munmap(void* addr, size_t len) {
    int owned = 0, r;

    emu_init();
    for (int i = 0; i < g_nmap; i++)
        if (g_map[i] == addr) owned = 1;
    r = real_munmap(addr, len);
    /* Only what a blob can observe: its own mappings, and a munmap that failed
     * because the address is not in this process (the free path of a handle
     * that was never registered here). The loader's own unmaps at exit are not
     * part of the comparison. */
    if (owned)
        L("munmap ion len=%zu -> %d", len, r);
    else if (r)
        L("munmap foreign len=%zu -> %d", len, r);
    return r;
}

/* Logging and CallStack are stubbed: log lines are recorded, stack dumps dropped. */
int gfx_log_print(int prio, const char* tag, const char* fmt, ...) __asm__("__android_log_print");
int gfx_log_print(int prio, const char* tag, const char* fmt, ...) {
    va_list ap;

    emu_init();
    emu_env();
    if (!g_log) g_log = stderr;
    L("log prio=%d tag=%s", prio, tag ? tag : "(null)");
    fprintf(g_log, "  ");
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
    return 0;
}

void gfx_callstack_c1(void* self, const char* cls,
                      int line) __asm__("_ZN7android9CallStackC1EPKci");
void gfx_callstack_c1(void* self, const char* cls, int line) {
    (void)self;
    (void)cls;
    (void)line;
}
void gfx_callstack_d1(void* self) __asm__("_ZN7android9CallStackD1Ev");
void gfx_callstack_d1(void* self) {
    (void)self;
}

/* Addresses returned by modules are mapped to stable tokens by the drivers. */
int emu_is_mapped_word(unsigned int w) {
    void* p = (void*)(uintptr_t)w;
    for (int i = 0; i < g_nmap; i++)
        if (g_map[i] == p) return 1;
    return 0;
}

/* True if w points into a region this model handed to a blob (a mapped ion
 * buffer). Used to keep addresses out of the comparison while keeping every
 * constant - formats such as 0x7f000001, magic values, flags - visible. */
int emu_owns_word(unsigned int w) {
    for (int i = 0; i < g_nmap; i++) {
        uintptr_t b = (uintptr_t)g_map[i];
        if (w >= b && (uintptr_t)w < b + g_maplen[i]) return 1;
    }
    return 0;
}

/* A marker the driver can drop into this log, so that a sequence of syscalls
 * can be read against the case that produced it. Both sides call it, so it is
 * part of the comparison. */
void emu_mark(const char* what) {
    L("---- %s", what ? what : "");
}

/* The real descriptor behind a synthetic one, for SCM_RIGHTS. */
int emu_buffer_real_fd(int fd) {
    struct fakefd* f = lookup(fd);
    return f ? f->real : -1;
}

/* Adopt a buffer descriptor that arrived from another process: the kernel
 * picked its number, so it becomes both the synthetic and the real number, and
 * from here on mmap() of it maps the shared pages. Returns the descriptor or
 * -1. */
int emu_adopt_buffer_fd(int fd) {
    struct fakefd* f;
    if (fd < 0) return -1;
    f = lookup(fd);
    if (!f) {
        for (int i = 0; i < MAXFDS && !f; i++)
            if (!g_fd[i].used) f = &g_fd[i];
        if (!f) return -1;
        memset(f, 0, sizeof(*f));
        f->used = 1;
        f->node = NODE_ION;
        f->ref = fd;
    }
    f->real = fd;
    return fd;
}

int emu_mapped_index(unsigned int w) {
    void* p = (void*)(uintptr_t)w;
    for (int i = 0; i < g_nmap; i++)
        if (g_map[i] == p) return i;
    return -1;
}
