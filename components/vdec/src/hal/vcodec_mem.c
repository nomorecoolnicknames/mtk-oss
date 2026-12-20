// SPDX-License-Identifier: Apache-2.0
/*
 * Memory and cache helpers of the stock libvcodec_utility.so.
 *
 * The closed libvcodecdrv.so keeps its bitstream, work and picture buffers in
 * ION and asks this library to allocate, free, copy, flush and invalidate
 * them.  The 88-byte VAL_MEMORY_T it passes is the TEE-extended layout of
 * val_types_public.h:301-345 (AUDIT.md section 2); the fields the H.264 path
 * reads back are pvMemVa (offset 16) and pvAlignMemVa (offset 40).
 *
 * SPEC.md section 6 lists the stock instruction address behind each rule.
 */
#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "vcodec_abi.h"
#include "vcodec_hal.h"

/* libion_mtk.so, the phone's ION client (components/graphics/ion_mtk). */
extern int mt_ion_open(const char *name);
extern int ion_alloc_mm(int fd, size_t len, size_t align, unsigned int flags, int *handle);
extern int ion_share(int fd, int handle, int *share_fd);
extern void *ion_mmap(int fd, unsigned char *addr, size_t length, int prot, int flags,
                      int share_fd, off_t offset);
extern int ion_munmap(int fd, void *addr, size_t length);
extern int ion_share_close(int fd, int share_fd);
extern int ion_free(int fd, int handle);
extern int ion_custom_ioctl(int fd, unsigned int cmd, void *arg);

#define ION_CMD_SYSTEM 0
#define ION_CMD_MULTIMEDIA 1
/* ION_MM_CMDS and ION_SYS_CMDS, drivers/staging/android/ion/mtk/ion_drv.h:16-31;
 * the stock eVideoMemAlloc sends the same (0x50a4, 0x50dc). */
#define ION_MM_CONFIG_BUFFER 0
#define ION_SYS_GET_PHYS 1

/*
 * The ION module id the codec buffers are configured with.  The decoder id is
 * 7 (the stock utility passes it through to ion_custom_ioctl; SPEC.md 6.2).
 * The encoder id is unknown - no H.264 decoder path needs it - so the encoder
 * gets the same value and SPEC.md records the guess.
 */
#define ION_MODULE_ID_VDEC 7
#define ION_MODULE_ID_VENC 7

/* libion_mtk's custom-ioctl argument blocks start with the command word. */
struct ion_mm_config {
    int cmd;
    int handle;
    int module_id;
    uint32_t security;
    uint32_t coherent;
};

struct ion_sys_phys {
    int cmd;
    int handle;
    uint32_t pa;
    uint32_t len;
};

typedef struct {
    int cmd;
    int handle;
    uint32_t pa;
    uint32_t len;
} ion_phys_t;

static int s_ion_fd = -1;

static int ion_fd(void)
{
    if (s_ion_fd < 0)
        s_ion_fd = mt_ion_open("val_public");
    return s_ion_fd;
}

/*
 * Allocate one buffer and fill the record in `mem`.  This is the ION path of
 * eVideoMemAlloc (types 0..2); the non-cache /dev/Vcodec path is not used by
 * the H.264 decoder and is not implemented (SPEC.md section 6.4).
 */
static VAL_RESULT_T mem_alloc(VAL_MEMORY_T *mem)
{
    int fd = ion_fd();
    int share_fd = -1;
    void *va;
    struct ion_mm_config mm;
    ion_phys_t phys;

    if (fd < 0)
        return VAL_RESULT_INVALID_MEMORY;
    if (ion_alloc_mm(fd, (size_t)mem->u4MemSize, (size_t)mem->eAlignment, 3,
                     (int *)&mem->pIonBufhandle) != 0)
        return VAL_RESULT_INVALID_MEMORY;
    if (ion_share(fd, (int)(intptr_t)mem->pIonBufhandle, &share_fd) != 0) {
        ion_free(fd, (int)(intptr_t)mem->pIonBufhandle);
        return VAL_RESULT_INVALID_MEMORY;
    }
    mem->i4IonShareFd = (uint32_t)share_fd;
    va = ion_mmap(fd, NULL, (size_t)mem->u4MemSize, PROT_READ | PROT_WRITE, MAP_SHARED,
                  share_fd, 0);
    if (va == NULL || va == MAP_FAILED) {
        ion_share_close(fd, share_fd);
        ion_free(fd, (int)(intptr_t)mem->pIonBufhandle);
        return VAL_RESULT_INVALID_MEMORY;
    }
    mem->pvMemVa = va;
    mem->pvAlignMemVa = va;
    mm.cmd = ION_MM_CONFIG_BUFFER;
    mm.handle = (int)(intptr_t)mem->pIonBufhandle;
    mm.module_id = (mem->eMemCodec == VAL_MEM_CODEC_FOR_VDEC) ? ION_MODULE_ID_VDEC
                                                             : ION_MODULE_ID_VENC;
    mm.security = 0;
    mm.coherent = 0;
    if (ion_custom_ioctl(fd, ION_CMD_MULTIMEDIA, &mm) != 0)
        return VAL_RESULT_INVALID_MEMORY;
    memset(&phys, 0, sizeof(phys));
    phys.cmd = ION_SYS_GET_PHYS;
    phys.handle = (int)(intptr_t)mem->pIonBufhandle;
    if (ion_custom_ioctl(fd, ION_CMD_SYSTEM, &phys) != 0)
        return VAL_RESULT_INVALID_MEMORY;
    mem->pvMemPa = (VAL_VOID_T *)(uintptr_t)phys.pa;
    mem->pvAlignMemPa = mem->pvMemPa;
    return VAL_RESULT_NO_ERROR;
}

static void mem_free(VAL_MEMORY_T *mem)
{
    int fd = ion_fd();
    void *va = mem->pvMemVa;
    size_t size = (size_t)mem->u4MemSize;
    int share_fd = (int)mem->i4IonShareFd;
    int handle = (int)(intptr_t)mem->pIonBufhandle;

    /* The record lives inside the buffer it describes when the caller is the
     * HAL handle, so it is cleared before the buffer is unmapped. */
    mem->pvMemVa = NULL;
    mem->pvAlignMemVa = NULL;
    mem->i4IonShareFd = 0;
    mem->pIonBufhandle = NULL;
    if (fd < 0)
        return;
    if (va)
        ion_munmap(fd, va, size);
    if (share_fd)
        ion_share_close(fd, share_fd);
    if (handle)
        ion_free(fd, handle);
}

/*
 * The allocator the HAL uses for the handle.  It fills s_handle_mem, the
 * 88-byte record the caller copies into the handle and later hands back to
 * eVideoMemFree, exactly as the stock eHalInit does.
 */
VAL_MEMORY_T s_handle_mem;

void *vc_mem_alloc(size_t size, size_t align, int codec, unsigned long *pa)
{
    VAL_RESULT_T r;

    memset(&s_handle_mem, 0, sizeof(s_handle_mem));
    s_handle_mem.eMemType = VAL_MEM_TYPE_FOR_HW_CACHEABLE;
    s_handle_mem.u4MemSize = (VAL_ULONG_T)size;
    s_handle_mem.eAlignment = (VAL_MEM_ALIGN_T)align;
    s_handle_mem.eMemCodec = codec ? VAL_MEM_CODEC_FOR_VDEC : VAL_MEM_CODEC_FOR_VENC;
    r = mem_alloc(&s_handle_mem);
    if (r != VAL_RESULT_NO_ERROR)
        return NULL;
    if (pa)
        *pa = (unsigned long)(uintptr_t)s_handle_mem.pvMemPa;
    return s_handle_mem.pvMemVa;
}

VAL_RESULT_T eVideoMemAlloc(VAL_MEMORY_T *a_prParam, VAL_UINT32_T a_u4ParamSize)
{
    if (!a_prParam || a_u4ParamSize != sizeof(*a_prParam))
        return VAL_RESULT_INVALID_PARAMETER;
    if (a_prParam->u4MemSize == 0)
        return VAL_RESULT_INVALID_PARAMETER;
    if (a_prParam->eMemType > VAL_MEM_TYPE_FOR_HW_CACHEABLE_MCI) {
        /* The stock code falls back to VCODEC_ALLOC_NON_CACHE_BUFFER for these
         * types; no H.264 buffer uses them and the kernel side of that path
         * is a different allocation (SPEC.md 6.4). */
        return VAL_RESULT_INVALID_PARAMETER;
    }
    return mem_alloc(a_prParam);
}

VAL_RESULT_T eVideoMemFree(VAL_MEMORY_T *a_prParam, VAL_UINT32_T a_u4ParamSize)
{
    if (!a_prParam || a_u4ParamSize != sizeof(*a_prParam))
        return VAL_RESULT_INVALID_PARAMETER;
    if (!a_prParam->pvMemVa)
        return VAL_RESULT_INVALID_PARAMETER;
    mem_free(a_prParam);
    return VAL_RESULT_NO_ERROR;
}

VAL_RESULT_T eVideoMemSet(
        VAL_MEMORY_T *a_prParam,
        VAL_UINT32_T a_u4ParamSize,
        int a_i4SetValue,
        VAL_UINT32_T a_u4Size)
{
    if (!a_prParam || a_u4ParamSize != sizeof(*a_prParam) || !a_prParam->pvAlignMemVa)
        return VAL_RESULT_INVALID_PARAMETER;
    memset(a_prParam->pvAlignMemVa, a_i4SetValue, a_u4Size);
    return VAL_RESULT_NO_ERROR;
}

VAL_RESULT_T eVideoMemCpy(
        VAL_MEMORY_T *a_prParamDst,
        VAL_UINT32_T a_u4ParamDstSize,
        VAL_MEMORY_T *a_prParamSrc,
        VAL_UINT32_T a_u4ParamSrcSize,
        VAL_UINT32_T a_u4Size)
{
    if (!a_prParamDst || !a_prParamSrc || a_u4ParamDstSize != sizeof(*a_prParamDst) ||
        a_u4ParamSrcSize != sizeof(*a_prParamSrc))
        return VAL_RESULT_INVALID_PARAMETER;
    memcpy(a_prParamDst->pvAlignMemVa, a_prParamSrc->pvAlignMemVa, a_u4Size);
    return VAL_RESULT_NO_ERROR;
}

VAL_RESULT_T eVideoMemCmp(
        VAL_MEMORY_T *a_prParam,
        VAL_UINT32_T a_u4ParamSize,
        VAL_MEMORY_T *a_prParamSrc1,
        VAL_UINT32_T a_u4ParamSrc1Size,
        VAL_MEMORY_T *a_prParamSrc2,
        VAL_UINT32_T a_u4ParamSrc2Size,
        VAL_UINT32_T a_u4Size)
{
    (void)a_prParam;
    (void)a_u4ParamSize;
    (void)a_prParamSrc1;
    (void)a_u4ParamSrc1Size;
    (void)a_prParamSrc2;
    (void)a_u4ParamSrc2Size;
    (void)a_u4Size;
    return (VAL_RESULT_T)0; /* the stock function always returns 0 */
}

/*
 * Cache maintenance.  The stock code calls MTKM4UDrv::m4u_cache_sync on the
 * buffer's MVA (or on the whole M4U client when the record is NULL).  This
 * component configures no M4U port - the open driver writes the picture and
 * work-buffer physical addresses straight into the decoder registers and relies
 * on the buffers being non-cacheable, as the stock path also did - so there is
 * nothing to sync here.  SPEC.md section 6.5 and NOTES.md record this as a
 * functional gap that only a phone run can settle.
 */
VAL_RESULT_T eVideoFlushCache(VAL_MEMORY_T *a_prParam, VAL_UINT32_T a_u4ParamSize,
                              VAL_UINT32_T optype)
{
    (void)a_prParam;
    (void)a_u4ParamSize;
    (void)optype;
    return VAL_RESULT_NO_ERROR;
}

VAL_RESULT_T eVideoInvalidateCache(VAL_MEMORY_T *a_prParam, VAL_UINT32_T a_u4ParamSize,
                                   VAL_UINT32_T optype)
{
    (void)a_prParam;
    (void)a_u4ParamSize;
    (void)optype;
    return VAL_RESULT_NO_ERROR;
}
