/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The MediaTek "VAL" video codec userspace ABI, as far as the H.264 decode
 * path uses it.
 *
 * The phone's kernel tree carries the userspace side of this ABI next to the
 * driver (drivers/misc/mediatek/videocodec/include/): the types below are
 * copies of the definitions there, kept in one place so the rest of this
 * component does not need the kernel tree.  Every structure here is an
 * interface to the closed blobs (`libvcodecdrv.so` calls these functions and
 * passes these structures), so the layouts must stay bit-identical on 32-bit
 * ARM.  The static asserts at the end fail the build if they do not.
 *
 * SIZE_TAG: this header describes 32-bit ARM (ILP32) only, which is what the
 * phone's Android userspace is.
 *
 * Sources, all under drivers/misc/mediatek/videocodec/:
 *   include/val_types_public.h   VAL_RESULT_T (166), VAL_DRIVER_TYPE_T (122),
 *                                VAL_MEM_TYPE_T (210), VAL_MEMORY_T (301),
 *                                VAL_ISR_T (401), VAL_HW_LOCK_T (422)
 *   include/val_types_private.h  VAL_POWER_T (126)
 *   include/hal_api.h            HAL_CMD_T (58), REGISTER_GROUP_T (70),
 *                                VCODEC_DRV_CMD_TYPE (87), VCODEC_DRV_CMD_T (121),
 *                                HAL_HANDLE_T (136), eHalInit (176), eHalDeInit,
 *                                eHalGetMMAP, eHalCmdProc (215)
 *   include/bits_api.h           eBuf* (see the prototypes in that file)
 *   include/val_api_private.h    eValInit (13), eVideoMMAP (29)
 *   mt6735/videocodec_kernel_driver.h  the ioctl numbers (14-44)
 */
#ifndef MTKOSS_VCODEC_ABI_H
#define MTKOSS_VCODEC_ABI_H

#include <stdint.h>
#include <sys/ioctl.h>

#ifdef __cplusplus
extern "C" {
#endif

/* val_types_public.h:19-33 */
typedef void     VAL_VOID_T;
typedef char     VAL_BOOL_T;
typedef signed int VAL_INT32_T;
typedef unsigned int VAL_UINT32_T;
typedef unsigned long VAL_ULONG_T;
typedef unsigned long long VAL_UINT64_T;
typedef unsigned long VAL_HANDLE_T;   /* a "handle" is a pointer-sized slot */

/* val_types_public.h:166-176 */
typedef enum {
    VAL_RESULT_NO_ERROR = 0,
    VAL_RESULT_INVALID_DRIVER,
    VAL_RESULT_INVALID_PARAMETER,
    VAL_RESULT_INVALID_MEMORY,
    VAL_RESULT_INVALID_ISR,
    VAL_RESULT_ISR_TIMEOUT,
    VAL_RESULT_UNKNOWN_ERROR,
    VAL_RESULT_RESTARTSYS,
    VAL_RESULT_MAX = 0xFFFFFFFF
} VAL_RESULT_T;

/* val_types_public.h:122-157.  Only the codecs this component names; the
 * numbering must match the kernel header exactly (an earlier revision of
 * this list was off by one from VP8_ENC on — see AUDIT.md). */
typedef enum {
    VAL_DRIVER_TYPE_NONE = 0,
    VAL_DRIVER_TYPE_MP4_ENC = 1,
    VAL_DRIVER_TYPE_MP4_DEC = 2,
    VAL_DRIVER_TYPE_H264_ENC = 5,
    VAL_DRIVER_TYPE_H264_DEC = 6,
    VAL_DRIVER_TYPE_MP1_MP2_DEC = 10,
    VAL_DRIVER_TYPE_VP8_DEC = 21,
    VAL_DRIVER_TYPE_MP2_DEC = 22,
    VAL_DRIVER_TYPE_VP9_DEC = 23,
    VAL_DRIVER_TYPE_VP8_ENC = 24,
    VAL_DRIVER_TYPE_VC1_ADV_DEC = 25,
    VAL_DRIVER_TYPE_VC1_DEC = 26,
    VAL_DRIVER_TYPE_JPEG_ENC = 27,
    VAL_DRIVER_TYPE_HEVC_ENC = 28,
    VAL_DRIVER_TYPE_HEVC_DEC = 29,
    VAL_DRIVER_TYPE_MAX = 0xFFFFFFFF
} VAL_DRIVER_TYPE_T;

/* val_types_public.h:210-216 */
typedef enum {
    VAL_MEM_TYPE_FOR_SW = 0,
    VAL_MEM_TYPE_FOR_HW_CACHEABLE = 1,
    VAL_MEM_TYPE_FOR_HW_CACHEABLE_MCI = 2,
    VAL_MEM_TYPE_FOR_HW_NONCACHEABLE = 3,
    VAL_MEM_TYPE_MAX = 0xFFFFFFFF
} VAL_MEM_TYPE_T;

/* val_types_public.h:185-204 */
typedef enum {
    VAL_MEM_ALIGN_1 = 1,
    VAL_MEM_ALIGN_2 = (1 << 1),
    VAL_MEM_ALIGN_4 = (1 << 2),
    VAL_MEM_ALIGN_8 = (1 << 3),
    VAL_MEM_ALIGN_16 = (1 << 4),
    VAL_MEM_ALIGN_32 = (1 << 5),
    VAL_MEM_ALIGN_64 = (1 << 6),
    VAL_MEM_ALIGN_128 = (1 << 7),
    VAL_MEM_ALIGN_256 = (1 << 8),
    VAL_MEM_ALIGN_512 = (1 << 9),
    VAL_MEM_ALIGN_1K = (1 << 10),
    VAL_MEM_ALIGN_2K = (1 << 11),
    VAL_MEM_ALIGN_4K = (1 << 12),
    VAL_MEM_ALIGN_8K = (1 << 13),
    VAL_MEM_ALIGN_MAX = 0xFFFFFFFF
} VAL_MEM_ALIGN_T;

/* val_types_public.h:48-56, the codec a memory block is meant for */
typedef enum {
    VAL_MEM_CODEC_FOR_VENC = 0,
    VAL_MEM_CODEC_FOR_VDEC,
    VAL_MEM_CODEC_MAX = 0xFFFFFFFF
} VAL_MEM_CODEC_T;

/* val_types_public.h:225-238.  24 bytes with the TEE-extended unions. */
typedef struct {
    union {
        VAL_ULONG_T u4VA;
        VAL_UINT64_T u4VA_ext64;
    };
    union {
        VAL_ULONG_T u4PA;
        VAL_UINT64_T u4PA_ext64;
    };
    union {
        VAL_ULONG_T u4Size;
        VAL_UINT64_T u4Size_ext64;
    };
} VAL_MEM_ADDR_T;

/*
 * val_types_public.h:301-345 with the TEE-extended unions, which is the layout
 * the stock library was built with: 88 bytes, proven by eVideoMemAlloc
 * rejecting any parameter size other than 0x58 (0x4fa0) and by the twelve
 * word-sized fields it copies at 0,8,16,24,32,40,48,56,60,64,72,80.
 * The kernel's COMPAT_VAL_MEMORY_T (videocodec_kernel_driver_D1.c:1884-1950)
 * describes a 48-byte layout instead; see AUDIT.md section 2.
 */
typedef struct {
    VAL_MEM_TYPE_T eMemType; /* 0x00 */
    union {
        VAL_ULONG_T u4MemSize;
        VAL_UINT64_T u4MemSize_ext64;
    };                       /* 0x08 */
    union {
        VAL_VOID_T *pvMemVa;
        VAL_UINT64_T pvMemVa_ext64;
    };                       /* 0x10 */
    union {
        VAL_VOID_T *pvMemPa;
        VAL_UINT64_T pvMemPa_ext64;
    };                       /* 0x18 */
    VAL_MEM_ALIGN_T eAlignment; /* 0x20 */
    union {
        VAL_VOID_T *pvAlignMemVa;
        VAL_UINT64_T pvAlignMemVa_ext64;
    };                       /* 0x28 */
    union {
        VAL_VOID_T *pvAlignMemPa;
        VAL_UINT64_T pvAlignMemPa_ext64;
    };                       /* 0x30 */
    VAL_MEM_CODEC_T eMemCodec; /* 0x38 */
    VAL_UINT32_T i4IonShareFd; /* 0x3c */
    union {
        struct ion_handle *pIonBufhandle;
        VAL_UINT64_T pIonBufhandle_ext64;
    };                       /* 0x40 */
    union {
        VAL_VOID_T *pvReserved;
        VAL_UINT64_T pvReserved_ext64;
    };                       /* 0x48 */
    union {
        VAL_ULONG_T u4ReservedSize;
        VAL_UINT64_T u4ReservedSize_ext64;
    };                       /* 0x50 */
} VAL_MEMORY_T;

/* val_types_private.h:126-134.  24 bytes on ILP32. */
typedef struct {
    VAL_VOID_T *pvHandle;
    VAL_UINT32_T u4HandleSize;
    VAL_DRIVER_TYPE_T eDriverType;
    VAL_BOOL_T fgEnable;
    VAL_VOID_T *pvReserved;
    VAL_UINT32_T u4ReservedSize;
} VAL_POWER_T;

/* val_types_public.h:422-432.  32 bytes on ILP32. */
typedef struct {
    VAL_VOID_T *pvHandle;
    VAL_UINT32_T u4HandleSize;
    VAL_VOID_T *pvLock;
    VAL_UINT32_T u4TimeoutMs;
    VAL_VOID_T *pvReserved;
    VAL_UINT32_T u4ReservedSize;
    VAL_DRIVER_TYPE_T eDriverType;
    VAL_BOOL_T bSecureInst;
} VAL_HW_LOCK_T;

#define IRQ_STATUS_MAX_NUM 16 /* val_types_public.h:11 */

/* val_types_public.h:401-413.  96 bytes on ILP32. */
typedef struct {
    VAL_VOID_T *pvHandle;
    VAL_UINT32_T u4HandleSize;
    VAL_DRIVER_TYPE_T eDriverType;
    VAL_VOID_T *pvIsrFunction;
    VAL_VOID_T *pvReserved;
    VAL_UINT32_T u4ReservedSize;
    VAL_UINT32_T u4TimeoutMs;
    VAL_UINT32_T u4IrqStatusNum;
    VAL_UINT32_T u4IrqStatus[IRQ_STATUS_MAX_NUM];
} VAL_ISR_T;

/* val_types_private.h:143-152: the parameter of eVideoMMAP/eVideoUnMMAP */
typedef struct {
    VAL_VOID_T *pvHandle;
    VAL_UINT32_T u4HandleSize;
    VAL_VOID_T *pvMemPa;
    VAL_UINT32_T u4MemSize;
    VAL_VOID_T *pvMemVa;
    VAL_VOID_T *pvReserved;
    VAL_UINT32_T u4ReservedSize;
} VAL_MMAP_T;

/* hal_api.h:58-72 */
typedef enum {
    HAL_CMD_SET_CMD_QUEUE = 0,
    HAL_CMD_SET_POWER = 1,
    HAL_CMD_SET_ISR = 2,
    HAL_CMD_GET_CACHE_CTRL_ADDR = 3,
    HAL_CMD_MAX = 0xFFFFFFFF
} HAL_CMD_T;

/* hal_api.h:70-85: the register groups a command's `address` field names. */
typedef enum {
    VDEC_SYS = 0,
    VDEC_MISC,
    VDEC_VLD,
    VDEC_VLD_TOP,
    VDEC_MC,
    VDEC_AVC_VLD,
    VDEC_AVC_MV,
    VDEC_HEVC_VLD,
    VDEC_HEVC_MV,
    VDEC_PP,
    VDEC_VP8_VLD,
    VDEC_VP6_VLD,
    VDEC_VP8_VLD2,
    VENC_HW_BASE,
    VENC_MP4_HW_BASE,
    VCODEC_MAX
} REGISTER_GROUP_T;

/* hal_api.h:87-103 */
typedef enum {
    ENABLE_HW_CMD = 0,
    DISABLE_HW_CMD,
    WRITE_REG_CMD,
    READ_REG_CMD,
    WRITE_SYSRAM_CMD,
    READ_SYSRAM_CMD,
    MASTER_WRITE_CMD,
    WRITE_SYSRAM_RANGE_CMD,
    READ_SYSRAM_RANGE_CMD,
    SETUP_ISR_CMD,
    WAIT_ISR_CMD,
    TIMEOUT_CMD,
    MB_CMD,
    POLL_REG_STATUS_CMD,
    END_CMD
} VCODEC_DRV_CMD_TYPE;

/* hal_api.h:121-127.  20 bytes on ILP32.  `address` is a REGISTER_GROUP_T. */
typedef struct {
    VAL_UINT32_T type;
    VAL_ULONG_T address;
    VAL_ULONG_T offset;
    VAL_ULONG_T value;
    VAL_ULONG_T mask;
} VCODEC_DRV_CMD_T;

typedef VCODEC_DRV_CMD_T *P_VCODEC_DRV_CMD_T; /* hal_api.h:112 */

/*
 * mt6735/videocodec_kernel_driver.h:14-44.  `_IOW('M', nr, unsigned int)`
 * evaluates to 0x40044d0b for WAITISR on 32-bit ARM, which is the number the
 * stock binaries send (see SPEC.md section 2.1).
 */
#define VCODEC_WAITISR _IOW('M', 0x0b, unsigned int)
#define VCODEC_LOCKHW _IOW('M', 0x0d, unsigned int)
#define VCODEC_INC_ENC_EMI_USER _IOW('M', 0x15, unsigned int)
#define VCODEC_DEC_ENC_EMI_USER _IOW('M', 0x16, unsigned int)
#define VCODEC_INC_DEC_EMI_USER _IOW('M', 0x17, unsigned int)
#define VCODEC_DEC_DEC_EMI_USER _IOW('M', 0x18, unsigned int)
#define VCODEC_INITHWLOCK _IOW('M', 0x20, unsigned int)
#define VCODEC_DEINITHWLOCK _IOW('M', 0x21, unsigned int)
#define VCODEC_ALLOC_NON_CACHE_BUFFER _IOW('M', 0x22, unsigned int)
#define VCODEC_FREE_NON_CACHE_BUFFER _IOW('M', 0x23, unsigned int)
#define VCODEC_INC_PWR_USER _IOW('M', 0x27, unsigned int)
#define VCODEC_DEC_PWR_USER _IOW('M', 0x28, unsigned int)
#define VCODEC_UNLOCKHW _IOW('M', 0x33, unsigned int)
#define VCODEC_MB _IOW('M', 0x34, unsigned int)

/*
 * The functions this component provides, with the kernel headers' prototypes.
 * They are the interface other blobs link against, so they stay visible even
 * though the library is otherwise built with -fvisibility=hidden.
 */
#pragma GCC visibility push(default)
VAL_RESULT_T eValInit(VAL_HANDLE_T *a_phHalHandle);
VAL_RESULT_T eValDeInit(VAL_HANDLE_T *a_phHalHandle);
VAL_RESULT_T eHalInit(VAL_HANDLE_T *a_phHalHandle, int a_eHalCodecType);
VAL_RESULT_T eHalDeInit(VAL_HANDLE_T *a_phHalHandle);
VAL_ULONG_T eHalGetMMAP(VAL_HANDLE_T *a_hHalHandle, VAL_UINT32_T RegAddr);
VAL_RESULT_T eHalCmdProc(
        VAL_HANDLE_T *a_hHalHandle,
        HAL_CMD_T a_eHalCmd,
        VAL_VOID_T *a_pvInParam,
        VAL_VOID_T *a_pvOutParam);
VAL_RESULT_T eHalHwPowerCtrl(VAL_VOID_T *a_pvHandle, VAL_POWER_T *a_prParam, VAL_UINT32_T a_u4ParamSize);

VAL_RESULT_T eVideoLockHW(VAL_HW_LOCK_T *a_prParam, VAL_UINT32_T a_u4ParamSize);
VAL_RESULT_T eVideoUnLockHW(VAL_HW_LOCK_T *a_prParam, VAL_UINT32_T a_u4ParamSize);
VAL_RESULT_T WaitISR(VAL_HW_LOCK_T *a_prParam, VAL_UINT32_T a_u4ParamSize);
VAL_RESULT_T eVideoMMAP(VAL_MMAP_T *a_prParam, VAL_UINT32_T a_u4ParamSize);
VAL_RESULT_T eVideoUnMMAP(VAL_MMAP_T *a_prParam, VAL_UINT32_T a_u4ParamSize);

/* bits_api.h:131-280, the bit reader.  rBufAddrStart is passed by value. */
VAL_RESULT_T eBufInit(
        VAL_HANDLE_T *a_phBitsHandle,
        VAL_HANDLE_T hVALHandle,
        VAL_HANDLE_T hHALHandle,
        VAL_MEM_ADDR_T rBufAddrStart,
        uint32_t nMode,
        VAL_DRIVER_TYPE_T vFormat);
VAL_RESULT_T eBufDeinit(VAL_HANDLE_T *a_phBitsHandle);
VAL_UINT32_T eBufGetBits(VAL_HANDLE_T *a_phBitsHandle, VAL_UINT32_T numBits);
VAL_UINT32_T eBufNextBits(VAL_HANDLE_T *a_phBitsHandle, VAL_UINT32_T numBits);
VAL_UINT32_T eBufGetUEGolomb(VAL_HANDLE_T *a_phBitsHandle);
VAL_INT32_T eBufGetSEGolomb(VAL_HANDLE_T *a_phBitsHandle);
VAL_UINT32_T eBufGetBitCnt(VAL_HANDLE_T *a_phBitsHandle);
VAL_UINT32_T eBufGetBufSize(VAL_HANDLE_T *a_phBitsHandle);
VAL_BOOL_T eBufCheckEOF(VAL_HANDLE_T *a_phBitsHandle);
VAL_UINT32_T eBufGetPAddr(VAL_HANDLE_T *a_phBitsHandle);
VAL_BOOL_T eBufReInite(VAL_HANDLE_T *a_phBitsHandle, VAL_UINT32_T nBytes, VAL_UINT32_T nBits);
void NextBytesAlignment(VAL_HANDLE_T *a_phBitsHandle, VAL_UINT32_T nBytesAlignment);

/* val_api_public.h:181-196 */
VAL_RESULT_T eVideoMemAlloc(VAL_MEMORY_T *a_prParam, VAL_UINT32_T a_u4ParamSize);
VAL_RESULT_T eVideoMemFree(VAL_MEMORY_T *a_prParam, VAL_UINT32_T a_u4ParamSize);
VAL_RESULT_T eVideoMemSet(VAL_MEMORY_T *a_prParam, VAL_UINT32_T a_u4ParamSize, int a_i4SetValue, VAL_UINT32_T a_u4Size);
VAL_RESULT_T eVideoMemCpy(VAL_MEMORY_T *a_prParamDst, VAL_UINT32_T a_u4ParamDstSize, VAL_MEMORY_T *a_prParamSrc, VAL_UINT32_T a_u4ParamSrcSize, VAL_UINT32_T a_u4Size);
VAL_RESULT_T eVideoMemCmp(VAL_MEMORY_T *a_prParam, VAL_UINT32_T a_u4ParamSize, VAL_MEMORY_T *a_prParamSrc1, VAL_UINT32_T a_u4ParamSrc1Size, VAL_MEMORY_T *a_prParamSrc2, VAL_UINT32_T a_u4ParamSrc2Size, VAL_UINT32_T a_u4Size);
VAL_RESULT_T eVideoFlushCache(VAL_MEMORY_T *a_prParam, VAL_UINT32_T a_u4ParamSize, VAL_UINT32_T optype);
VAL_RESULT_T eVideoInvalidateCache(VAL_MEMORY_T *a_prParam, VAL_UINT32_T a_u4ParamSize, VAL_UINT32_T optype);
VAL_RESULT_T eVideoUnMMAP(VAL_MMAP_T *a_prParam, VAL_UINT32_T a_u4ParamSize);

#ifdef __cplusplus
}
#endif
#pragma GCC visibility pop
/* The layouts are part of the binary interface; a mismatch must fail here. */
#ifndef __cplusplus
_Static_assert(sizeof(VAL_MEMORY_T) == 88, "VAL_MEMORY_T");
_Static_assert(sizeof(VAL_POWER_T) == 24, "VAL_POWER_T");
_Static_assert(sizeof(VAL_HW_LOCK_T) == 32, "VAL_HW_LOCK_T");
_Static_assert(sizeof(VAL_ISR_T) == 96, "VAL_ISR_T");
_Static_assert(sizeof(VAL_MMAP_T) == 28, "VAL_MMAP_T");
_Static_assert(sizeof(VCODEC_DRV_CMD_T) == 20, "VCODEC_DRV_CMD_T");
_Static_assert(sizeof(VAL_MEM_ADDR_T) == 24, "VAL_MEM_ADDR_T");
#endif

/*
 * The decoder's M4U ports, which the stock stack switches to virtual
 * addressing after every hardware lock (SPEC.md 7.7.1):
 * drivers/misc/mediatek/m4u/mt6735/m4u_priv.h:331 (the ioctl),
 * 2.0/m4u_v2.h:42-47 (one attribute byte per port, EN | VIRTUAL = 3),
 * mt6735/mt6735/m4u_port.h:17-23 (M4U_PORT_HW_VDEC_MC_EXT = 7 .. PPWRAP = 13),
 * 2.0/m4u.c:2609 (the node).  The array is 51 bytes as the stock userspace
 * sends it; the kernel copies its first M4U_PORT_NR (48).
 */
#define VDEC_M4U_DEVICE "/proc/m4u"
#define VDEC_M4U_T_CONFIG_PORT_ARRAY _IOW('g', 26, int)
#define VDEC_M4U_PORT_FIRST 7
#define VDEC_M4U_PORT_COUNT 7
#define VDEC_M4U_PORT_ATTR 3
#define VDEC_M4U_PORT_ARRAY_LEN 51

#endif /* MTKOSS_VCODEC_ABI_H */
