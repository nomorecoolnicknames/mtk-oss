// SPDX-License-Identifier: Apache-2.0
#ifndef MTK_GRAPHICS_ABI_H
#define MTK_GRAPHICS_ABI_H

/*
 * Private userspace ABI shared with the stock graphics consumers.
 * Layouts and values are specified in SPEC.md.
 */

#include <hardware/gralloc.h>
#include <hardware/hardware.h>
#include <stdint.h>
#include <system/window.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GFX_FMT_RGBA_8888 0x1
#define GFX_FMT_RGBX_8888 0x2
#define GFX_FMT_RGB_565 0x4
#define GFX_FMT_BGRA_8888 0x5
#define GFX_FMT_NV21 0x11
#define GFX_FMT_YCbCr_422_I 0x14
#define GFX_FMT_IMPLEMENTATION_DEFINED 0x22
#define GFX_FMT_YUV420_888 0x23
#define GFX_FMT_YUYV 0x10c
#define GFX_FMT_I420_DI 0x10d
#define GFX_FMT_YV12 0x32315659
#define GFX_FMT_YUV_PRIVATE_BLK 0x32315669
#define GFX_FMT_YUV_PRIVATE 0x32315679
#define GFX_FMT_NV12_BLK 0x7f000001

#define GFX_USAGE_SECURE 0x01000000u
#define GFX_USAGE_CAMERA_ORIENTATION 0x02000000u
#define GFX_USAGE_CAMERA 0x04000000u
#define GFX_USAGE_NULL_BUFFER 0x80000000u

#define GFX_HANDLE_MAGIC 0x03141592
#define GFX_HANDLE_VERSION 12
#define GFX_HANDLE_NUM_INTS 34
#define GFX_HANDLE_NUM_FDS 1

#define GFX_HANDLE_SIZE 152

/* 152-byte private handle; offsets are listed in SPEC.md §2. */
typedef struct gfx_private_handle {
    int version;
    int num_fds;
    int num_ints;
    int fd;
    int ion_handle;
    int magic;
    int format;
    int reserved_28;
    int format_copy;
    int reserved_36;
    int byte_stride;
    int heap_flags;
    int usage;
    int size;
    int width;
    int height;
    int width_align;
    int height_align;
    int stride;
    int reserved_76;
    int base;
    int reserved_84;
    int map_flags;
    int lock_usage;
    int pid;
    int flag_100;
    int reserved_104;
    int reserved_108;
    int offset;
    int reserved_116;
    int vstride;
    int size_2;
    int secure_handle;
    int reserved_132;
    int reserved_136;
    int reserved_140;
    int vertical_2nd_stride;
    int byte_2nd_stride;
} gfx_private_handle_t;

/* Extra device published by the gralloc module as open("extra"), SPEC.md §5. */
typedef struct gfx_extra_device {
    struct hw_device_t common;
    int (*getIonFd)(void* dev, buffer_handle_t h, int* idx, int* num);
    int (*getBufInfo)(void* dev, buffer_handle_t h, void* info);
    int (*getSecureBuffer)(void* dev, buffer_handle_t h, int* type, int* hb);
    int (*setBufParameter)(void* dev, buffer_handle_t h, int mask, int value);
    int (*getMVA)(void* dev, buffer_handle_t h, int32_t* mva);
    int (*setBufInfo)(void* dev, buffer_handle_t h, const char* str);
    int (*query)(void* dev, buffer_handle_t h, int attribute, void* out);
    int (*perform)(void* dev, buffer_handle_t h, int attribute, void* in);
    void* reserved[2];
} gfx_extra_device_t;

enum {
    GFX_GE_GET_ION_FD = 1,
    GFX_GE_GET_FB_MVA,
    GFX_GE_GET_SECURE_HANDLE,
    GFX_GE_GET_ION_CLIENT,
    GFX_GE_GET_ION_HANDLE,
    GFX_GE_GET_WIDTH = 10,
    GFX_GE_GET_HEIGHT,
    GFX_GE_GET_STRIDE,
    GFX_GE_GET_VERTICAL_STRIDE,
    GFX_GE_GET_ALLOC_SIZE,
    GFX_GE_GET_FORMAT,
    GFX_GE_GET_USAGE,
    GFX_GE_GET_VERTICAL_2ND_STRIDE,
    GFX_GE_GET_BYTE_2ND_STRIDE,
    GFX_GE_GET_SF_INFO = 100,
    GFX_GE_GET_ION_DEBUG,
    GFX_GE_GET_SECURE_HANDLE_HWC,
    GFX_GE_GET_ROTATE_INFO,
    GFX_GE_GET_GPU_COMPRESSION_INFO,
    GFX_GE_GET_ORIENTATION,
};

enum {
    GFX_GE_SET_SF_INFO = 100,
    GFX_GE_SET_ION_DEBUG,
    GFX_GE_ALLOC_SECURE_BUFFER_HWC,
    GFX_GE_FREE_SECURE_BUFFER_HWC,
    GFX_GE_SET_ORIENTATION,
    GFX_GE_SET_HDR_INFO,
};

enum {
    GFX_GE_OK = 0,
    GFX_GE_UNKNOWN,
    GFX_GE_NOT_SUPPORTED,
    GFX_GE_NO_IMPLEMENTATION,
    GFX_GE_NOT_INIT,
    GFX_GE_INVALID_PARAMS,
    GFX_GE_INVALID_OPERATION,
    GFX_GE_ERROR,
};

typedef struct gfx_crop {
    int32_t x, y, w, h;
} gfx_crop_t;

typedef struct gfx_sf_info {
    uint32_t magic;
    gfx_crop_t src_crop;
    gfx_crop_t dst_crop;
    int32_t status;
    int32_t pool_id;
    uint32_t sequence;
    uint32_t secure_handle_hwc;
    uint32_t timestamp;
    int32_t status2;
    int32_t videobuffer_status;
} gfx_sf_info_t;

#define GFX_GE_SF_INFO_MAGIC 0xfee1900du

typedef struct gfx_buffer_info {
    int width;
    int height;
    int stride;
    int format;
    int vertical_stride;
    int usage;
    int status;
} gfx_buffer_info_t;

int gralloc_extra_query(buffer_handle_t handle, int attribute, void* out);
int gralloc_extra_perform(buffer_handle_t handle, int attribute, void* in);
int gralloc_extra_getIonFd(buffer_handle_t handle, int* idx, int* num);
int gralloc_extra_getBufInfo(buffer_handle_t handle, gfx_buffer_info_t* info);
int gralloc_extra_getSecureBuffer(buffer_handle_t handle, int* type, int* hbuffer);
int gralloc_extra_setBufParameter(buffer_handle_t handle, int mask, int value);
int gralloc_extra_getMVA(buffer_handle_t handle, int32_t* mva);
int gralloc_extra_setBufInfo(buffer_handle_t handle, const char* str);
int gralloc_extra_sf_init(buffer_handle_t handle, gfx_sf_info_t* sf_info);
int gralloc_extra_sf_set_status(gfx_sf_info_t* sf_info, int32_t mask, int32_t value);
int gralloc_extra_sf_set_status2(gfx_sf_info_t* sf_info, int32_t mask, int32_t value);

#ifdef __cplusplus
}
#endif

#endif /* MTK_GRAPHICS_ABI_H */
