// SPDX-License-Identifier: Apache-2.0
/*
 * Gralloc module: private handle layout, allocation geometry, lock/unlock and
 * the extra device. SPEC.md §2-§5 has the ABI and the evidence.
 */
#include <stdbool.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include <hardware/gralloc.h>
#include <hardware/hardware.h>
#include <log/log.h>

#include "graphics_abi.h"
#include "graphics_ion.h"
#include "graphics_ion_client.h"

#define GRALLOC_NAME "gralloc"

/* ---- geometry --------------------------------------------------------- */
enum fmt_class {
    CLS_UNSUPPORTED,
    CLS_RGB32,
    CLS_RGB16,
    CLS_YUV15,
    CLS_YUYV,
    CLS_I420DI, /* MTK I420 for deinterlace: stride is the plain width */
    CLS_YUV20,  /* flexible 420: vertical stride is the plain height */
    CLS_YUV20B, /* block layouts: vertical stride is aligned to 32 */
};

/* The codec's other block formats, measured on the stock module (SPEC.md §3.2).
 * eighths: bytes per 8 pixels, 12 for 8-bit and 15 for 10-bit samples; the
 * size is that of W x (H + 1) pixels, or W x H and a compression table. */
static const struct block_format {
    int format;
    short stride_align, vstride_align; /* also of the handle's strides */
    short size_w_align, size_h_align;
    short eighths;
    bool table;
} block_formats[] = {
        {0x7f000002, 16, 32, 64, 64, 16, false}, {0x32315689, 16, 32, 64, 64, 15, false},
        {0x7f000004, 16, 32, 16, 32, 15, false}, {0x7f000005, 64, 64, 64, 64, 15, false},
        {0x10f, 16, 32, 64, 64, 12, true},       {0x7f000006, 16, 32, 16, 32, 15, true},
        {0x7f000007, 64, 64, 64, 64, 15, true},
};

static const struct block_format* block_format(int format) {
    for (size_t i = 0; i < sizeof(block_formats) / sizeof(block_formats[0]); i++)
        if (block_formats[i].format == format) return &block_formats[i];
    return NULL;
}

static enum fmt_class fmt_class(int format) {
    switch (format) {
        case GFX_FMT_RGBA_8888:
        case GFX_FMT_RGBX_8888:
        case GFX_FMT_BGRA_8888:
            return CLS_RGB32;
        case GFX_FMT_RGB_565:
            return CLS_RGB16;
        case GFX_FMT_YV12:
        case GFX_FMT_NV21:
            return CLS_YUV15;
        case GFX_FMT_YUYV:
        case GFX_FMT_YCbCr_422_I:
            return CLS_YUYV;
        case GFX_FMT_I420_DI:
        case GFX_FMT_YUV_PRIVATE_BLK:
            return CLS_I420DI;
        case GFX_FMT_YUV420_888:
            return CLS_YUV20;
        case GFX_FMT_YUV_PRIVATE:
        case GFX_FMT_NV12_BLK:
            return CLS_YUV20B;
        default:
            return CLS_UNSUPPORTED;
    }
}

static inline int align_up(int v, int a) {
    return (v + a - 1) / a * a;
}

struct geometry {
    int stride;          /* pixels per line, reported to the caller */
    int byte_stride;     /* bytes per line */
    int vstride;         /* vertical stride in the handle */
    int byte_2nd_stride; /* handle offsets 144/148, camera orientation only */
    int vertical_2nd_stride;
    size_t size; /* ion allocation length */
};

/* Geometry rules per format class are in SPEC.md §3. */
/*
 * IMPLEMENTATION_DEFINED (34) and YCbCr_420_888 (35) pick a layout from the
 * usage; the rewrite table is in SPEC.md §3.
 */
static int effective_format(int format, unsigned usage) {
    if (format == GFX_FMT_IMPLEMENTATION_DEFINED) {
        if (usage & 0x10000u) return GFX_FMT_YV12;
        if ((usage & 0x60100u) == 0x60100u) return GFX_FMT_YV12;
        if ((usage & 0x60800u) == 0x60800u) return GFX_FMT_YV12;
        if ((usage & 0x60000u) == 0x60000u) return GFX_FMT_YCbCr_422_I;
        return GFX_FMT_RGBA_8888;
    }
    if (format == GFX_FMT_YUV420_888) {
        if ((usage & 0x60100u) == 0x60100u) return GFX_FMT_YV12;
        if ((usage & 0x60800u) == 0x60800u) return GFX_FMT_YV12;
        if ((usage & 0x60000u) == 0x60000u) return GFX_FMT_YV12;
    }
    return format;
}

static int geometry(int w, int h, int format, unsigned usage, struct geometry* g) {
    enum fmt_class cls = fmt_class(format);
    const struct block_format* bf = block_format(format);
    int stride;

    if (cls == CLS_UNSUPPORTED && !bf) return -EINVAL;
    g->byte_2nd_stride = 0;
    g->vertical_2nd_stride = 0;

    if (bf) {
        size_t bw = (size_t)align_up(w, bf->size_w_align);
        size_t bh = (size_t)align_up(h, bf->size_h_align);

        g->stride = g->byte_stride = align_up(w, bf->stride_align);
        g->vstride = align_up(h, bf->vstride_align);
        if (bf->table)
            g->size = bw * bh * bf->eighths / 8 +
                      (size_t)align_up((int)(bw * bh / 256), 64) * 3 / 2 + 320;
        else
            g->size = bw * (bh + 1) * bf->eighths / 8;
        return 0;
    }

    /* the 420/422 formats need even dimensions in both directions */
    if ((cls == CLS_YUV15 || cls == CLS_YUYV || cls == CLS_I420DI) && ((w & 1) || (h & 1)))
        return -EINVAL;

    if (cls == CLS_RGB16 || cls == CLS_YUYV || (cls == CLS_RGB32 && (usage & GRALLOC_USAGE_HW_FB)))
        stride = align_up(w, 32);
    else
        stride = align_up(w, 16);

    switch (cls) {
        case CLS_RGB32:
            g->stride = stride;
            g->byte_stride = stride * 4;
            g->vstride = h;
            g->size = (size_t)g->byte_stride * h;
            break;
        case CLS_RGB16:
            g->stride = stride;
            g->byte_stride = stride * 2;
            g->vstride = h;
            g->size = (size_t)g->byte_stride * h;
            break;
        case CLS_YUV15:
            g->stride = stride;
            g->byte_stride = stride;
            g->vstride = h;
            g->size = (size_t)align_up(w, 32) * (align_up(h, 32) + 1) * 3 / 2;
            break;
        case CLS_YUYV:
            g->stride = stride;
            g->byte_stride = stride;
            g->vstride = align_up(h, 16) < 16 ? 16 : align_up(h, 16);
            g->byte_2nd_stride = 0;
            g->vertical_2nd_stride = 0;
            g->size = (size_t)(2 * stride + 2) * (g->vstride + 1);
            /* Camera-orientation buffers hold two swapped planes; sized as the
             * larger one and recorded in the two second-stride words (SPEC.md §3). */
            if (usage & GFX_USAGE_CAMERA_ORIENTATION) {
                size_t p0 = (size_t)2 * (align_up(w, 32) + 1) * (align_up(h, 16) + 1);
                size_t p1 = (size_t)2 * (align_up(h, 32) + 1) * (align_up(w, 16) + 1);

                g->size = p0 > p1 ? p0 : p1;
                /* The second-stride words of the orientation layout. */
                g->vertical_2nd_stride = align_up(w, 16);
                g->byte_2nd_stride = align_up(h, 32);
            }
            break;
        case CLS_I420DI:
            /* Deinterlace I420: unaligned stride and the 64-line block size. */
            g->stride = w;
            g->byte_stride = w;
            g->vstride = h;
            g->size = (size_t)(3 * align_up(w, 64) / 2) * (align_up(h, 64) + 1);
            break;
        case CLS_YUV20:
        case CLS_YUV20B:
            g->stride = stride;
            g->byte_stride = stride;
            g->vstride = (cls == CLS_YUV20B) ? align_up(h, 32) : h;
            g->size = (size_t)2 * align_up(w, 64) * (align_up(h, 64) + 1);
            break;
        default:
            return -EINVAL;
    }
    return 0;
}

/* ---- the module ------------------------------------------------------- */
struct gfx_gralloc_module {
    gralloc_module_t base;
    int ion_fd; /* offset 200 in the stock module */
    int fb_fd;  /* framebuffer path, unreachable here */
    struct gfx_extra_device* extra;
    pthread_mutex_t lock;
};

/* One module instance and one ION client per process (SPEC.md §2). */
extern struct gfx_gralloc_module HAL_MODULE_INFO_SYM;

static inline gfx_private_handle_t* priv(buffer_handle_t h) {
    return (gfx_private_handle_t*)h;
}

/* Log tags and messages match the stock module (SPEC.md §2). */
#define TAG_INFO "[MALI][Gralloc]"
#define TAG_WARN "[MALI][Gralloc-Warning]"
#define TAG_ERR "[MALI][Gralloc-ERROR]"

#define LOGI(...) __android_log_print(4, TAG_INFO, __VA_ARGS__)
#define LOGW(...) __android_log_print(5, TAG_WARN, __VA_ARGS__)
#define LOGE(...) __android_log_print(6, TAG_ERR, __VA_ARGS__)

/* Every entry point validates the four header fields and logs them on failure. */
static int is_valid(const gfx_private_handle_t* h) {
    if (h && h->version == GFX_HANDLE_VERSION && h->num_ints == GFX_HANDLE_NUM_INTS &&
        h->num_fds == GFX_HANDLE_NUM_FDS && h->magic == GFX_HANDLE_MAGIC)
        return 0;
    LOGE("gralloc");
    __android_log_print(6, "gralloc", "h : %p", h);
    __android_log_print(6, "gralloc", "h->version : %zd, %zd", (size_t)GFX_HANDLE_VERSION,
                        h ? (size_t)h->version : 0);
    __android_log_print(6, "gralloc", "h->numInts : %d, %d", GFX_HANDLE_NUM_INTS,
                        h ? h->num_ints : 0);
    __android_log_print(6, "gralloc", "h->numFds : %d, %d", GFX_HANDLE_NUM_FDS, h ? h->num_fds : 0);
    __android_log_print(6, "gralloc", "hnd->magic : 0x%x, 0x%x", GFX_HANDLE_MAGIC,
                        h ? (unsigned)h->magic : 0);
    return -EINVAL;
}

/* heap_flags bits: FB, UMP, ION, TEE-secure, secmem, hwcomposer-secure. */
#define HF_FB 0x01
#define HF_UMP 0x02
#define HF_ION 0x04
#define HF_SECURE 0x08
#define HF_SECMEM 0x10
#define HF_SECURE_HWC 0x20

/* Looks the module up with hw_get_module("gralloc") for the shared ION client. */
static struct gfx_gralloc_module* lookup_module(void) {
    const hw_module_t* mod = NULL;

    if (hw_get_module(GRALLOC_HARDWARE_MODULE_ID, &mod) || !mod) return NULL;
    return (struct gfx_gralloc_module*)(uintptr_t)mod;
}

/* ---- alloc backend ---------------------------------------------------- */
static int ion_client(struct gfx_gralloc_module* m) {
    if (m->ion_fd <= 0) {
        m->ion_fd = mt_ion_open(GRALLOC_NAME);
        if (m->ion_fd < 0) {
            int fd = m->ion_fd;
            m->ion_fd = 0;
            return fd;
        }
    }
    return m->ion_fd;
}

static int allocate(const struct gfx_gralloc_module* m, size_t size, unsigned usage,
                    gfx_private_handle_t** out) {
    unsigned flags = 0;
    unsigned heap = (usage & GRALLOC_USAGE_HW_FB) ? ION_HEAP_FB_MASK : ION_HEAP_MULTIMEDIA_MASK;
    ion_user_handle_t handle = 0;
    gfx_private_handle_t* h;
    int share_fd = -1;
    int ret;
    int ion_fd = m->ion_fd;

    /* Cached ION flags when software reads are common (SPEC.md §3). */
    if ((usage & GRALLOC_USAGE_SW_READ_MASK) == GRALLOC_USAGE_SW_READ_OFTEN)
        flags = ION_FLAG_CACHED | ION_FLAG_CACHED_NEEDS_SYNC;

    ret = ion_alloc(ion_fd, size, 0, heap, flags, &handle);
    if (ret && heap == ION_HEAP_FB_MASK) {
        heap = ION_HEAP_MULTIMEDIA_MASK;
        ret = ion_alloc(ion_fd, size, 0, heap, flags, &handle);
    }
    if (ret) return -1;

    ret = ion_share(ion_fd, handle, &share_fd);
    if (ret) {
        ion_free(ion_fd, handle);
        return -1;
    }

    h = calloc(1, GFX_HANDLE_SIZE);
    if (!h) {
        close(share_fd);
        ion_free(ion_fd, handle);
        return -ENOMEM;
    }

    h->version = 12; /* sizeof(native_handle_t) */
    h->num_fds = 1;
    h->num_ints = 34;
    h->fd = share_fd;
    h->ion_handle = handle;
    h->magic = GFX_HANDLE_MAGIC;
    h->heap_flags = (heap == ION_HEAP_FB_MASK) ? 0x24 : 0x04;
    h->usage = (int)usage;
    h->pid = (int)getpid();
    h->flag_100 = 1;

    /* Every non-protected buffer is mapped; map_flags carries 0x40000000. */
    if (!(usage & GRALLOC_USAGE_PROTECTED)) {
        void* base = mmap(NULL, size ? size : 1, PROT_READ | PROT_WRITE, MAP_SHARED, share_fd, 0);
        if (base == MAP_FAILED) {
            close(share_fd);
            ion_free(ion_fd, handle);
            free(h);
            return -1;
        }
        h->base = (int)(uintptr_t)base;
        h->map_flags = 0x40000000;
    }

    *out = h;
    return 0;
}

/* ---- alloc device ----------------------------------------------------- */
static int gpu_alloc(alloc_device_t* dev, int w, int h, int format, int usage,
                     buffer_handle_t* phandle, int* pstride) {
    struct gfx_gralloc_module* m = (struct gfx_gralloc_module*)dev->common.module;
    struct geometry g;
    gfx_private_handle_t* handle;
    size_t alloc_size;
    int ret;

    if (!phandle || !pstride) return -EINVAL;
    /* Unknown format is -EINVAL before the secure/zero-size rejection. */
    format = effective_format(format, (unsigned)usage);
    ret = geometry(w, h, format, (unsigned)usage, &g);
    if (ret) return ret;
    if (w <= 0 || h <= 0 || (usage & GFX_USAGE_SECURE)) return -1;
    /* NULL_BUFFER (usage bit 31) allocates a 1 KiB placeholder (SPEC.md §3). */
    alloc_size = g.size;
    if (usage < 0) alloc_size = 0x400;

    ret = ion_client(m);
    if (ret < 0) return -1;

    ret = allocate(m, alloc_size, (unsigned)usage, &handle);
    if (ret) return ret;

    handle->format = format;
    handle->format_copy = format;
    handle->byte_stride = g.byte_stride;
    /* size (52) is the ION length, size_2 (124) the computed geometry size. */
    handle->size = (int)alloc_size;
    handle->width = w;
    handle->height = h;
    handle->width_align = w;
    handle->height_align = h;
    handle->stride = g.stride;
    handle->vstride = g.vstride;
    handle->size_2 = (int)g.size;
    handle->vertical_2nd_stride = g.vertical_2nd_stride;
    handle->byte_2nd_stride = g.byte_2nd_stride;
    /* Word 100 is 1, 2, 3 or 4 from usage & 0x30000000 (SPEC.md §2). */
    switch ((unsigned)usage & 0x30000000u) {
        case 0x10000000u:
            handle->flag_100 = 3;
            break;
        case 0x20000000u:
            handle->flag_100 = 2;
            break;
        case 0x30000000u:
            handle->flag_100 = 4;
            break;
        default:
            handle->flag_100 = 1;
            break;
    }

    *pstride = g.stride;
    *phandle = (buffer_handle_t)handle;
    return 0;
}

/*
 * Free order is munmap, close, ion_free, zero the handle; errors are only
 * logged, as in the stock module (SPEC.md §4).
 */
static int gpu_free(alloc_device_t* dev, buffer_handle_t buffer) {
    struct gfx_gralloc_module* m = (struct gfx_gralloc_module*)dev->common.module;
    gfx_private_handle_t* h = priv(buffer);
    unsigned flags;

    if (is_valid(h)) {
        LOGE("%s:%d freeing invalid buffer %p, returning error", __func__, __LINE__, buffer);
        return -EINVAL;
    }
    flags = (unsigned)h->heap_flags;
    if (flags & HF_FB)
        LOGW("%s:%d framebuffer buffer %p freed through the alloc device", __func__, __LINE__,
             buffer);
    else if (flags & HF_UMP)
        LOGE("%s:%d Can't free ump memory for handle:%p. Not supported.", __func__, __LINE__,
             buffer);
    else if (flags & HF_ION) {
        if (h->base && munmap((void*)(uintptr_t)h->base, (size_t)h->size))
            LOGE("%s:%d Failed to munmap handle %p", __func__, __LINE__, buffer);
        LOGI("[-]hnd(%p), client(%d), share_fd(%d)", buffer, m->ion_fd, h->fd);
        close(h->fd);
        if (ion_free(m->ion_fd, h->ion_handle))
            LOGE("%s:%d Failed to ion_free( ion_client: %d ion_hnd: %x )", __func__, __LINE__,
                 m->ion_fd, h->ion_handle);
        memset(h, 0, GFX_HANDLE_SIZE);
    }
    free(h);
    return 0;
}

static int gpu_close(hw_device_t* dev) {
    free(dev);
    return 0;
}

/* registerBuffer imports and maps the dma-buf into this process's ION client. */
static int backend_register(struct gfx_gralloc_module* m, gfx_private_handle_t* h) {
    unsigned flags = (unsigned)h->heap_flags;
    void* p;

    if (!m) {
        LOGE("%s:%d Could not get gralloc module for handle: %p", __func__, __LINE__, h);
        return -ENOENT;
    }

    /* Secmem reference counting needs the TEE, which is absent here. */
    if (flags & HF_UMP) {
        /* UMP is not supported. */
        LOGE("%s:%d Gralloc does not support UMP. Unable to register UMP memory for handle %p",
             __func__, __LINE__, h);
        return -EINVAL;
    }
    if (!(flags & HF_ION)) {
        LOGE("%s:%d registering non-UMP buffer not supported", __func__, __LINE__);
        return -EINVAL;
    }
    if (m->ion_fd <= 0) {
        m->ion_fd = mt_ion_open(GRALLOC_NAME);
        if (m->ion_fd < 0) {
            int e = -m->ion_fd;
            LOGE("%s:%d Could not open ion device for handle: %p", __func__, __LINE__, h);
            return -e;
        }
    }
    /* ion_import failure is logged but not fatal; the mmap below is what matters. */
    if (ion_import(m->ion_fd, h->fd, &h->ion_handle))
        LOGE("%s:%d Failed to ion_import( ion_client: %d share_fd: %d )", __func__, __LINE__,
             m->ion_fd, h->fd);
    h->base = 0;
    p = mmap(NULL, (size_t)h->size ? (size_t)h->size : 1, PROT_READ | PROT_WRITE, MAP_SHARED, h->fd,
             0);
    if (p == MAP_FAILED) {
        LOGE("%s:%d mmap( share_fd:%d ) failed", __func__, __LINE__, h->fd);
        return -errno;
    }
    h->base = (int)(uintptr_t)p + h->offset;
    LOGI("[+]r_hnd(%p), client(%d), share_fd(%d)", h, m->ion_fd, h->fd);
    return 0;
}

/* Unmaps and frees the imported ION handle, logging failures. */
static void backend_unregister(struct gfx_gralloc_module* m, gfx_private_handle_t* h) {
    unsigned flags = (unsigned)h->heap_flags;

    if (!m) {
        LOGE("%s:%d Could not get gralloc module for handle: %p", __func__, __LINE__, h);
        return;
    }

    if (flags & HF_SECURE_HWC) return; /* gralloc_mtk_private_free_secure_buffer_hwc */
    if (flags & HF_SECMEM) return;     /* gralloc_free_secmem */
    if (flags & HF_UMP) {
        LOGE("%s:%d Can't unregister UMP buffer for handle %p. Not supported", __func__, __LINE__,
             h);
        return;
    }
    if (!(flags & HF_ION)) return;
    if (munmap((void*)(uintptr_t)h->base, (size_t)h->size))
        LOGE("%s:%d Could not munmap base:%p size:%d", __func__, __LINE__,
             (void*)(uintptr_t)h->base, h->size);
    if (m->ion_fd > 0 && ion_free(m->ion_fd, h->ion_handle))
        LOGE("%s:%d Failed to ion_free( ion_client: %d ion_hnd: %x )", __func__, __LINE__,
             m->ion_fd, h->ion_handle);
    LOGI("[-]r_hnd(%p), client(%d), share_fd(%d)", h, m->ion_fd, h->fd);
}

/* Unlock cache flush: ION_SYS_CACHE_SYNC with FLUSH_BY_RANGE_USE_VA, only for a
 * mapped buffer (SPEC.md §4). */
static void backend_sync(gfx_private_handle_t* h) {
    unsigned flags = (unsigned)h->heap_flags & (HF_UMP | HF_ION);
    ion_sys_data_t data;
    struct gfx_gralloc_module* m;

    if (flags == HF_UMP) {
        LOGE("%s:%d Buffer %p is UMP type but it is not supported", __func__, __LINE__, h);
        return;
    }
    if (flags != HF_ION) return;
    m = lookup_module();
    if (!m) {
        LOGE("%s:%d Could not get gralloc module for handle %p", __func__, __LINE__, h);
        return;
    }
    if (h->base == 0) {
        LOGI("abort to flush cache: hnd->base = 0x%x, hnd->offset = 0x%x", (unsigned)h->base,
             (unsigned)h->offset);
        return;
    }
    memset(&data, 0, sizeof(data));
    data.sys_cmd = ION_SYS_CACHE_SYNC;
    data.cache_sync_param.handle = h->ion_handle;
    data.cache_sync_param.va = (void*)(uintptr_t)h->base;
    data.cache_sync_param.size = (unsigned)h->size;
    data.cache_sync_param.sync_type = ION_CACHE_FLUSH_BY_RANGE_USE_VA;
    ion_custom_ioctl(m->ion_fd, ION_CMD_SYSTEM, &data);
}

/* ---- the gralloc_module_t methods ------------------------------------- */
static int gpu_register(gralloc_module_t const* module, buffer_handle_t buffer) {
    gfx_private_handle_t* h = priv(buffer);
    struct gfx_gralloc_module* m = lookup_module();
    unsigned flags;
    int ret;

    (void)module;
    if (is_valid(h)) {
        LOGE("%s:%d Registering invalid buffer %p, returning error", __func__, __LINE__, buffer);
        return -EINVAL;
    }
    if (h->pid == (int)getpid())
        LOGW("%s:%d Registering handle %p coming from the same process: %d.", __func__, __LINE__,
             buffer, h->pid);
    pthread_mutex_lock(&m->lock);
    flags = (unsigned)h->heap_flags;
    h->pid = (int)getpid();
    if (flags & HF_FB) {
        LOGE("%s:%d Can't register buffer %p as it is a framebuffer", __func__, __LINE__, buffer);
        pthread_mutex_unlock(&m->lock);
        return -EINVAL;
    }
    if (flags & (HF_UMP | HF_ION | HF_SECURE | HF_SECMEM | HF_SECURE_HWC))
        ret = backend_register(m, h);
    else {
        LOGE("%s:%d registering non-UMP buffer not supported. flags = %d", __func__, __LINE__,
             flags);
        ret = -EINVAL;
    }
    pthread_mutex_unlock(&m->lock);
    return ret;
}

static int gpu_unregister(gralloc_module_t const* module, buffer_handle_t buffer) {
    gfx_private_handle_t* h = priv(buffer);
    struct gfx_gralloc_module* m = lookup_module();
    unsigned flags;

    (void)module;
    if (is_valid(h)) {
        LOGE("%s:%d unregistering invalid buffer %p, returning error", __func__, __LINE__, buffer);
        return -EINVAL;
    }
    if (h->map_flags & ~0xc0000000)
        LOGE("%s:%d [unregister] handle %p still locked (state=%08x)", __func__, __LINE__, buffer,
             (unsigned)h->map_flags);
    flags = (unsigned)h->heap_flags;
    if (flags & HF_FB) {
        LOGE("%s:%d Can't unregister buffer %p as it is a framebuffer", __func__, __LINE__, buffer);
        return 0;
    }
    if (h->pid != (int)getpid()) {
        LOGE("%s:%d Trying to unregister buffer %p from process %d that was not created in current "
             "process: %d",
             __func__, __LINE__, buffer, h->pid, (int)getpid());
        return 0;
    }
    pthread_mutex_lock(&m->lock);
    if (flags & (HF_UMP | HF_ION | HF_SECURE | HF_SECMEM | HF_SECURE_HWC))
        backend_unregister(m, h);
    else
        LOGE("%s:%d Unregistering unknown buffer is not supported. Flags = %d", __func__, __LINE__,
             flags);
    h->base = 0;
    h->map_flags = 0;
    h->lock_usage = 0;
    pthread_mutex_unlock(&m->lock);
    return 0;
}

/* lock returns the handle's address; the rectangle is unused and the lock
 * usage is stored as usage & 0xf0. */
static int gpu_lock(gralloc_module_t const* module, buffer_handle_t buffer, int usage, int l, int t,
                    int w, int h_unused, void** vaddr) {
    gfx_private_handle_t* handle = priv(buffer);

    (void)module;
    (void)l;
    (void)t;
    (void)w;
    (void)h_unused;
    if (is_valid(handle)) {
        LOGE("%s:%d Locking invalid buffer %p, returning error", __func__, __LINE__, buffer);
        return -EINVAL;
    }
    /* Secure buffers cannot be mapped on this platform. */
    if (handle->heap_flags & HF_SECURE) {
        LOGI("SEC buffer %p does not support lock()", buffer);
        return -EINVAL;
    }
    if (handle->heap_flags & (HF_UMP | HF_ION)) handle->lock_usage = usage & 0xf0;
    if (!vaddr) return 0;
    if (usage & 0xff) *vaddr = (void*)(uintptr_t)handle->base;
    return 0;
}

static int gpu_unlock(gralloc_module_t const* module, buffer_handle_t buffer) {
    gfx_private_handle_t* handle = priv(buffer);

    (void)module;

    if (is_valid(handle)) {
        LOGE("%s:%d Unlocking invalid buffer %p, returning error", __func__, __LINE__, buffer);
        return -EINVAL;
    }
    if (handle->heap_flags & HF_SECURE) {
        LOGI("SEC buffer %p does not support unlock()", buffer);
        return -EINVAL;
    }
    if ((handle->heap_flags & (HF_UMP | HF_ION)) && handle->lock_usage && handle->usage >= 0)
        backend_sync(handle);
    return 0;
}

/* YUV plane layout for camera and codecs; the format table is in SPEC.md §4. */
static int gpu_lock_ycbcr(gralloc_module_t const* module, buffer_handle_t buffer, int usage, int l,
                          int t, int w, int h, struct android_ycbcr* ycbcr) {
    gfx_private_handle_t* handle = priv(buffer);
    int ystride, ysize, cstride, csize;

    (void)module;
    (void)l;
    (void)t;
    (void)w;
    (void)h;
    if (is_valid(handle)) {
        LOGE("%s:%d Locking invalid buffer %p, returning error", __func__, __LINE__, buffer);
        return -EINVAL;
    }
    /* Without CPU bits this is no lock but a question about the layout: the
     * planes come back as offsets from NULL.  Mesa imports YUV buffers this way;
     * the stock refuses it (SPEC.md section 10). */
    bool query = !(usage & 0xff);
    if (!query && (handle->heap_flags & (HF_UMP | HF_ION))) handle->lock_usage = usage & 0xf0;
    if (!ycbcr) {
        LOGE("%s:%d invalid ycbcr %p, returning error", __func__, __LINE__, (void*)ycbcr);
        return -EINVAL;
    }
    memset(ycbcr, 0, sizeof(*ycbcr));
    ycbcr->y = query || usage < 0 ? NULL : (void*)(uintptr_t)handle->base;
    ystride = handle->stride;
    ysize = handle->height * ystride;
    ycbcr->ystride = (size_t)ystride;

    switch (handle->format) {
        case GFX_FMT_NV21: /* 0x11, VU interleaved */
            ycbcr->chroma_step = 2;
            cstride = ((ystride / 2) + 15) & ~15;
            ycbcr->cstride = (size_t)cstride * 2;
            ycbcr->cb = (char*)ycbcr->y + ysize + 1;
            ycbcr->cr = (char*)ycbcr->y + ysize;
            break;
        case GFX_FMT_YV12: { /* 0x32315659, three planes, V before U */
            cstride = ((ystride / 2) + 15) & ~15;
            ycbcr->chroma_step = 1;
            ycbcr->cstride = (size_t)cstride;
            ycbcr->cr = (char*)ycbcr->y + ysize;
            ycbcr->cb = (char*)ycbcr->y + ysize + (size_t)handle->height * cstride / 2;
            break;
        }
        case GFX_FMT_YUV420_888: { /* 0x23, the layout comes from the sf_info */
            gfx_sf_info_t info;
            int vbs, a, calign, ch;

            memset(&info, 0, sizeof(info));
            gralloc_extra_query(buffer, GFX_GE_GET_SF_INFO, &info);
            vbs = info.videobuffer_status;
            if (vbs >= 0) {
                /* bit 31 clear: no valid layout, use the default */
                LOGI("lock_ycbcr: videobuffer_status is invalid, use default value");
                ycbcr->chroma_step = 1;
                cstride = ((ystride / 2) + 15) & ~15;
                ycbcr->cstride = (size_t)cstride;
            } else {
                /* Stride alignments from videobuffer_status bits 30-25, 24-19 and
                 * 18-13; Y is aligned to width, CbCr to height (SPEC.md §4). */
                a = (vbs >> 25) & 0x3f;
                calign = a ? 1 << a : 1;
                ystride = (-calign) & ((calign - 1) + handle->width);
                a = (vbs >> 19) & 0x3f;
                calign = a ? 1 << a : 1;
                ch = (-calign) & ((calign - 1) + handle->height);
                ysize = ystride * ch;
                a = (vbs >> 13) & 0x3f;
                calign = a ? 1 << a : 1;
                ycbcr->chroma_step = 1;
                cstride = (-calign) & ((calign - 1) + (ystride / 2));
                cstride *= (int)ycbcr->chroma_step;
                ycbcr->ystride = (size_t)ystride;
                ycbcr->cstride = (size_t)cstride;
            }
            csize = cstride * handle->height;
            /* Status bits 2..6 select the Cr/Cb order (0x08 = Cb first). */
            if ((info.status & 0x7c) == 8) {
                ycbcr->cb = (char*)ycbcr->y + ysize;
                ycbcr->cr = (char*)ycbcr->y + ysize + csize / 2;
            } else {
                ycbcr->cr = (char*)ycbcr->y + ysize;
                ycbcr->cb = (char*)ycbcr->y + ysize + csize / 2;
            }
            return 0;
        }
        case GFX_FMT_YUV_PRIVATE_BLK: /* 0x32315669: block layout, U before V */
            ycbcr->chroma_step = 1;
            cstride = ystride / 2;
            ycbcr->cstride = (size_t)cstride;
            ycbcr->cb = (char*)ycbcr->y + ysize;
            ycbcr->cr = (char*)ycbcr->y + ysize + (size_t)handle->height * cstride / 2;
            break;
        default:
            LOGI("invalid format 0x%x, returning error", (unsigned)handle->format);
            return -EINVAL;
    }
    return 0;
}

/* ---- extra device ----------------------------------------------------- */
static int extra_query(void* dev, buffer_handle_t buffer, int attribute, void* out);
static int extra_perform(void* dev, buffer_handle_t buffer, int attribute, void* in)
        __attribute__((unused));

static int extra_close(hw_device_t* dev) {
    free(dev);
    return 0;
}

static int sf_info_ioctl(gfx_private_handle_t* h, int cmd, gfx_sf_info_t* info) {
    ion_mm_data_t data;
    struct gfx_gralloc_module* m = &HAL_MODULE_INFO_SYM;

    if (ion_client(m) < 0) return -1;
    memset(&data, 0, sizeof(data));
    data.mm_cmd = cmd;
    data.sf_buf_info_param.handle = h->ion_handle;
    memcpy(data.sf_buf_info_param.info, info, sizeof(data.sf_buf_info_param.info));
    if (ion_custom_ioctl(m->ion_fd, ION_CMD_MULTIMEDIA, &data)) return -1;
    if (cmd == ION_MM_GET_SF_BUF_INFO) memcpy(info, data.sf_buf_info_param.info, sizeof(*info));
    return 0;
}

static int extra_query(void* dev, buffer_handle_t buffer, int attribute, void* out) {
    gfx_private_handle_t* h = (gfx_private_handle_t*)buffer;
    int* iout = (int*)out;

    (void)dev;
    /* A NULL handle or output is refused with -EIO; the stock faults on the
     * output pointer (SPEC.md §5, deliberate differences). */
    if (!h || !out) return -EIO;
    if (h->magic != GFX_HANDLE_MAGIC) return -EINVAL;

    switch (attribute) {
        case GFX_GE_GET_ION_FD:
            if (!(h->heap_flags & 0x4)) return -EIO;
            *iout = h->fd;
            return 0;
        case GFX_GE_GET_FB_MVA:
            return GFX_GE_NOT_SUPPORTED;
        case GFX_GE_GET_SECURE_HANDLE:
            if (!(h->heap_flags & 0x8)) return -EIO;
            *iout = h->secure_handle;
            return 0;
        case GFX_GE_GET_ION_CLIENT:
        case GFX_GE_GET_ION_HANDLE:
            /* Not implemented by the stock dispatcher. */
            return -EIO;
        case GFX_GE_GET_WIDTH:
            *iout = h->width;
            return 0;
        case GFX_GE_GET_HEIGHT:
            *iout = h->height;
            return 0;
        case GFX_GE_GET_STRIDE:
            *iout = h->stride;
            return 0;
        case GFX_GE_GET_VERTICAL_STRIDE:
            *iout = h->vstride;
            return 0;
        case GFX_GE_GET_ALLOC_SIZE:
            /* Geometry size word; differs from size only for NULL_BUFFER. */
            *iout = h->size_2;
            return 0;
        case GFX_GE_GET_FORMAT:
            *iout = h->format;
            return 0;
        case GFX_GE_GET_USAGE:
            *iout = h->usage;
            return 0;
        case GFX_GE_GET_VERTICAL_2ND_STRIDE:
            /* Second-plane strides of a camera-orientation buffer. */
            *iout = h->vertical_2nd_stride;
            return 0;
        case GFX_GE_GET_BYTE_2ND_STRIDE:
            *iout = h->byte_2nd_stride;
            return 0;
        case GFX_GE_GET_SF_INFO: {
            /* Read sf_info; if its magic is absent answer a freshly initialised
             * structure with the magic stamped (SPEC.md §5). */
            gfx_sf_info_t info;

            memset(&info, 0, sizeof(info));
            if (sf_info_ioctl(h, ION_MM_GET_SF_BUF_INFO, &info)) return -7;
            if (info.magic != GFX_GE_SF_INFO_MAGIC) {
                /* Default structure, including the YUV BT.601 status bit. */
                gralloc_extra_sf_init((buffer_handle_t)h, &info);
                info.magic = GFX_GE_SF_INFO_MAGIC;
            }
            memcpy(out, &info, sizeof(info));
            return 0;
        }
        case GFX_GE_GET_ION_DEBUG: {
            ion_mm_data_t data;
            struct gfx_gralloc_module* m = &HAL_MODULE_INFO_SYM;
            int* o = out;
            if (ion_client(m) < 0) return -EIO;
            memset(&data, 0, sizeof(data));
            data.mm_cmd = ION_MM_GET_DEBUG_INFO;
            data.buf_debug_info_param.handle = h->ion_handle;
            if (ion_custom_ioctl(m->ion_fd, ION_CMD_MULTIMEDIA, &data)) return -EIO;
            o[0] = (int)data.buf_debug_info_param.value1;
            o[1] = (int)data.buf_debug_info_param.value2;
            o[2] = (int)data.buf_debug_info_param.value3;
            o[3] = (int)data.buf_debug_info_param.value4;
            memcpy(o + 4, data.buf_debug_info_param.dbg_name, ION_MM_DBG_NAME_LEN);
            return 0;
        }
        case GFX_GE_GET_SECURE_HANDLE_HWC: {
            /* Answer sf_info word 12 when set, -5 otherwise. */
            gfx_sf_info_t info;

            memset(&info, 0, sizeof(info));
            if (sf_info_ioctl(h, ION_MM_GET_SF_BUF_INFO, &info)) return -EIO;
            if (!info.secure_handle_hwc) return -EIO;
            *iout = (int)info.secure_handle_hwc;
            return 0;
        }
        case GFX_GE_GET_ROTATE_INFO: /* 103 */
            return -EIO;
        case GFX_GE_GET_GPU_COMPRESSION_INFO: /* 104 */
            return -EIO;
        case GFX_GE_GET_ORIENTATION: {
            /* Answer bits 3..5 of status2; 0 on failure. */
            gfx_sf_info_t info;

            memset(&info, 0, sizeof(info));
            sf_info_ioctl(h, ION_MM_GET_SF_BUF_INFO, &info);
            *iout = info.status2 ? (int)(((unsigned)info.status2 & 0x38u) >> 3) : 0;
            return 0;
        }
        default:
            return -EIO;
    }
}

static int extra_perform(void* dev, buffer_handle_t buffer, int attribute, void* in) {
    gfx_private_handle_t* h = (gfx_private_handle_t*)buffer;
    ion_mm_data_t data;
    struct gfx_gralloc_module* m = &HAL_MODULE_INFO_SYM;

    (void)dev;
    /* A NULL handle answers -5, like an unknown attribute. */
    if (!h) return -EIO;

    switch (attribute) {
        case GFX_GE_SET_SF_INFO:
            /* Input must start with the sf_info magic, else -5. */
            if (!in) return -EIO;
            if (((const unsigned*)in)[0] != GFX_GE_SF_INFO_MAGIC) return -EIO;
            return sf_info_ioctl(h, ION_MM_SET_SF_BUF_INFO, in) ? -EIO : 0;
        case GFX_GE_SET_ION_DEBUG: {
            int* o = (int*)in;

            /* Module lookup then SET_DEBUG_INFO; any failure is -7. */
            if (!in) return -EIO;
            if (!lookup_module() || ion_client(m) < 0) return -7;
            memset(&data, 0, sizeof(data));
            data.mm_cmd = ION_MM_SET_DEBUG_INFO;
            data.buf_debug_info_param.handle = h->ion_handle;
            data.buf_debug_info_param.value1 = (unsigned)o[0];
            data.buf_debug_info_param.value2 = (unsigned)o[1];
            data.buf_debug_info_param.value3 = (unsigned)o[2];
            data.buf_debug_info_param.value4 = (unsigned)o[3];
            memcpy(data.buf_debug_info_param.dbg_name, o + 4, ION_MM_DBG_NAME_LEN);
            if (ion_custom_ioctl(m->ion_fd, ION_CMD_MULTIMEDIA, &data)) return -7;
            return 0;
        }
        case GFX_GE_ALLOC_SECURE_BUFFER_HWC: {
            /* ION check, sf_info read, already-secure check (-6), then the TEE
             * allocation which fails -7 without libsec_mem.so (SPEC.md §5). */
            gfx_sf_info_t info;

            if (!(h->fd >= 0 && (h->heap_flags & 0x4))) return -EIO;
            memset(&info, 0, sizeof(info));
            if (sf_info_ioctl(h, ION_MM_GET_SF_BUF_INFO, &info)) return -7;
            if (info.secure_handle_hwc || h->secure_handle) return -6;
            return -7; /* no TEE: gralloc_alloc_sec_buf cannot succeed here */
        }
        case GFX_GE_FREE_SECURE_BUFFER_HWC:
            return 0;
        case GFX_GE_SET_ORIENTATION: {
            /* ION check (1), sf_info read (its code on failure), then write the
             * orientation bits only when they change status2. The exact bit
             * layout is unknown, so no write is done (SPEC.md §11). */
            gfx_sf_info_t info;
            uint32_t before;

            if (!(h->fd >= 0 && (h->heap_flags & 0x4))) return 1;
            memset(&info, 0, sizeof(info));
            if (sf_info_ioctl(h, ION_MM_GET_SF_BUF_INFO, &info)) return -7;
            before = (uint32_t)info.status2;
            if (before == (before & ~0x38u)) return 0; /* would not change: no write */
            (void)sf_info_ioctl(h, ION_MM_SET_SF_BUF_INFO, &info);
            return 0;
        }
        default:
            /* 105 (SET_HDR_INFO) is not in the blob's switch either: it falls out
             * at 0x4e6c, which logs and answers -5 like any unknown attribute. */
            return -EIO;
    }
}

static int extra_open(struct hw_module_t const* module, const char* id, struct hw_device_t** dev) {
    struct gfx_extra_device* e;

    (void)module;
    if (!id || strcmp(id, "extra")) return -EINVAL;
    e = calloc(1, sizeof(*e));
    if (!e) return -ENOMEM;
    e->common.tag = HARDWARE_DEVICE_TAG;
    e->common.module = (struct hw_module_t*)module;
    e->common.close = extra_close;
    /* Only query and perform are installed; the deprecated slots stay NULL. */
    e->query = extra_query;
    e->perform = extra_perform;
    HAL_MODULE_INFO_SYM.extra = e;
    *dev = &e->common;
    return 0;
}

static int device_open(struct hw_module_t const* module, const char* id, struct hw_device_t** dev) {
    if (!id) return -EINVAL;
    if (!strcmp(id, "extra")) return extra_open(module, id, dev);
    if (strcmp(id, GRALLOC_HARDWARE_GPU0)) return -EINVAL;
    {
        alloc_device_t* d = calloc(1, sizeof(*d));
        if (!d) return -ENOMEM;
        /* Opening the ION client fails device open if /dev/ion is absent. */
        if (ion_client(&HAL_MODULE_INFO_SYM) < 0) {
            free(d);
            return -1;
        }
        d->common.tag = HARDWARE_DEVICE_TAG;
        d->common.version = 0;
        d->common.module = (struct hw_module_t*)module;
        d->common.close = gpu_close;
        d->alloc = gpu_alloc;
        d->free = gpu_free;
        *dev = &d->common;
    }
    return 0;
}

static struct hw_module_methods_t g_methods = {
        .open = device_open,
};

/* HAL_MODULE_INFO_SYM is "HMI" in hardware.h; the stock module uses the same. */
struct gfx_gralloc_module HAL_MODULE_INFO_SYM = {
        .base =
                {
                        .common =
                                {
                                        .tag = HARDWARE_MODULE_TAG,
                                        .module_api_version = GRALLOC_MODULE_API_VERSION_0_1,
                                        .hal_api_version = 0,
                                        .id = GRALLOC_HARDWARE_MODULE_ID,
                                        .name = "Graphics Memory Allocator Module",
                                        .author = "ARM Ltd.",
                                        .methods = &g_methods,
                                },
                        .registerBuffer = gpu_register,
                        .unregisterBuffer = gpu_unregister,
                        .lock = gpu_lock,
                        .unlock = gpu_unlock,
                        .lock_ycbcr = gpu_lock_ycbcr,
                        /* The remaining method slots stay NULL, like the stock module. */
                },
};

/* static checks: other blobs index these structs by hand */
_Static_assert(sizeof(struct hw_device_t) == 64, "hw_device_t grew: fix the ABI");
_Static_assert(offsetof(gfx_extra_device_t, query) == 88, "extra device query offset");
_Static_assert(offsetof(gfx_extra_device_t, perform) == 92, "extra device perform offset");
_Static_assert(offsetof(gfx_private_handle_t, stride) == 72, "handle stride offset");
_Static_assert(offsetof(gfx_private_handle_t, vstride) == 120, "handle vstride offset");
_Static_assert(sizeof(gfx_private_handle_t) == GFX_HANDLE_SIZE, "handle size");
