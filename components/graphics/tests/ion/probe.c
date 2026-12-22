// SPDX-License-Identifier: Apache-2.0
/*
 * ION kernel contract and API probe. The structures below are an independent
 * 32-bit copy of the kernel ABI so a wrong platform header cannot hide itself;
 * probe contract checks the emulator's answers against the kernel, probe api
 * compares the exported functions of stock and replacement libion_mtk.
 */
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

/* Board data only, not ABI: the contract's over-half-of-RAM allocation check
 * needs the board RAM the emulator's heap limit uses (see
 * contract_ram_bytes()). The ABI structures below stay an independent copy. */
#include "graphics_config.h"
#include "graphics_defaults.h"
#include "mtkoss_config.h"

/* Capability macros only (which exports the platform's stock libion_mtk.so
 * has); the ABI copies below stay independent of the platform header. */
#include "graphics_ion_exports.h"

/* ---- the kernel ABI a 32-bit process uses ------------------------------
 * uapi/ion.h for the four that are the same width in both ABIs, and
 * compat_ion.c:26-130 for the three the kernel translates. The ioctl number
 * carries the size of the structure, so these are *the* numbers a 32-bit
 * process must send; a 64-bit-sized one falls through compat_ion.c's switch
 * and reaches fs/compat_ioctl.c, which answers -ENOTTY.
 */
#define ION_IOC_MAGIC 'I'
struct ion_allocation_data32 {
    uint32_t len;
    uint32_t align;
    uint32_t heap_id_mask;
    uint32_t flags;
    int32_t handle;
};
struct ion_fd_data32 {
    int32_t handle;
    int32_t fd;
};
struct ion_handle_data32 {
    int32_t handle;
};
struct ion_custom_data32 {
    uint32_t cmd;
    uint32_t arg;
};
#define ION_IOC_ALLOC _IOWR(ION_IOC_MAGIC, 0, struct ion_allocation_data32)
#define ION_IOC_FREE _IOWR(ION_IOC_MAGIC, 1, struct ion_handle_data32)
#define ION_IOC_MAP _IOWR(ION_IOC_MAGIC, 2, struct ion_fd_data32)
#define ION_IOC_SHARE _IOWR(ION_IOC_MAGIC, 4, struct ion_fd_data32)
#define ION_IOC_IMPORT _IOWR(ION_IOC_MAGIC, 5, struct ion_fd_data32)
#define ION_IOC_CUSTOM _IOWR(ION_IOC_MAGIC, 6, struct ion_custom_data32)
#define ION_IOC_SYNC _IOWR(ION_IOC_MAGIC, 7, struct ion_fd_data32)

#define ION_CMD_SYSTEM 0
#define ION_CMD_MULTIMEDIA 1
#define ION_SYS_CACHE_SYNC 0
#define ION_SYS_GET_PHYS 1
#define ION_SYS_GET_CLIENT 2
#define ION_SYS_SET_HANDLE_BACKTRACE 3
#define ION_SYS_SET_CLIENT_NAME 4
#define ION_SYS_DMA_OP 5
#define ION_MM_CONFIG_BUFFER 0
#define ION_MM_SET_DEBUG_INFO 1
#define ION_MM_GET_DEBUG_INFO 2
#define ION_MM_SET_SF_BUF_INFO 3
#define ION_MM_GET_SF_BUF_INFO 4
#define ION_HEAP_MULTIMEDIA_MASK (1u << 10)
#define ION_HEAP_FB_MASK (1u << 11)
#define ION_HEAP_SYSTEM_CONTIG_MASK (1u << 1) /* mtk_ion.h ids are bit positions */

struct sys_cache_sync32 {
    int32_t handle;
    uint32_t va;
    uint32_t size;
    uint32_t sync_type;
};
struct sys_get_phys32 {
    int32_t handle;
    uint32_t phy_addr;
    uint32_t len;
};
struct sys_dma32 {
    int32_t handle;
    uint32_t va;
    uint32_t size;
    uint32_t dma_type;
    uint32_t dma_dir;
};
struct sys_data32 {
    uint32_t sys_cmd;
    union {
        struct sys_cache_sync32 cache_sync;
        struct sys_get_phys32 get_phys;
        uint32_t get_client;
        char client_name[16];
        struct sys_dma32 dma;
    };
};
struct mm_sf32 {
    int32_t handle;
    uint32_t info[16];
};
struct mm_data32 {
    uint32_t mm_cmd;
    union {
        struct {
            int32_t handle;
            int32_t eModuleID;
            uint32_t security;
            uint32_t coherent;
        } config;
        struct {
            int32_t handle;
            char dbg_name[16];
            uint32_t value1, value2, value3, value4;
        } dbg;
        struct mm_sf32 sf;
    };
};

static int g_fail;

static void check(const char* what, long got, long want) {
    int ok = got == want;

    if (!ok) g_fail++;
    printf("CONTRACT %-46s got=%-8ld want=%-8ld %s\n", what, got, want, ok ? "PASS" : "FAIL");
}

static void check64(const char* what, unsigned long got, unsigned long want) {
    int ok = got == want;

    if (!ok) g_fail++;
    printf("CONTRACT %-46s got=0x%lx want=0x%lx %s\n", what, got, want, ok ? "PASS" : "FAIL");
}

/* The board RAM the emulator's multimedia-heap limit uses, from the same
 * sources in the same order as tests/emu.c: the EMU_RAM override (bytes),
 * then the ram_bytes configuration key, then the platform default. */
static unsigned long long contract_ram_bytes(void) {
    const char* e = getenv("EMU_RAM");
    struct mtkoss_config* cfg;

    if (e) return strtoull(e, 0, 0);
    cfg = mtkoss_config_load(GRAPHICS_CONFIG_NAME);
    return (unsigned long long)mtkoss_config_int(cfg, GRAPHICS_CFG_RAM_BYTES,
                                                 (long)MTK_GRAPHICS_DEFAULT_RAM_BYTES);
}

/* ---- part A: the emulated device against the kernel -------------------- */
static int ion_open_dev(void) {
    int fd = open("/dev/ion", O_RDONLY);

    if (fd < 0) {
        printf("CONTRACT cannot open /dev/ion: %s\n", strerror(errno));
        g_fail++;
    }
    return fd;
}

static long call_alloc(int fd, struct ion_allocation_data32* d) {
    errno = 0;
    long r = ioctl(fd, ION_IOC_ALLOC, d);

    return r < 0 ? -errno : r;
}

static long call_free(int fd, int handle) {
    struct ion_handle_data32 d = {handle};

    errno = 0;
    long r = ioctl(fd, ION_IOC_FREE, &d);
    return r < 0 ? -errno : r;
}

static long call_share(int fd, int handle, int* out_fd) {
    struct ion_fd_data32 d = {handle, -1};

    errno = 0;
    long r = ioctl(fd, ION_IOC_SHARE, &d);
    *out_fd = d.fd;
    return r < 0 ? -errno : r;
}

static long call_import(int fd, int share_fd, int* out_handle) {
    struct ion_fd_data32 d = {-1, share_fd};

    errno = 0;
    long r = ioctl(fd, ION_IOC_IMPORT, &d);
    *out_handle = d.handle;
    return r < 0 ? -errno : r;
}

static long call_custom(int fd, unsigned cmd, void* arg) {
    struct ion_custom_data32 d = {cmd, (uint32_t)(uintptr_t)arg};

    errno = 0;
    long r = ioctl(fd, ION_IOC_CUSTOM, &d);
    return r < 0 ? -errno : r;
}

static void contract_numbers(void) {
    /* compat_ion.c:132-137 and uapi/ion.h:138-194 through _IOC of
     * include/uapi/asm-generic/ioctl.h:66-69 */
    check64("ioctl number ION_IOC_ALLOC", ION_IOC_ALLOC, 0xc0144900UL);
    check64("ioctl number ION_IOC_FREE", ION_IOC_FREE, 0xc0044901UL);
    check64("ioctl number ION_IOC_MAP", ION_IOC_MAP, 0xc0084902UL);
    check64("ioctl number ION_IOC_SHARE", ION_IOC_SHARE, 0xc0084904UL);
    check64("ioctl number ION_IOC_IMPORT", ION_IOC_IMPORT, 0xc0084905UL);
    check64("ioctl number ION_IOC_CUSTOM", ION_IOC_CUSTOM, 0xc0084906UL);
    check64("ioctl number ION_IOC_SYNC", ION_IOC_SYNC, 0xc0084907UL);
    check64("sizeof ion_allocation_data (32-bit)", sizeof(struct ion_allocation_data32), 20);
    check64("sizeof ion_custom_data (32-bit)", sizeof(struct ion_custom_data32), 8);
    check64("sizeof ion_sys_data (32-bit)", sizeof(struct sys_data32), 24);
    check64("sizeof ion_mm_data (32-bit)", sizeof(struct mm_data32), 72);
}

static void contract_fb(void) {
    /* --fb-run: EMU_FB_SIZE is set, so the framebuffer heap has a size and can
     * refuse. ion.c:583-597 walks the matching heaps, keeps the error and
     * returns the last one, so a mask with only the fb bit answers -ENOMEM
     * when the carveout is used up (ion_fb_heap.c:44-50, 150). */
    const char* sz = getenv("EMU_FB_SIZE");
    struct ion_allocation_data32 d;
    long big = 0, small;
    int fd = ion_open_dev();

    if (fd < 0) return;
    if (!sz) {
        printf("CONTRACT EMU_FB_SIZE is not set, fb cases skipped\n");
        g_fail++;
        return;
    }
    big = strtol(sz, 0, 0) + 4096; /* one page more than the heap has */
    memset(&d, 0, sizeof(d));
    d.len = 240 * 320 * 4;
    d.heap_id_mask = ION_HEAP_FB_MASK;
    if ((long)d.len > big) {
        long r = call_alloc(fd, &d);

        check("ALLOC from an exhausted fb heap", r, -ENOMEM);
    }
    memset(&d, 0, sizeof(d));
    d.len = big;
    d.heap_id_mask = ION_HEAP_FB_MASK;
    small = call_alloc(fd, &d);
    check("ALLOC one page more than the fb heap has", small, -ENOMEM);
    memset(&d, 0, sizeof(d));
    d.len = 4096;
    d.heap_id_mask = ION_HEAP_FB_MASK;
    small = call_alloc(fd, &d);
    if (small == 0) {
        check("ALLOC from the fb heap while it has room", 0, 0);
        check("FREE the fb heap buffer", call_free(fd, d.handle), 0);
        /* the pool came back: the same size allocates again
         * (ion_fb_heap_free -> gen_pool_free, ion_fb_heap.c:151-160) */
        memset(&d, 0, sizeof(d));
        d.len = 4096;
        d.heap_id_mask = ION_HEAP_FB_MASK;
        check("ALLOC again after freeing it", call_alloc(fd, &d), 0);
    } else {
        printf("CONTRACT fb heap refused a small allocation: %ld\n", small);
        g_fail++;
    }
    close(fd);
}

static void contract(void) {
    struct ion_allocation_data32 d;
    struct sys_data32 sys;
    struct mm_data32 mm;
    int fd, sfd = -1, h2;
    long r;
    void* p;

    contract_numbers();
    fd = ion_open_dev();
    if (fd < 0) return;

    /* ion.c:563-573: len is PAGE_ALIGNed first; a request that rounds to zero
     * fails with -EINVAL, and a request *larger* than 1 GiB fails with -EINVAL.
     * Exactly 1 GiB passes that test (the comparison is `len > 1024*1024*1024`,
     * ion.c:570) and then meets the heap's own limit. */
    memset(&d, 0, sizeof(d));
    d.len = 0;
    d.heap_id_mask = ION_HEAP_MULTIMEDIA_MASK;
    check("ALLOC len=0", call_alloc(fd, &d), -EINVAL);
    memset(&d, 0, sizeof(d));
    d.len = 1024u * 1024u * 1024u + 1;
    d.heap_id_mask = ION_HEAP_MULTIMEDIA_MASK;
    check("ALLOC len=1G+1", call_alloc(fd, &d), -EINVAL);
    /* The multimedia heap refuses an allocation larger than half of the
     * board RAM (ion_mm_heap.c: 3.18 :180-181, 4.9 :277-281, -ENOMEM). The
     * board RAM comes from contract_ram_bytes(), so the check follows the
     * board model instead of hardcoding one phone's RAM. The over-half
     * length is ram * 300 / 512: over half on any board, and exactly
     * 300 MiB on the 512 MiB reference board, which keeps that board's
     * contract log byte-identical. */
    {
        unsigned long long ram = contract_ram_bytes();
        unsigned long long over = ram * 300u / 512u;
        char name[128];

        snprintf(name, sizeof(name), "ALLOC len=1G exactly (over half of %llu MiB)", ram >> 20);
        memset(&d, 0, sizeof(d));
        d.len = 1024u * 1024u * 1024u;
        d.heap_id_mask = ION_HEAP_MULTIMEDIA_MASK;
        check(name, call_alloc(fd, &d),
              (1024ull * 1024u * 1024u > ram / 2) ? -ENOMEM : 0);
        snprintf(name, sizeof(name), "ALLOC len=%lluM (over half of %llu MiB)", over >> 20,
                 ram >> 20);
        memset(&d, 0, sizeof(d));
        d.len = (uint32_t)over;
        d.heap_id_mask = ION_HEAP_MULTIMEDIA_MASK;
        check(name, call_alloc(fd, &d), -ENOMEM);
    }

    /* ion.c:589-591: a mask that names no registered heap is -ENODEV, not
     * -EINVAL. The registerd ids are 1 (ion_drv.c:619), 10 (ion_drv.c:628)
     * and 11 (mtkfb.c:2765); id 2 is skipped (ion_drv.c:579-583). */
    memset(&d, 0, sizeof(d));
    d.len = 4096;
    d.heap_id_mask = 0;
    check("ALLOC heap mask 0", call_alloc(fd, &d), -ENODEV);
    memset(&d, 0, sizeof(d));
    d.len = 4096;
    d.heap_id_mask = 1u << 2; /* the carveout heap, not created here */
    check("ALLOC heap mask 0x4 (carveout, absent)", call_alloc(fd, &d), -ENODEV);
    memset(&d, 0, sizeof(d));
    d.len = 4096;
    d.heap_id_mask = 1u << 7;
    check("ALLOC heap mask 0x80 (no such heap)", call_alloc(fd, &d), -ENODEV);

    /* ion.c:563: one byte becomes one page */
    memset(&d, 0, sizeof(d));
    d.len = 1;
    d.heap_id_mask = ION_HEAP_MULTIMEDIA_MASK;
    r = call_alloc(fd, &d);
    check("ALLOC len=1 succeeds", r, 0);
    /* ion.c:518: the first handle id of a client is 1 */
    check("first handle id of this client", d.handle, 1);

    /* ion_mm_heap.c:175-177 and ion_fb_heap.c:113-114: an alignment above a
     * page is refused by the mm and fb heaps */
    memset(&sys, 0, sizeof(sys));
    sys.sys_cmd = ION_SYS_SET_CLIENT_NAME;
    memcpy(sys.client_name, "gfxprobe", 9);
    check("SET_CLIENT_NAME", call_custom(fd, ION_CMD_SYSTEM, &sys), 0);

    /* ion_drv.c:488-491: an unknown system command is -EFAULT */
    memset(&sys, 0, sizeof(sys));
    sys.sys_cmd = 9;
    check("CUSTOM SYSTEM unknown sys_cmd", call_custom(fd, ION_CMD_SYSTEM, &sys), -EFAULT);
    /* ion_drv.c:506-516 has no default branch: an unknown ION_CMDS value is 0 */
    check("CUSTOM unknown cmd=7", call_custom(fd, 7, &sys), 0);

    /* ion_drv.c:129-134: a by-range sync resolves the handle first, so a bogus
     * one is -EINVAL; ion_drv.c:252-274 never looks at the handle for the
     * whole-cache types */
    memset(&sys, 0, sizeof(sys));
    sys.sys_cmd = ION_SYS_CACHE_SYNC;
    sys.cache_sync.handle = 0x7ffffff;
    sys.cache_sync.sync_type = 5; /* FLUSH_BY_RANGE_USE_VA */
    check("CUSTOM SYSTEM cache sync, bad handle", call_custom(fd, ION_CMD_SYSTEM, &sys), -EINVAL);
    sys.cache_sync.sync_type = 8; /* FLUSH_ALL */
    check("CUSTOM SYSTEM cache sync flush_all, bad handle", call_custom(fd, ION_CMD_SYSTEM, &sys),
          0);

    /* ion_mm_heap.c:990-992: an unknown multimedia command is -EFAULT */
    memset(&mm, 0, sizeof(mm));
    mm.mm_cmd = 9;
    check("CUSTOM MULTIMEDIA unknown mm_cmd", call_custom(fd, ION_CMD_MULTIMEDIA, &mm), -EFAULT);
    /* ion_mm_heap.c:947/986: handle 0 is -EFAULT, a bogus one -EINVAL */
    memset(&mm, 0, sizeof(mm));
    mm.mm_cmd = ION_MM_SET_SF_BUF_INFO;
    check("CUSTOM MM SET_SF_BUF_INFO handle 0", call_custom(fd, ION_CMD_MULTIMEDIA, &mm), -EFAULT);
    mm.sf.handle = 0x7ffffff;
    check("CUSTOM MM SET_SF_BUF_INFO bad handle", call_custom(fd, ION_CMD_MULTIMEDIA, &mm),
          -EINVAL);

    /* ion.c:1573-1577 through compat_ion.c:820-823 and fs/compat_ioctl.c: a
     * request number this kernel does not know is -ENOTTY (errno 25), not
     * -EINVAL. The `_IOC_SIZE(cmd) > sizeof(data)` test of ion.c:1471 is in the
     * native handler, which a 32-bit process never reaches: compat_ioctl
     * routes by number, and an unknown one falls out at compat_ion.c:820. */
    errno = 0;
    r = ioctl(fd, _IOWR(ION_IOC_MAGIC, 9, struct ion_handle_data32), &d);
    check("unknown ion ioctl number", r < 0 ? -errno : r, -ENOTTY);
    errno = 0;
    {
        char big[64];

        r = ioctl(fd, _IOWR(ION_IOC_MAGIC, 9, big), big);
    }
    check("unknown ion ioctl with size 64", r < 0 ? -errno : r, -ENOTTY);
    /* and the number a *64-bit* process would send for ALLOC (the encoded size
     * is the 64-bit struct's 32 bytes, compat_ion.c:132) also misses the compat
     * switch, so a 32-bit process that used the wrong header gets -ENOTTY */
    errno = 0;
    r = ioctl(fd, 0xc0204900UL, &d);
    check("ALLOC with the 64-bit ioctl number", r < 0 ? -errno : r, -ENOTTY);

    /* ion.c:1510-1517: freeing handle 0 or an id that was never handed out */
    check("FREE handle 0", call_free(fd, 0), -EINVAL);
    check("FREE an id never handed out", call_free(fd, 0x7ffffff), -EINVAL);

    /* ion.c:1530-1534 */
    check("SHARE a bogus handle", call_share(fd, 0x7ffffff, &sfd), -EINVAL);

    /* ion.c:1546-1556 over dma-buf.c:386: the descriptor must be open */
    check("IMPORT the ion client fd", call_import(fd, fd, &h2), -EBADF);
    check("IMPORT a closed descriptor", call_import(fd, 40, &h2), -EBADF);

    /* ion.c:1537-1544: a shared buffer is a dma-buf descriptor */
    r = call_share(fd, d.handle, &sfd);
    check("SHARE a valid handle", r, 0);
    if (r == 0) {
        /* dma-buf.c:89-91: a mapping that runs past the buffer is -EINVAL */
        errno = 0;
        p = mmap(NULL, 8192, PROT_READ | PROT_WRITE, MAP_SHARED, sfd, 0);
        if (p != MAP_FAILED) {
            check("mmap more than the buffer holds", 0, -EINVAL);
            munmap(p, 8192);
        } else {
            check("mmap more than the buffer holds", -errno, -EINVAL);
        }
        errno = 0;
        p = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, sfd, 0);
        if (p == MAP_FAILED) {
            printf("CONTRACT mmap of the whole buffer failed: %s\n", strerror(errno));
            g_fail++;
        } else {
            check("mmap of the whole buffer", 0, 0);
            munmap(p, 4096);
        }
        /* ion.c:1384-1389: importing the same buffer again keeps the handle */
        h2 = call_import(fd, sfd, &h2);
        check("IMPORT the same buffer twice", h2, 0);
        check("  the second import keeps the handle id",
              call_import(fd, sfd, &h2) == 0 && h2 == 1 ? 1 : 0, 1);
        close(sfd);
    }
    /* /dev/ion itself has no mmap (ion.c:1627-1633) */
    errno = 0;
    p = mmap(NULL, 4096, PROT_READ, MAP_SHARED, fd, 0);
    check("mmap the ion client fd", p == MAP_FAILED ? -errno : 0, -ENODEV);

    /*
     * The two imports above returned the *same* handle with an extra reference
     * each (ion.c:1384-1389: ion_handle_lookup() on the buffer), so the id stays
     * allocated until all three references are gone. Free them one by one.
     */
    check("FREE the allocation reference", call_free(fd, d.handle), 0);
    check("FREE the second import reference", call_free(fd, d.handle), 0);
    check("FREE the last import reference", call_free(fd, d.handle), 0);
    check("FREE it once more", call_free(fd, d.handle), -EINVAL);
    /* ion.c:518 + c:408: ids are recycled lowest first, so 1 comes back */
    memset(&d, 0, sizeof(d));
    d.len = 4096;
    d.heap_id_mask = ION_HEAP_MULTIMEDIA_MASK;
    check("alloc after the free succeeds", call_alloc(fd, &d), 0);
    check("  the freed id 1 is handed out again", d.handle, 1);
    check("FREE it", call_free(fd, d.handle), 0);
    close(fd);
}

/* ---- part B: the exported interface of libion_mtk.so ------------------- */
typedef int (*open_t)(const char*);
typedef int (*alloc_t)(int, size_t, size_t, unsigned, int*);
typedef int (*share_t)(int, int, int*);
typedef int (*import_t)(int, int, int*);
typedef int (*free_t)(int, int);
typedef int (*custom_t)(int, unsigned, void*);
/* seven arguments, address second: see ion_mtk.c and the six callers in the
 * phone tree (libcam_utils 0x16422, libcamdrv, libdpframework 0x2c44a, ...) */
typedef void* (*mmap_t)(int, unsigned char*, size_t, int, int, int, long);
typedef int (*munmap_t)(int, void*, size_t);
typedef int (*share_close_t)(int, int);
typedef int (*sync_all_t)(int);
typedef int (*dma_t)(int, int, int);
/* four arguments, ion fd first: the blob stores r1 into the va field and r3
 * into the dma_dir field (.text:0xd50-0xd6e) and never writes the size word */
typedef int (*dma_va_t)(int, void*, size_t, int);
#if MTK_ION_HAS_FLUSH_RANGE
/* three arguments: the blob stores r1 into va, r2 into size and 5 into
 * dma_type (.text:0xdfc-0xe16) */
typedef int (*flush_range_va_t)(int, void*, size_t);
#endif

struct api {
    void* h;
    open_t mt_ion_open;
    alloc_t ion_alloc_mm, ion_alloc_syscontig;
#if MTK_ION_HAS_ALLOC_CAMERA
    alloc_t ion_alloc_camera;
#endif
    share_t ion_share;
    import_t ion_import;
    free_t ion_free;
    custom_t ion_custom_ioctl;
    mmap_t ion_mmap;
    munmap_t ion_munmap;
    share_close_t ion_share_close;
    sync_all_t ion_cache_sync_flush_all;
#if MTK_ION_HAS_FLUSH_RANGE
    sync_all_t ion_cache_sync_flush_range;
    flush_range_va_t ion_cache_sync_flush_range_va;
#endif
    dma_t ion_dma_map_area, ion_dma_unmap_area;
    dma_va_t ion_dma_map_area_va, ion_dma_unmap_area_va;
};

static int load_api(const char* path, struct api* a) {
    memset(a, 0, sizeof(*a));
    a->h = dlopen(path, RTLD_NOW);
    if (!a->h) {
        printf("dlopen %s failed: %s\n", path, dlerror());
        return -1;
    }
#define GET(f, n)                                    \
    do {                                             \
        *(void**)(&a->f) = dlsym(a->h, n);           \
        if (!a->f) printf("missing export %s\n", n); \
    } while (0)
    GET(mt_ion_open, "mt_ion_open");
    GET(ion_alloc_mm, "ion_alloc_mm");
    GET(ion_alloc_syscontig, "ion_alloc_syscontig");
#if MTK_ION_HAS_ALLOC_CAMERA
    GET(ion_alloc_camera, "ion_alloc_camera");
#endif
    GET(ion_share, "ion_share");
    GET(ion_import, "ion_import");
    GET(ion_free, "ion_free");
    GET(ion_custom_ioctl, "ion_custom_ioctl");
    GET(ion_mmap, "ion_mmap");
    GET(ion_munmap, "ion_munmap");
    GET(ion_share_close, "ion_share_close");
    GET(ion_cache_sync_flush_all, "ion_cache_sync_flush_all");
#if MTK_ION_HAS_FLUSH_RANGE
    GET(ion_cache_sync_flush_range, "ion_cache_sync_flush_range");
    GET(ion_cache_sync_flush_range_va, "ion_cache_sync_flush_range_va");
#endif
    GET(ion_dma_map_area, "ion_dma_map_area");
    GET(ion_dma_unmap_area, "ion_dma_unmap_area");
    GET(ion_dma_map_area_va, "ion_dma_map_area_va");
    GET(ion_dma_unmap_area_va, "ion_dma_unmap_area_va");
#undef GET
    return 0;
}

static void api(const char* path) {
    /* A NULL name is not in this list: the stock mt_ion_open() hands it to
     * strncpy(dst, NULL, 15) (.text:0xc58) and dies; mode "api-null" runs that
     * case on its own and the script asserts the difference on purpose. */
    static const char* names[] = {"probe", "fifteencharacte" /* 15 */, "sixteencharacte" /* 16 */};
    static const size_t sizes[] = {0, 1, 4096, 8192, 12288, 2 * 1024 * 1024, 4096 + 1};
    static const size_t aligns[] = {0, 1, 4096, 8192};
    struct api a;
    int i, j;

    if (load_api(path, &a)) return;
    for (i = 0; i < (int)(sizeof(names) / sizeof(names[0])); i++) {
        int fd = a.mt_ion_open(names[i]);
        int h = -1;

        printf("API mt_ion_open(%s) -> %s\n", names[i] ? names[i] : "NULL",
               fd >= 0 ? "fd" : "error");
        if (fd < 0) continue;
        for (j = 0; j < (int)(sizeof(sizes) / sizeof(sizes[0])); j++) {
            int r;

            r = a.ion_alloc_mm(fd, sizes[j], 0, 0, &h);
            printf("API ion_alloc_mm len=%zu -> ret=%d handle=%s\n", sizes[j], r,
                   r == 0 && h >= 0 ? "id" : "none");
            if (r == 0) {
                int sfd = -1;

                printf("  ion_share -> %d\n", a.ion_share(fd, h, &sfd));
                if (sfd >= 0) {
                    void* p = a.ion_mmap(fd, NULL, sizes[j] ? sizes[j] : 1, PROT_READ | PROT_WRITE,
                                         MAP_SHARED, sfd, 0);
                    printf("  ion_mmap -> %s\n", p ? "mapped" : "null");
                    if (p) printf("  ion_munmap -> %d\n", a.ion_munmap(fd, p, sizes[j]));
                    printf("  ion_share_close -> %d\n", a.ion_share_close(fd, sfd));
                }
                printf("  ion_free -> %d\n", a.ion_free(fd, h));
                printf("  ion_free again -> %d\n", a.ion_free(fd, h));
            }
            r = a.ion_alloc_syscontig(fd, sizes[j], 0, 0, &h);
            printf("API ion_alloc_syscontig len=%zu -> ret=%d handle=%s\n", sizes[j], r,
                   r == 0 && h >= 0 ? "id" : "none");
            if (r == 0) a.ion_free(fd, h);
#if MTK_ION_HAS_ALLOC_CAMERA
            r = a.ion_alloc_camera(fd, sizes[j], 0, 0, &h);
            printf("API ion_alloc_camera len=%zu -> ret=%d handle=%s\n", sizes[j], r,
                   r == 0 && h >= 0 ? "id" : "none");
            if (r == 0) a.ion_free(fd, h);
#endif
        }
        for (j = 0; j < (int)(sizeof(aligns) / sizeof(aligns[0])); j++) {
            int r = a.ion_alloc_mm(fd, 8192, aligns[j], 0, &h);

            printf("API ion_alloc_mm align=%zu -> ret=%d\n", aligns[j], r);
            if (r == 0) a.ion_free(fd, h);
        }
        h = -1;
        printf("API ion_alloc_mm heap full -> ret=%d\n",
               a.ion_alloc_mm(fd, 8 * 1024 * 1024, 0, 0, &h));
        {
            struct sys_data32 sys;
            struct mm_data32 mm;
            unsigned char buf[64];

            memset(&sys, 0, sizeof(sys));
            sys.sys_cmd = ION_SYS_SET_CLIENT_NAME;
            memcpy(sys.client_name, "probe2", 6);
            printf("API custom SET_CLIENT_NAME -> %d\n",
                   a.ion_custom_ioctl(fd, ION_CMD_SYSTEM, &sys));
            memset(&sys, 0, sizeof(sys));
            sys.sys_cmd = 9;
            printf("API custom unknown sys_cmd -> %d\n",
                   a.ion_custom_ioctl(fd, ION_CMD_SYSTEM, &sys));
            memset(&mm, 0, sizeof(mm));
            mm.mm_cmd = 9;
            printf("API custom unknown mm_cmd -> %d\n",
                   a.ion_custom_ioctl(fd, ION_CMD_MULTIMEDIA, &mm));
            memset(&mm, 0, sizeof(mm));
            mm.mm_cmd = ION_MM_SET_SF_BUF_INFO;
            printf("API custom SET_SF handle 0 -> %d\n",
                   a.ion_custom_ioctl(fd, ION_CMD_MULTIMEDIA, &mm));
            printf("API custom unknown cmd 7 -> %d\n", a.ion_custom_ioctl(fd, 7, &mm));
            memset(buf, 0, sizeof(buf));
            memcpy(buf, "sf", 2);
            mm.mm_cmd = ION_MM_SET_SF_BUF_INFO;
            mm.sf.handle = -1;
            printf("API custom SET_SF bad handle -> %d\n",
                   a.ion_custom_ioctl(fd, ION_CMD_MULTIMEDIA, &mm));
        }
        /* the YUV buffer path the codecs use: a real buffer, then the
         * mm-heap commands on it */
        h = -1;
        if (a.ion_alloc_mm(fd, 64 * 64 * 3 / 2, 0, 0, &h) == 0) {
            static const unsigned sfs[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
            struct mm_data32 mm;
            struct sys_data32 sys;
            int sfd = -1;

            memset(&mm, 0, sizeof(mm));
            mm.mm_cmd = ION_MM_SET_SF_BUF_INFO;
            mm.sf.handle = h;
            memcpy(mm.sf.info, sfs, sizeof(sfs));
            printf("API SET_SF_BUF_INFO(valid) -> %d\n",
                   a.ion_custom_ioctl(fd, ION_CMD_MULTIMEDIA, &mm));
            memset(&mm, 0, sizeof(mm));
            mm.mm_cmd = ION_MM_GET_SF_BUF_INFO;
            mm.sf.handle = h;
            printf("API GET_SF_BUF_INFO(valid) -> %d info=%u %u %u %u\n",
                   a.ion_custom_ioctl(fd, ION_CMD_MULTIMEDIA, &mm), mm.sf.info[0], mm.sf.info[1],
                   mm.sf.info[2], mm.sf.info[3]);
            memset(&mm, 0, sizeof(mm));
            mm.mm_cmd = ION_MM_CONFIG_BUFFER;
            mm.config.handle = h;
            mm.config.eModuleID = 1;
            printf("API CONFIG_BUFFER -> %d\n", a.ion_custom_ioctl(fd, ION_CMD_MULTIMEDIA, &mm));
            /* ion_mm_heap.c:780-793: the same buffer, another security value,
             * after the MVA exists: -ION_ERROR_CONFIG_LOCKED */
            printf("API CONFIG_BUFFER again, other security -> %d\n",
                   (mm.config.security = 1, a.ion_custom_ioctl(fd, ION_CMD_MULTIMEDIA, &mm)));
            memset(&sys, 0, sizeof(sys));
            sys.sys_cmd = ION_SYS_GET_PHYS;
            sys.get_phys.handle = h;
            printf("API GET_PHYS -> %d phy=%s len=%u\n",
                   a.ion_custom_ioctl(fd, ION_CMD_SYSTEM, &sys),
                   sys.get_phys.phy_addr ? "set" : "zero", sys.get_phys.len);
            memset(&sys, 0, sizeof(sys));
            sys.sys_cmd = ION_SYS_CACHE_SYNC;
            sys.cache_sync.handle = h;
            sys.cache_sync.sync_type = 5;
            printf("API CACHE_SYNC valid -> %d\n", a.ion_custom_ioctl(fd, ION_CMD_SYSTEM, &sys));
            sys.cache_sync.handle = 0x7ffffff;
            printf("API CACHE_SYNC bad handle -> %d\n",
                   a.ion_custom_ioctl(fd, ION_CMD_SYSTEM, &sys));
            printf("API cache_sync_flush_all -> %d\n", a.ion_cache_sync_flush_all(fd));
#if MTK_ION_HAS_FLUSH_RANGE
            printf("API cache_sync_flush_range -> %d\n", a.ion_cache_sync_flush_range(fd));
            printf("API cache_sync_flush_range_va -> %d\n",
                   a.ion_cache_sync_flush_range_va(fd, (void*)0x1000, 4096));
#endif
            printf("API dma_map_area dir0 -> %d\n", a.ion_dma_map_area(fd, h, 0));
            printf("API dma_unmap_area dir1 -> %d\n", a.ion_dma_unmap_area(fd, h, 1));
            /* 4 arguments, the ion fd first: a three-argument call would pass
             * 0 as the descriptor and map nothing */
            printf("API dma_map_area_va -> %d\n", a.ion_dma_map_area_va(fd, (void*)0, 4096, 2));
            printf("API dma_unmap_area_va -> %d\n", a.ion_dma_unmap_area_va(fd, (void*)0, 4096, 0));
            printf("API ion_share -> %d\n", a.ion_share(fd, h, &sfd));
            if (sfd >= 0) {
                int h3 = -1;

                printf("API ion_import -> %d same_handle=%s\n", a.ion_import(fd, sfd, &h3),
                       h3 == h ? "yes" : "no");
                a.ion_free(fd, h3);
                printf("API ion_share_close -> %d\n", a.ion_share_close(fd, sfd));
            }
            printf("API ion_free -> %d\n", a.ion_free(fd, h));
        }
        close(fd);
    }
}

/* NULL name: the stock faults, the replacement returns a descriptor (SPEC.md §10). */
static void api_null(const char* path) {
    struct api a;

    if (load_api(path, &a)) return;
    printf("API mt_ion_open(NULL) -> %s\n", a.mt_ion_open(NULL) >= 0 ? "fd" : "error");
}

int main(int argc, char** argv) {
    setvbuf(stdout, 0, _IONBF, 0);
    if (argc < 2) {
        printf("usage: probe contract | contract-fb | api | api-null <libion_mtk.so>\n");
        return 1;
    }
    if (!strcmp(argv[1], "contract"))
        contract();
    else if (!strcmp(argv[1], "contract-numbers"))
        contract_numbers();
    else if (!strcmp(argv[1], "contract-fb"))
        contract_fb();
    else if (!strcmp(argv[1], "api") && argc > 2)
        api(argv[2]);
    else if (!strcmp(argv[1], "api-null") && argc > 2)
        api_null(argv[2]);
    else {
        printf("unknown mode %s\n", argv[1]);
        return 1;
    }
    if (g_fail) printf("PROBE FAILED (%d contract cases)\n", g_fail);
    return g_fail ? 1 : 0;
}
