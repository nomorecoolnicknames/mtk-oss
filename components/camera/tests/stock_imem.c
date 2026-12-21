// SPDX-License-Identifier: Apache-2.0
/*
 * Drives the phone's own libcamdrv.so IMemDrvImp through the same emulated /dev/ion, /proc/m4u
 * and /dev/camera-isp as the open buffer source (bufsrc_t.c), so tests/run.sh can compare the
 * kernel-visible sequences (SPEC.md §14). It uses only exported symbols - the mangled names come
 * from the library's .dynsym - and the IMEM_BUF_INFO layout of SPEC.md §14.1.
 *
 * The call shape mirrors bufsrc_t: two buffers allocated and mapped, a flush of the first and an
 * invalidate of the second, both released, then one larger buffer allocated, mapped and released.
 * The stock's import/free reference dance around mapPhyAddr, cacheSyncbyRange and freeVirtBuf
 * (SPEC.md §14.1) is its own bookkeeping; run.sh normalizes it away and compares the commands
 * both sides send to the kernel.
 *
 * Must run with the phone's own libraries on LD_LIBRARY_PATH (the stock libion_mtk.so among
 * them), not the open ones built into the test output directory; run.sh sets that up. If the
 * library cannot be loaded or driven here, this program says so and exits 3, and run.sh reports
 * the stock side as not run rather than pretending it matched.
 */
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef void *(*get_instance_fn)(void);
typedef int (*init_fn)(void *);
typedef int (*buf_fn)(void *, void *);       /* (this, IMEM_BUF_INFO *) */
typedef int (*sync_fn)(void *, int, void *); /* (this, IMEM_CACHECTRL_ENUM, IMEM_BUF_INFO *) */

/* IMEM_BUF_INFO as libcamdrv.so uses it (SPEC.md §14.1): +0 size, +4 memID, +8 virtAddr,
 * +0xc phyAddr, +0x10 security, +0x14 coherent, +0x18 uncached flag. The buffer here is
 * oversized and zeroed; only those fields are ever read or written. */
#define INFO_BYTES 64
#define INFO_SIZE 0x00
#define INFO_MEMID 0x04
#define INFO_VA 0x08
#define INFO_PA 0x0c
#define INFO_UNCACHED 0x18

static uint32_t info_u32(const uint8_t *info, int off)
{
    uint32_t v;

    memcpy(&v, info + off, sizeof(v));
    return v;
}

static void info_set_u32(uint8_t *info, int off, uint32_t v)
{
    memcpy(info + off, &v, sizeof(v));
}

int main(void)
{
    void *lib, *imp;
    get_instance_fn get_instance;
    init_fn init, uninit;
    buf_fn alloc_buf, map_phy, unmap_phy, free_buf;
    sync_fn cache_sync;
    uint8_t a[INFO_BYTES], b[INFO_BYTES], c[INFO_BYTES];
    int rc = 0;

    lib = dlopen("libcamdrv.so", RTLD_NOW);
    if (lib == NULL) {
        printf("stock: dlopen failed: %s\n", dlerror());
        return 3;
    }
    get_instance = (get_instance_fn)dlsym(lib, "_ZN10IMemDrvImp11getInstanceEv");
    init = (init_fn)dlsym(lib, "_ZN10IMemDrvImp4initEv");
    uninit = (init_fn)dlsym(lib, "_ZN10IMemDrvImp6uninitEv");
    alloc_buf = (buf_fn)dlsym(lib, "_ZN10IMemDrvImp12allocVirtBufEP13IMEM_BUF_INFO");
    map_phy = (buf_fn)dlsym(lib, "_ZN10IMemDrvImp10mapPhyAddrEP13IMEM_BUF_INFO");
    unmap_phy = (buf_fn)dlsym(lib, "_ZN10IMemDrvImp12unmapPhyAddrEP13IMEM_BUF_INFO");
    free_buf = (buf_fn)dlsym(lib, "_ZN10IMemDrvImp11freeVirtBufEP13IMEM_BUF_INFO");
    cache_sync =
        (sync_fn)dlsym(lib, "_ZN10IMemDrvImp16cacheSyncbyRangeE19IMEM_CACHECTRL_ENUMP13IMEM_BUF_INFO");
    if (!get_instance || !init || !uninit || !alloc_buf || !map_phy || !unmap_phy || !free_buf ||
        !cache_sync) {
        printf("stock: exported interface not found: %s\n", dlerror());
        return 3;
    }
    imp = get_instance();
    if (!imp) {
        printf("stock: getInstance returned NULL\n");
        return 3;
    }
    printf("stock: init ret=%d\n", init(imp));

    memset(a, 0, sizeof(a));
    memset(b, 0, sizeof(b));
    memset(c, 0, sizeof(c));
    info_set_u32(a, INFO_SIZE, 0x1000);
    info_set_u32(b, INFO_SIZE, 0x1000);
    info_set_u32(c, INFO_SIZE, 0x2000);
    /* uncached flag 0: the stock then allocates with ION flags 3 (cached, needs sync). */

    printf("stock: alloc A ret=%d\n", alloc_buf(imp, a));
    printf("stock: map A ret=%d\n", map_phy(imp, a));
    printf("stock: alloc B ret=%d\n", alloc_buf(imp, b));
    printf("stock: map B ret=%d\n", map_phy(imp, b));
    printf("stock: A memID=%d va_set=%d\n", (int32_t)info_u32(a, INFO_MEMID),
           info_u32(a, INFO_VA) != 0);
    printf("stock: A phyAddr=0x%x B phyAddr=0x%x\n", info_u32(a, INFO_PA), info_u32(b, INFO_PA));
    printf("stock: flush A ret=%d\n", cache_sync(imp, 0, a));
    printf("stock: invalidate B ret=%d\n", cache_sync(imp, 1, b));
    /* The ION path of unmapPhyAddr issues no kernel calls; it drops the stock's internal
     * record (disassembly at 0x2575e-0x257c4). */
    printf("stock: unmap A ret=%d\n", unmap_phy(imp, a));
    printf("stock: unmap B ret=%d\n", unmap_phy(imp, b));
    printf("stock: free A ret=%d\n", free_buf(imp, a));
    printf("stock: free B ret=%d\n", free_buf(imp, b));
    printf("stock: alloc C ret=%d\n", alloc_buf(imp, c));
    printf("stock: map C ret=%d\n", map_phy(imp, c));
    printf("stock: C phyAddr=0x%x\n", info_u32(c, INFO_PA));
    printf("stock: free C ret=%d\n", free_buf(imp, c));
    printf("stock: uninit ret=%d\n", uninit(imp));
    return rc;
}
