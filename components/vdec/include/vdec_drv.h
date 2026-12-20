/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The video decoder driver interface between the phone's decoder library and
 * the frame decoder: the eVDecDrv* entry points, with the structures they pass.
 *
 * It is the interface both sides of this component use.  The closed
 * libvcodecdrv.so exports these functions and the open driver
 * (src/drv/h264_drv.c) implements the H.264 subset of them; the Codec2
 * component (src/c2/MtkossAvcCore.cpp) and the tests call them.  The types are
 * copies of the phone's kernel tree, which carries the userspace side of the
 * interface next to the driver (drivers/misc/mediatek/videocodec/include/);
 * the structures must stay bit-identical on 32-bit ARM, which is what the
 * static asserts at the end check.
 *
 * The TEE-extended unions make the three address structures 8-byte aligned:
 * the ring buffer is 56 bytes, not 48, and the frame buffer 120.  Round one of
 * this component had the ring buffer at 48; SPEC.md 7.3 says what
 * settled it.
 *
 * Sources, all under drivers/misc/mediatek/videocodec/include/:
 *   vdec_drv_if_public.h:32-64    VDEC_DRV_VIDEO_FORMAT_T
 *   vdec_drv_if_public.h:231-255  VDEC_DRV_QUERY_TYPE_T
 *   vdec_drv_if_public.h:290-314  VDEC_DRV_GET_TYPE_T
 *   vdec_drv_if_public.h:360-381  VDEC_DRV_SET_TYPE_T
 *   vdec_drv_if_public.h:400-420  VDEC_DRV_MRESULT_T
 *   vdec_drv_if_public.h:431-444  VDEC_DRV_RINGBUF_T
 *   vdec_drv_if_public.h:461-486  VDEC_DRV_FRAMEBUF_T
 *   vdec_drv_if_public.h:557-568  VDEC_DRV_SEQINFO_T
 *   vdec_drv_if_public.h:702-820  the eVDecDrv* prototypes
 */
#ifndef MTKOSS_VDEC_DRV_H
#define MTKOSS_VDEC_DRV_H

#include <stddef.h>
#include <stdint.h>

#include "vcodec_abi.h"

/* vdec_drv_if_public.h:32-64.  Only the formats this component names. */
typedef enum {
    VDEC_DRV_VIDEO_FORMAT_UNKNOWN_VIDEO_FORMAT = 0,
    VDEC_DRV_VIDEO_FORMAT_H264 = (1 << 8),
    VDEC_DRV_VIDEO_FORMAT_H264HP = (1 << 27),
    VDEC_DRV_VIDEO_FORMAT_H264SEC = (1 << 28),
    VDEC_DRV_VIDEO_FORMAT_MAX = 0x0FFFFFFF
} VDEC_DRV_VIDEO_FORMAT_T;

/* vdec_drv_if_public.h:231-255 */
typedef enum {
    VDEC_DRV_QUERY_VIDEO_FORMAT = 0,
    VDEC_DRV_QUERY_FBTYPE,
    VDEC_DRV_QUERY_CONCURRENCE,
    VDEC_DRV_QUERY_MAX = 0x0FFFFFFF
} VDEC_DRV_QUERY_TYPE_T;

/* vdec_drv_if_public.h:290-314.  DISP and FREE return a P_VDEC_DRV_FRAMEBUF_T
 * through the out parameter, NULL when nothing is queued
 * (vdec_drv_if_private.h:297); the others used here return a uint32_t. */
typedef enum {
    VDEC_DRV_GET_TYPE_REFERENCE_MEMORY_POOL_SIZE = 0,
    VDEC_DRV_GET_TYPE_QUERY_DISP_POOL_SIZE = 1,
    VDEC_DRV_GET_TYPE_DISP_FRAME_BUFFER = 2,
    VDEC_DRV_GET_TYPE_FREE_FRAME_BUFFER = 3,
    VDEC_DRV_GET_TYPE_GET_PIXEL_FORMAT = 15,
    VDEC_DRV_GET_TYPE_QUERY_VIDEO_DPB_SIZE = 22,
    VDEC_DRV_GET_TYPE_MAX = 0x0FFFFFFF
} VDEC_DRV_GET_TYPE_T;

/* vdec_drv_if_public.h:323-329: what GET_PIXEL_FORMAT
 * returns; the stock driver answers YUV_420_PLANER_MTK, the block format. */
typedef enum {
    VDEC_DRV_PIXEL_FORMAT_NONE = 0,
    VDEC_DRV_PIXEL_FORMAT_YUV_420_PLANER = 1,
    VDEC_DRV_PIXEL_FORMAT_YUV_420_PLANER_MTK = 2,
    VDEC_DRV_PIXEL_FORMAT_MAX = 0x0FFFFFFF
} VDEC_DRV_PIXEL_FORMAT_T;

/* vdec_drv_if_public.h:360-381 */
typedef enum {
    VDEC_DRV_SET_TYPE_H264_FRAME_PACKING = 0,
    VDEC_DRV_SET_TYPE_MAX = 0x0FFFFFFF
} VDEC_DRV_SET_TYPE_T;

/* vdec_drv_if_public.h:400-420 */
typedef enum {
    VDEC_DRV_MRESULT_OK = 0,
    VDEC_DRV_MRESULT_FAIL,
    VDEC_DRV_MRESULT_FATAL,
    VDEC_DRV_MRESULT_RESOLUTION_CHANGED,
    VDEC_DRV_MRESULT_NEED_MORE_OUTPUT_BUFFER,
    VDEC_DRV_MRESULT_MAX = 0x0FFFFFFF
} VDEC_DRV_MRESULT_T;

/* vdec_drv_if_public.h:431-444.  56 bytes on 32-bit ARM. */
typedef struct {
    VAL_MEM_ADDR_T rBase; /* 0x00: base address of the ring buffer */
    union {
        VAL_ULONG_T u4Read; /* 0x18: virtual address of the read pointer */
        VAL_UINT64_T u4Read_ext64;
    };
    union {
        VAL_ULONG_T u4Write; /* 0x20: virtual address of the write pointer */
        VAL_UINT64_T u4Write_ext64;
    };
    VAL_UINT32_T u4Timestamp;   /* 0x28 */
    VAL_UINT32_T rSecMemHandle; /* 0x2c */
    VAL_UINT32_T u4InputFlag;   /* 0x30, padding to 56 bytes after it */
} VDEC_DRV_RINGBUF_T;

/* vdec_drv_if_public.h:461-486.  120 bytes on 32-bit ARM. */
typedef struct {
    VAL_MEM_ADDR_T rBaseAddr;     /* 0x00 */
    VAL_MEM_ADDR_T rPostProcAddr; /* 0x18 */
    VAL_UINT32_T u4BufWidth;      /* 0x30 */
    VAL_UINT32_T u4BufHeight;     /* 0x34 */
    VAL_UINT32_T u4DispWidth;     /* 0x38 */
    VAL_UINT32_T u4DispHeight;    /* 0x3c */
    VAL_UINT32_T u4DispPitch;     /* 0x40 */
    VAL_UINT32_T u4Timestamp;     /* 0x44 */
    VAL_UINT32_T u4AspectRatioW;  /* 0x48 */
    VAL_UINT32_T u4AspectRatioH;  /* 0x4c */
    VAL_UINT32_T u4FrameBufferType;  /* 0x50 */
    VAL_UINT32_T u4PictureStructure; /* 0x54 */
    VAL_UINT32_T u4FrameBufferStatus; /* 0x58 */
    VAL_UINT32_T u4IsUFOEncoded;      /* 0x5c */
    VAL_UINT32_T u4Reserved1;         /* 0x60 */
    VAL_UINT32_T u4Reserved2;         /* 0x64 */
    VAL_UINT32_T u4Reserved3;         /* 0x68 */
    VAL_UINT32_T rSecMemHandle;       /* 0x6c */
    VAL_UINT32_T u4ReeVA;             /* 0x70 */
    VAL_UINT32_T rFrameBufVaShareHandle; /* 0x74 */
} VDEC_DRV_FRAMEBUF_T;

/* vdec_drv_if_public.h:557-568.  40 bytes on 32-bit ARM. */
typedef struct {
    VAL_UINT32_T u4Width;  /* 0x00: sequence buffer width */
    VAL_UINT32_T u4Height; /* 0x04: sequence buffer height, 32-line aligned */
    VAL_UINT32_T u4PicWidth;        /* 0x08: display width */
    VAL_UINT32_T u4PicHeight;       /* 0x0c: display height */
    VAL_INT32_T i4AspectRatioWidth;  /* 0x10 */
    VAL_INT32_T i4AspectRatioHeight; /* 0x14 */
    VAL_BOOL_T bIsThumbnail;         /* 0x18 */
    VAL_INT32_T u4BitDepthLuma;      /* 0x1c */
    VAL_INT32_T u4BitDepthChroma;    /* 0x20 */
    VAL_BOOL_T bIsHorizontalScaninLSB; /* 0x24, padding to 40 bytes after it */
} VDEC_DRV_SEQINFO_T;

/*
 * vdec_drv_if_public.h:702-820.  Other binaries link against these names (the
 * closed OMX component links the closed driver), so they stay visible even
 * though the library is otherwise built with -fvisibility=hidden.
 */
#pragma GCC visibility push(default)
#ifdef __cplusplus
extern "C" {
#endif
VDEC_DRV_MRESULT_T eVDecDrvQueryCapability(VDEC_DRV_QUERY_TYPE_T a_eType, VAL_VOID_T *a_pvInParam,
                                           VAL_VOID_T *a_pvOutParam);
VDEC_DRV_MRESULT_T eVDecDrvCreate(VAL_HANDLE_T *a_phHandle, VDEC_DRV_VIDEO_FORMAT_T a_eVideoFormat);
VDEC_DRV_MRESULT_T eVDecDrvRelease(VAL_HANDLE_T a_hHandle);
VDEC_DRV_MRESULT_T eVDecDrvInit(VAL_HANDLE_T a_hHandle, VDEC_DRV_RINGBUF_T *a_prBitstream,
                                VDEC_DRV_SEQINFO_T *a_prSeqinfo);
VDEC_DRV_MRESULT_T eVDecDrvDeInit(VAL_HANDLE_T a_hHandle);
VDEC_DRV_MRESULT_T eVDecDrvGetParam(VAL_HANDLE_T a_hHandle, VDEC_DRV_GET_TYPE_T a_eType,
                                    VAL_VOID_T *a_pvInParam, VAL_VOID_T *a_pvOutParam);
VDEC_DRV_MRESULT_T eVDecDrvSetParam(VAL_HANDLE_T a_hHandle, VDEC_DRV_SET_TYPE_T a_eType,
                                    VAL_VOID_T *a_pvInParam, VAL_VOID_T *a_pvOutParam);
VDEC_DRV_MRESULT_T eVDecDrvDecode(VAL_HANDLE_T a_hHandle, VDEC_DRV_RINGBUF_T *a_prBitstream,
                                  VDEC_DRV_FRAMEBUF_T *a_prFramebuf);
VDEC_DRV_MRESULT_T eVDecDrvDecodeEx(VAL_HANDLE_T a_hHandle, VDEC_DRV_RINGBUF_T *a_prBitstream,
                                    VDEC_DRV_FRAMEBUF_T *a_prFramebuf, VAL_VOID_T *a_pvExtra);
#ifdef __cplusplus
}
#endif
#pragma GCC visibility pop

/* The layouts are part of the binary interface; a mismatch must fail here. */
#ifndef __cplusplus
_Static_assert(sizeof(VDEC_DRV_RINGBUF_T) == 56, "VDEC_DRV_RINGBUF_T");
_Static_assert(sizeof(VDEC_DRV_FRAMEBUF_T) == 120, "VDEC_DRV_FRAMEBUF_T");
_Static_assert(sizeof(VDEC_DRV_SEQINFO_T) == 40, "VDEC_DRV_SEQINFO_T");
_Static_assert(offsetof(VDEC_DRV_RINGBUF_T, u4Read) == 0x18, "ringbuf u4Read");
_Static_assert(offsetof(VDEC_DRV_RINGBUF_T, u4Write) == 0x20, "ringbuf u4Write");
_Static_assert(offsetof(VDEC_DRV_FRAMEBUF_T, u4BufWidth) == 0x30, "framebuf u4BufWidth");
_Static_assert(offsetof(VDEC_DRV_SEQINFO_T, u4PicWidth) == 0x08, "seqinfo u4PicWidth");
#endif

#endif /* MTKOSS_VDEC_DRV_H */
