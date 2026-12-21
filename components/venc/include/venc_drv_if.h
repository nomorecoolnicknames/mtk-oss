// SPDX-License-Identifier: Apache-2.0
/*
 * The MediaTek VENC driver userspace ABI (the eVEncDrv* interface).
 *
 * The phone's kernel tree carries the userspace side of this ABI next to the
 * driver: drivers/misc/mediatek/videocodec/include/venc_drv_if_public.h.
 * The definitions below are copies of the ones there (GPL-2.0 kernel tree,
 * copied here so this component does not need the kernel tree to build; the
 * same provenance note as components/vdec's include/vcodec_abi.h).  Every
 * structure here is an interface to the closed blobs (libMtkOmxVenc.so calls
 * eVEncDrv* and passes these structures), so the layouts must stay
 * bit-identical on 32-bit ARM.
 *
 * SIZE_TAG: this header describes 32-bit ARM (ILP32) only, which is what the
 * phone's Android userspace is.
 */
#ifndef MTKOSS_VENC_DRV_IF_H
#define MTKOSS_VENC_DRV_IF_H

#include "vcodec_abi.h"   /* VAL types, VAL_MEMORY_T, VAL_MEM_ADDR_T */

#ifdef __cplusplus
extern "C" {
#endif

typedef enum __VENC_DRV_QUERY_TYPE_T {
	VENC_DRV_QUERY_TYPE_NONE,                   /* /< Default value (not used) */
	VENC_DRV_QUERY_TYPE_VIDEO_FORMAT,           /* /< Query the driver capability */
	VENC_DRV_QUERY_TYPE_VIDEO_PROPERTY,         /* /< Query the video property */
	VENC_DRV_QUERY_TYPE_VIDEO_PROPERTY_LIST,    /* /< Query the video property list */
	VENC_DRV_QUERY_TYPE_PROPERTY,               /* /< Get the driver property */
	VENC_DRV_QUERY_TYPE_MCI_SUPPORTED,          /* /< Query if the codec support MCI */
	VENC_DRV_QUERY_TYPE_CHIP_NAME,              /* /< Query chip name */
	VENC_DRV_QUERY_TYPE_INPUT_BUF_LIMIT,        /* /< Query input buffer stride and sliceheight */

	/* /< Query if recorder scenario adjust to normal priority, for 6571. */
	VENC_DRV_QUERY_TYPE_NORMAL_PRIO,

	VENC_DRV_QUERY_TYPE_VIDEO_CAMCORDER_CAP,    /* /< Query spec. for MediaProfile */
	VENC_DRV_QUERY_TYPE_CHIP_VARIANT,           /* /< Query chip variant */
	VENC_DRV_QUERY_TYPE_MAX = 0xFFFFFFFF        /* /< Max VENC_DRV_QUERY_TYPE_T value */
}
VENC_DRV_QUERY_TYPE_T;

typedef enum __VENC_DRV_YUV_FORMAT_T {
	VENC_DRV_YUV_FORMAT_NONE,                   /* /< Default value (not used) */
	VENC_DRV_YUV_FORMAT_GRAY,                   /* /< GRAY YUV format */
	VENC_DRV_YUV_FORMAT_422,                    /* /< 422 YUV format */
	VENC_DRV_YUV_FORMAT_420,                    /* /< 420 YUV format */
	VENC_DRV_YUV_FORMAT_411,                    /* /< 411 YUV format */
	VENC_DRV_YUV_FORMAT_YV12,                   /* /< Android YV12 (16/16/16) YUV format */
	VENC_DRV_YUV_FORMAT_NV12,                   /* /< NV12 YUV format */
	VENC_DRV_YUV_FORMAT_NV21,                   /* /< NV21 YUV format */
	VENC_DRV_YUV_FORMAT_BLK16X32,               /* /< Block 16x32 YUV format */
	VENC_DRV_YUV_FORMAT_BLK64X32,               /* /< Block 64x32 YUV format */
	VENC_DRV_YUV_FORMAT_YV12_1688,              /* /< YV12 YUV format */
	VENC_DRV_YUV_FORMAT_MAX = 0xFFFFFFFF        /* /< Max VENC_DRV_YUV_FORMAT_T value */
} VENC_DRV_YUV_FORMAT_T;

typedef enum __VENC_DRV_VIDEO_FORMAT_T {
	VENC_DRV_VIDEO_FORMAT_NONE,                 /* /< Default value (not used) */
	VENC_DRV_VIDEO_FORMAT_MPEG4,                /* /< MPEG4 video format */
	VENC_DRV_VIDEO_FORMAT_MPEG4_1080P,          /* /< MPEG4 video format for 1080p */
	VENC_DRV_VIDEO_FORMAT_MPEG4_SHORT,          /* /< MPEG4_SHORT (H.263 baseline profile) video format */
	VENC_DRV_VIDEO_FORMAT_H263,                 /* /< H.263 video format */
	VENC_DRV_VIDEO_FORMAT_H264,                 /* /< H.264 video format */
	VENC_DRV_VIDEO_FORMAT_H264_VGA,             /* /< H.264 video format for VGA */
	VENC_DRV_VIDEO_FORMAT_WMV9,                 /* /< WMV9 video format */
	VENC_DRV_VIDEO_FORMAT_VC1,                  /* /< VC1 video format */
	VENC_DRV_VIDEO_FORMAT_VP8,                  /* /< VP8 video format */
	VENC_DRV_VIDEO_FORMAT_JPEG,                 /* /< JPEG picture format */
	VENC_DRV_VIDEO_FORMAT_HEVC,                 /* /< HEVC video format */
	VENC_DRV_VIDEO_FORMAT_H264SEC,              /* /<: Secure H.264 */
	VENC_DRV_VIDEO_FORMAT_MAX = 0xFFFFFFFF      /* /< Max VENC_DRV_VIDEO_FORMAT_T value */
} VENC_DRV_VIDEO_FORMAT_T;

typedef enum __VENC_DRV_FRAME_RATE_T {
	VENC_DRV_FRAME_RATE_NONE    = 0,            /* /< Default value (not used) */
	VENC_DRV_FRAME_RATE_7_5     = 75,           /* /< 7.5 */
	VENC_DRV_FRAME_RATE_10      = 10,           /* /< 10 */
	VENC_DRV_FRAME_RATE_15      = 15,           /* /< 15 */
	VENC_DRV_FRAME_RATE_20      = 20,           /* /< 20 */
	VENC_DRV_FRAME_RATE_24      = 24,           /* /< 24 */
	VENC_DRV_FRAME_RATE_25      = 25,           /* /< 25 */
	VENC_DRV_FRAME_RATE_29_97   = 2997,         /* /< 29.97 */
	VENC_DRV_FRAME_RATE_30      = 30,           /* /< 30 */
	VENC_DRV_FRAME_RATE_60      = 60,           /* /< 60 */
	VENC_DRV_FRAME_RATE_120     = 120,          /* /< 120 */
	VENC_DRV_FRAME_RATE_180     = 180,          /* /< 180 */
	VENC_DRV_FRAME_RATE_240     = 240,          /* /< 240 */
	VENC_DRV_FRAME_RATE_480     = 480,          /* /< 480 */
	VENC_DRV_FRAME_RATE_MAX     = 0xFFFFFFFF    /* /< Max VENC_DRV_FRAME_RATE_T value */
} VENC_DRV_FRAME_RATE_T;

typedef enum __VENC_DRV_START_OPT_T {
	VENC_DRV_START_OPT_NONE,                                /* /< Default value (not used) */
	VENC_DRV_START_OPT_ENCODE_SEQUENCE_HEADER,              /* /< Encode a Sequence header */
	VENC_DRV_START_OPT_ENCODE_SEQUENCE_HEADER_H264_SPS,     /* /< Encode a Sequence header H264 SPS */
	VENC_DRV_START_OPT_ENCODE_SEQUENCE_HEADER_H264_PPS,     /* /< Encode a Sequence header H264 PPS */
	VENC_DRV_START_OPT_ENCODE_FRAME,                        /* /< Encode a frame */
	VENC_DRV_START_OPT_ENCODE_KEY_FRAME,                    /* /< Encode a key frame */
	VENC_DRV_START_OPT_ENCODE_FINAL,                        /* /< Final encode (Only use to encode final frame) */
	VENC_DRV_START_OPT_ENCODE_DUMMY_NAL,                    /* /< Encode a dummy NAL for WFD */
	VENC_DRV_START_OPT_MAX = 0xFFFFFFFF                     /* /< Max VENC_DRV_START_OPT_T value */
} VENC_DRV_START_OPT_T;

typedef enum __VENC_DRV_MESSAGE_T {
	VENC_DRV_MESSAGE_NONE,                      /* /< Default value (not used) */
	VENC_DRV_MESSAGE_OK,                        /* /< Encode ok */
	VENC_DRV_MESSAGE_ERR,                       /* /< Encode error */
	VENC_DRV_MESSAGE_TIMEOUT,                   /* /< Encode timeout */
	VENC_DRV_MESSAGE_PARTIAL,                   /* /< Encode partial frame (ok means EOF) */
	VENC_DRV_MESSAGE_MAX = 0xFFFFFFFF           /* /< Max VENC_DRV_MESSAGE_T value */
} VENC_DRV_MESSAGE_T;

typedef enum __VENC_DRV_H264_VIDEO_PROFILE_T {
	VENC_DRV_H264_VIDEO_PROFILE_UNKNOWN              = 0,           /* /< Default value (not used) */
	VENC_DRV_H264_VIDEO_PROFILE_BASELINE             = (1 << 0),    /* /< Baseline */
	VENC_DRV_H264_VIDEO_PROFILE_CONSTRAINED_BASELINE = (1 << 1),    /* /< Constrained Baseline */
	VENC_DRV_H264_VIDEO_PROFILE_MAIN                 = (1 << 2),    /* /< Main */
	VENC_DRV_H264_VIDEO_PROFILE_EXTENDED             = (1 << 3),    /* /< Extended */
	VENC_DRV_H264_VIDEO_PROFILE_HIGH                 = (1 << 4),    /* /< High */
	VENC_DRV_H264_VIDEO_PROFILE_HIGH_10              = (1 << 5),    /* /< High 10 */
	VENC_DRV_H264_VIDEO_PROFILE_HIGH422              = (1 << 6),    /* /< High 422 */
	VENC_DRV_H264_VIDEO_PROFILE_HIGH444              = (1 << 7),    /* /< High 444 */
	VENC_DRV_H264_VIDEO_PROFILE_HIGH_10_INTRA        = (1 << 8),    /* /< High 10 Intra (Amendment 2) */
	VENC_DRV_H264_VIDEO_PROFILE_HIGH422_INTRA        = (1 << 9),    /* /< High 422 Intra (Amendment 2) */
	VENC_DRV_H264_VIDEO_PROFILE_HIGH444_INTRA        = (1 << 10),   /* /< High 444 Intra (Amendment 2) */
	VENC_DRV_H264_VIDEO_PROFILE_CAVLC444_INTRA       = (1 << 11),   /* /< CAVLC 444 Intra (Amendment 2) */
	VENC_DRV_H264_VIDEO_PROFILE_HIGH444_PREDICTIVE   = (1 << 12),   /* /< High 444 Predictive (Amendment 2) */
	VENC_DRV_H264_VIDEO_PROFILE_SCALABLE_BASELINE    = (1 << 13),   /* /< Scalable Baseline (Amendment 3) */
	VENC_DRV_H264_VIDEO_PROFILE_SCALABLE_HIGH        = (1 << 14),   /* /< Scalable High (Amendment 3) */
	VENC_DRV_H264_VIDEO_PROFILE_SCALABLE_HIGH_INTRA  = (1 << 15),   /* /< Scalable High Intra (Amendment 3) */
	VENC_DRV_H264_VIDEO_PROFILE_MULTIVIEW_HIGH       = (1 << 16),   /* /< Multiview High (Corrigendum 1 (2009)) */
	VENC_DRV_H264_VIDEO_PROFILE_MAX                  = 0xFFFFFFFF   /* /< Max VENC_DRV_H264_VIDEO_PROFILE_T value */
} VENC_DRV_H264_VIDEO_PROFILE_T;

typedef enum __VENC_DRV_VIDEO_LEVEL_T {
	VENC_DRV_VIDEO_LEVEL_UNKNOWN = 0,       /* /< Default value (not used) */
	VENC_DRV_VIDEO_LEVEL_0,                 /* /< VC1 */
	VENC_DRV_VIDEO_LEVEL_1,                 /* /< H264, HEVC, VC1, MPEG4 */
	VENC_DRV_VIDEO_LEVEL_1b,                /* /< H264, HEVC */
	VENC_DRV_VIDEO_LEVEL_1_1,               /* /< H264, HEVC */
	VENC_DRV_VIDEO_LEVEL_1_2,               /* /< H264, HEVC */
	VENC_DRV_VIDEO_LEVEL_1_3,               /* /< H264, HEVC */
	VENC_DRV_VIDEO_LEVEL_2,                 /* /< H264, HEVC, VC1, MPEG4 */
	VENC_DRV_VIDEO_LEVEL_2_1,               /* /< H264, HEVC */
	VENC_DRV_VIDEO_LEVEL_2_2,               /* /< H264, HEVC */
	VENC_DRV_VIDEO_LEVEL_3,                 /* /< H264, HEVC, VC1, MPEG4 */
	VENC_DRV_VIDEO_LEVEL_3_1,               /* /< H264, HEVC */
	VENC_DRV_VIDEO_LEVEL_3_2,               /* /< H264, HEVC */
	VENC_DRV_VIDEO_LEVEL_4,                 /* /< H264, HEVC, VC1 */
	VENC_DRV_VIDEO_LEVEL_4_1,               /* /< H264, HEVC */
	VENC_DRV_VIDEO_LEVEL_4_2,               /* /< H264, HEVC */
	VENC_DRV_VIDEO_LEVEL_5,                 /* /< H264, HEVC, HEVC */
	VENC_DRV_VIDEO_LEVEL_5_1,               /* /< H264, HEVC */
	VENC_DRV_VIDEO_LEVEL_LOW,               /* /< VC1, MPEG2 */
	VENC_DRV_VIDEO_LEVEL_MEDIUM,            /* /< VC1, MPEG2 */
	VENC_DRV_VIDEO_LEVEL_HIGH1440,          /* /< MPEG2 */
	VENC_DRV_VIDEO_LEVEL_HIGH,              /* /< VC1, MPEG2 */
	VENC_DRV_VIDEO_LEVEL_6,                 /* /< H263 */
	VENC_DRV_VIDEO_LEVEL_7,               /* /< H263 */
	VENC_DRV_VIDEO_LEVEL_MAX = 0xFFFFFFFF   /* /< Max VENC_DRV_VIDEO_LEVEL_T value */
} VENC_DRV_VIDEO_LEVEL_T;

typedef enum __VENC_DRV_SET_TYPE_T {
	VENC_DRV_SET_TYPE_UNKONW = 0,           /* /< Default value (not used) */
	VENC_DRV_SET_TYPE_RST,                  /* /< Set reset */
	VENC_DRV_SET_TYPE_CB,                   /* /< Set callback function */
	VENC_DRV_SET_TYPE_PARAM_RC,             /* /< Set rate control parameter */
	VENC_DRV_SET_TYPE_PARAM_ME,             /* /< Set motion estimation parameter */
	VENC_DRV_SET_TYPE_PARAM_EIS,            /* /< Set EIS parameter */
	VENC_DRV_SET_TYPE_PARAM_ENC,            /* /< Set encoder parameters such as I-frame period, etc. */
	VENC_DRV_SET_TYPE_STATISTIC_ON,         /* /< Enable statistic function */
	VENC_DRV_SET_TYPE_STATISTIC_OFF,        /* /< Disable statistic function */
	VENC_DRV_SET_TYPE_SET_OMX_TIDS,         /* /< Set OMX thread IDs */
	VENC_DRV_SET_TYPE_MPEG4_SHORT,          /* /< Set MPEG4 short header mode */
	VENC_DRV_SET_TYPE_FORCE_INTRA_ON,       /* /< Set Force Intra Frame on */
	VENC_DRV_SET_TYPE_FORCE_INTRA_OFF,      /* /< Set Force Intra Frame off */
	VENC_DRV_SET_TYPE_TIME_LAPSE,           /* /< Set time lapse */
	VENC_DRV_SET_TYPE_ALLOC_WORK_BUF,       /* /< Set to alloc working buffer */
	VENC_DRV_SET_TYPE_DUMP_WORK_BUF,        /* /< Set to dump working buffer */
	VENC_DRV_SET_TYPE_FREE_WORK_BUF,        /* /< Set to free working buffer */
	VENC_DRV_SET_TYPE_ADJUST_BITRATE,       /* /< Set to adjust bitrate */
	VENC_DRV_SET_TYPE_I_FRAME_INTERVAL,     /* /< Set I Frame interval */
	VENC_DRV_SET_TYPE_WFD_MODE,             /* /< Set Wifi-Display Mode */
	VENC_DRV_SET_TYPE_RECORD_SIZE,          /* /< Ser record size */
	VENC_DRV_SET_TYPE_USE_MCI_BUF,          /* /< Set to use MCI buffer */
	VENC_DRV_SET_TYPE_ADJUST_FRAMERATE,     /* /< Set frame rate */
	VENC_DRV_SET_TYPE_INIT_QP,              /* /< Set init QP */
	VENC_DRV_SET_TYPE_SKIP_FRAME,           /* /< Set skip one frame */
	VENC_DRV_SET_TYPE_SCENARIO,             /* /< Set VENC Scenario */
	VENC_DRV_SET_TYPE_PREPEND_HEADER,       /* /< Set prepend SPS/PPS before IDR */

	/* /< Set to Slow Motion Video Recording for header or frame */
	VENC_DRV_SET_TYPE_SLOW_MOTION_ENCODE,

	/* /< Set to Slow Motion Video Recording for encoded bs with post processing */
	VENC_DRV_SET_TYPE_SLOW_MOTION_POST_PROC,

	/* /< Set to Slow Motion Video Recording for Lock HW */
	VENC_DRV_SET_TYPE_SLOW_MOTION_LOCK_HW,

	/* /< Set to Slow Motion Video Recording for UnLock HW */
	VENC_DRV_SET_TYPE_SLOW_MOTION_UNLOCK_HW,

	VENC_DRV_SET_TYPE_NONREFP,              /* /< Set Enable/Disable Non reference P frame */
	VENC_DRV_SET_TYPE_CONFIG_QP,            /* /< Set init QP */
	VENC_DRV_SET_TYPE_MAX = 0xFFFFFFFF      /* /< Max VENC_DRV_SET_TYPE_T value */
} VENC_DRV_SET_TYPE_T;

typedef enum __VENC_DRV_GET_TYPE_T {
	VENC_DRV_GET_TYPE_UNKONW = 0,               /* /< Default value (not used) */
	VENC_DRV_GET_TYPE_PARAM_RC,                 /* /< Get rate control parameter */
	VENC_DRV_GET_TYPE_PARAM_ME,                 /* /< Get motion estimation parameter */
	VENC_DRV_GET_TYPE_PARAM_EIS,                /* /< Get EIS parameter */
	VENC_DRV_GET_TYPE_PARAM_ENC,                /* /< Get encoder parameters such as I-frame period, etc. */
	VENC_DRV_GET_TYPE_STATISTIC,                /* /< Get statistic. */
	VENC_DRV_GET_TYPE_GET_CPU_LOADING_INFO,     /* /< query the cpu loading info from kernel driver */
	VENC_DRV_GET_TYPE_GET_YUV_FORMAT,           /* /< Get YUV format */
	VENC_DRV_GET_TYPE_GET_CODEC_TIDS,
	/* for DirectLink Meta Mode + */
	VENC_DRV_GET_TYPE_ALLOC_META_HANDLE_LIST,           /* /< Alloc a handle to store meta handle list */
	VENC_DRV_GET_TYPE_GET_BUF_INFO_FROM_META_HANDLE,    /* /< Get buffer virtual address from meta buffer handle */

	/* /< free a handle allocated from VENC_DRV_GET_TYPE_ALLOC_META_HANDLE_LIST */
	VENC_DRV_GET_TYPE_FREE_META_HANDLE_LIST,
	/* for DirectLink Meta Mode - */
	VENC_DRV_GET_TYPE_MAX = 0xFFFFFFFF          /* /< Max VENC_DRV_GET_TYPE_MAX value */
} VENC_DRV_GET_TYPE_T;

typedef enum __VENC_DRV_MRESULT_T {
	VENC_DRV_MRESULT_OK = 0,                    /* /< Return Success */
	VENC_DRV_MRESULT_FAIL,                      /* /< Return Fail */
	VENC_DRV_MRESULT_MAX = 0x0FFFFFFF           /* /< Max VENC_DRV_MRESULT_T value */
} VENC_DRV_MRESULT_T;

typedef struct __VENC_DRV_PARAM_ENC_T {      /*union extend 64bits for TEE*/
	VENC_DRV_YUV_FORMAT_T   eVEncFormat;        /* /< [IN/OUT] YUV format */
	VAL_UINT32_T            u4Profile;          /* /< [IN/OUT] Profile */
	VAL_UINT32_T            u4Level;            /* /< [IN/OUT] Level */
	VAL_UINT32_T            u4Width;            /* /< [IN/OUT] Image Width */
	VAL_UINT32_T            u4Height;           /* /< [IN/OUT] Image Height */
	VAL_UINT32_T            u4BufWidth;         /* /< [IN/OUT] Buffer Width */
	VAL_UINT32_T            u4BufHeight;        /* /< [IN/OUT] Buffer Heigh */
	VAL_UINT32_T            u4NumPFrm;          /* /< [IN/OUT] The number of P frame between two I frame. */
	VAL_UINT32_T            u4NumBFrm;          /* /< [IN/OUT] The number of B frame between two reference frame. */
	VENC_DRV_FRAME_RATE_T   eFrameRate;         /* /< [IN/OUT] Frame rate */
	VAL_BOOL_T              fgInterlace;        /* /< [IN/OUT] Interlace coding. */
	union {
		VAL_VOID_T          *pvExtraEnc;
		VAL_UINT64_T        pvExtraEnc_ext64;
	};
	VAL_MEMORY_T            rExtraEncMem;       /* /< [IN/OUT] Extra Encoder Memory Info */
	VAL_BOOL_T              fgUseMCI;           /* /< [IN/OUT] Use MCI */
	VAL_BOOL_T              fgMultiSlice;       /* /< [IN/OUT] Is multi-slice bitstream ? */
	VAL_BOOL_T              fgMBAFF;
} VENC_DRV_PARAM_ENC_T;

typedef struct __VENC_DRV_PARAM_ENC_EXTRA_T {
	VAL_UINT32_T            u4IntraFrameRate;   /* /< [IN/OUT] Intra frame rate */
	VAL_UINT32_T            u4BitRate;          /* /< [IN/OUT] BitRate kbps */
	VAL_UINT32_T            u4FrameRateQ16;     /* /< [IN/OUT] Frame rate in Q16 format */
	VAL_UINT32_T            u4UseMBAFF;         /* /< [IN/OUT] Use MBAFF */
} VENC_DRV_PARAM_ENC_EXTRA_T;

typedef struct __VENC_DRV_TIMESTAMP_T {
	VAL_UINT32_T    u4TimeStamp[2];     /* /< [IN] Timestamp information */
} VENC_DRV_TIMESTAMP_T;

typedef struct __VENC_DRV_EIS_INPUT_T {
	VAL_UINT32_T    u4X;    /* /< [IN] Start coordination X */
	VAL_UINT32_T    u4Y;    /* /< [IN] Start coordination Y */
} VENC_DRV_EIS_INPUT_T;

typedef struct __VENC_DRV_PARAM_FRM_BUF_T {
	VAL_MEM_ADDR_T          rFrmBufAddr;        /* /< [IN] Frame buffer address */
	VAL_MEM_ADDR_T          rCoarseAddr;        /* /< [IN] Coarse address */
	VENC_DRV_TIMESTAMP_T    rTimeStamp;         /* /< [IN] Timestamp information */
	VENC_DRV_EIS_INPUT_T    rEISInput;          /* /< [IN] EIS information */
	VAL_UINT32_T            rSecMemHandle;      /* /< [IN/OUT] security memory handle for SVP */
} VENC_DRV_PARAM_FRM_BUF_T;

typedef struct __VENC_DRV_PARAM_BS_BUF_T {/*union extend 64bits for TEE */
	VAL_MEM_ADDR_T          rBSAddr;        /* /< [IN] Bitstream buffer address */
	union {
		VAL_ULONG_T         u4BSStartVA;    /* /< [IN] Bitstream fill start address */
		VAL_UINT64_T        u4BSStartVA_ext64;
	};
	union {
		VAL_ULONG_T         u4BSSize;       /* /< [IN] Bitstream size (filled bitstream in bytes) */
		VAL_UINT64_T        u4BSSize_ext64;
	};
	VENC_DRV_TIMESTAMP_T    rTimeStamp;     /* /< [IN] Time stamp information */
	VAL_UINT32_T            rSecMemHandle;  /* /< [IN/OUT] security memory handle for SVP */
} VENC_DRV_PARAM_BS_BUF_T;

typedef VENC_DRV_PARAM_BS_BUF_T * P_VENC_DRV_PARAM_BS_BUF_T;
typedef VENC_DRV_PARAM_FRM_BUF_T * P_VENC_DRV_PARAM_FRM_BUF_T;

typedef struct __VENC_DRV_DONE_RESULT_T {        /*union extend 64bits for TEE */
	VENC_DRV_MESSAGE_T          eMessage;           /* /< [OUT] Message, such as success or error code */
	union {
		P_VENC_DRV_PARAM_BS_BUF_T  prBSBuf;         /* /< [OUT] Bitstream information */
		VAL_UINT64_T               prBSBuf_ext64;
	};
	union {
		P_VENC_DRV_PARAM_FRM_BUF_T prFrmBuf;    /* /< [OUT] Input frame buffer information.*/
	/* if address is null, don't use this buffer, else reuse */
		VAL_UINT64_T               prFrmBuf_ext64;
	};
	VAL_BOOL_T                  fgIsKeyFrm;         /* /< [OUT] output is key frame or not */
	VAL_UINT32_T                u4HWEncodeTime;     /* /< [OUT] HW encode Time */
} VENC_DRV_DONE_RESULT_T;

/* venc_drv_if_public.h:726-889, the entry points libvcodecdrv.so exports. */
#pragma GCC visibility push(default)
VENC_DRV_MRESULT_T eVEncDrvQueryCapability(
	VENC_DRV_QUERY_TYPE_T a_eType,
	VAL_VOID_T *a_pvInParam,
	VAL_VOID_T *a_pvOutParam
);
VENC_DRV_MRESULT_T eVEncDrvCreate(
	VAL_HANDLE_T *a_phHandle,
	VENC_DRV_VIDEO_FORMAT_T a_eVideoFormat
);
VENC_DRV_MRESULT_T eVEncDrvRelease(
	VAL_HANDLE_T a_hHandle,
	VENC_DRV_VIDEO_FORMAT_T a_eVideoFormat
);
VENC_DRV_MRESULT_T eVEncDrvInit(
	VAL_HANDLE_T a_hHandle
);
VENC_DRV_MRESULT_T eVEncDrvDeInit(
	VAL_HANDLE_T a_hHandle
);
VENC_DRV_MRESULT_T eVEncDrvSetParam(
	VAL_HANDLE_T a_hHandle,
	VENC_DRV_SET_TYPE_T a_eType,
	VAL_VOID_T *a_pvInParam,
	VAL_VOID_T *a_pvOutParam
);
VENC_DRV_MRESULT_T eVEncDrvGetParam(
	VAL_HANDLE_T a_hHandle,
	VENC_DRV_GET_TYPE_T a_eType,
	VAL_VOID_T *a_pvInParam,
	VAL_VOID_T *a_pvOutParam
);
VENC_DRV_MRESULT_T eVEncDrvEncode(
	VAL_HANDLE_T a_hHandle,
	VENC_DRV_START_OPT_T a_eOpt,
	VENC_DRV_PARAM_FRM_BUF_T *a_prFrmBuf,
	VENC_DRV_PARAM_BS_BUF_T *a_prBSBuf,
	VENC_DRV_DONE_RESULT_T *a_prResult
);
#pragma GCC visibility pop

#ifdef __cplusplus
}
#endif

/* The layouts are part of the binary interface; a mismatch must fail here.
 * Sizes verified by compiling against the probe layout that the stock driver
 * accepted (tests/probe/enc2_t.c, SPEC.md 8). */
#ifndef __cplusplus
_Static_assert(sizeof(VENC_DRV_PARAM_ENC_T) == 152, "VENC_DRV_PARAM_ENC_T");
_Static_assert(sizeof(VENC_DRV_PARAM_ENC_EXTRA_T) == 16, "VENC_DRV_PARAM_ENC_EXTRA_T");
_Static_assert(sizeof(VENC_DRV_PARAM_FRM_BUF_T) == 72, "VENC_DRV_PARAM_FRM_BUF_T");
_Static_assert(sizeof(VENC_DRV_PARAM_BS_BUF_T) == 56, "VENC_DRV_PARAM_BS_BUF_T");
_Static_assert(sizeof(VENC_DRV_DONE_RESULT_T) == 32, "VENC_DRV_DONE_RESULT_T");
_Static_assert(sizeof(VENC_DRV_TIMESTAMP_T) == 8, "VENC_DRV_TIMESTAMP_T");
#endif

#endif /* MTKOSS_VENC_DRV_IF_H */
