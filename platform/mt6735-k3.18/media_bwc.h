// SPDX-License-Identifier: Apache-2.0
/*
 * SMI/BWC and MMDVFS kernel ABI for the MediaTek MT6735/MT6737 family on the
 * 3.18 kernel. Line references are to the kernel tree:
 *   drivers/misc/mediatek/include/mt-plat/mt_smi.h
 *   drivers/misc/mediatek/smi/smi_common.c
 *   drivers/misc/mediatek/smi/smi_info_util.c
 *   drivers/misc/mediatek/smi/mmdvfs_mgr.c
 *   drivers/misc/mediatek/smi/mmdvfs_mgr.h
 *   drivers/misc/mediatek/emi_bwl/mt6735/emi_bwl.c
 */
#ifndef MTKOSS_MEDIA_BWC_H
#define MTKOSS_MEDIA_BWC_H

#include <stddef.h>
#include <stdint.h>
#include <sys/ioctl.h>

#ifndef MEDIA_STATIC_ASSERT
#if defined(__cplusplus)
#define MEDIA_STATIC_ASSERT(cond, msg) static_assert(cond, msg)
#elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
#define MEDIA_STATIC_ASSERT(cond, msg) _Static_assert(cond, msg)
#else
#define MEDIA_STATIC_ASSERT(cond, msg)
#endif
#endif

/* Device node and sysfs attributes. */
#define MEDIA_BWC_SMI_DEVICE "/dev/MTK_SMI" /* smi_common.c:1565-1573 */
#define MEDIA_BWC_EMI_SCENARIO_PATH \
    "/sys/bus/platform/drivers/mem_bw_ctrl/concurrency_scenario" /* emi_bwl.c:23-27,535,566-567 */
#define MEDIA_BWC_DDR_TYPE_PATH \
    "/sys/bus/platform/drivers/ddr_type/ddr_type" /* emi_bwl.c:30-34,455,573-577 */

/* DDR type strings printed by ddr_type_show (emi_bwl.c:431-438). */
#define MEDIA_BWC_DDR_LPDDR3_1600 "LPDDR3_1600"
#define MEDIA_BWC_DDR_LPDDR2_1066 "LPDDR2_1066"

/* Default answer of the emulated ddr_type sysfs file in the tests (test-world
 * fixture; the phone reports its real type at runtime via get_ddr_type()). */
#define MEDIA_BWC_DDR_DEFAULT MEDIA_BWC_DDR_LPDDR3_1600

/* SMI ioctl requests, mt_smi.h:6-9,143-157. */
#define MEDIA_BWC_IOC_SMI_BWC_CONFIG _IOW('O', 24, MTK_SMI_BWC_CONFIG)      /* mt_smi.h:143 */
#define MEDIA_BWC_IOC_SMI_BWC_INFO_SET _IOWR('O', 28, MTK_SMI_BWC_INFO_SET) /* mt_smi.h:149 */
#define MEDIA_BWC_IOC_SMI_BWC_INFO_GET _IOWR('O', 29, MTK_SMI_BWC_MM_INFO)  /* mt_smi.h:151 */
#define MEDIA_BWC_IOC_MMDVFS_CMD _IOW('O', 88, MTK_MMDVFS_CMD)              /* mt_smi.h:157 */

/* Concurrency scenarios (mt_smi.h:33-49). */
typedef enum {
    MEDIA_SMI_BWC_SCEN_NORMAL = 0,        /* mt_smi.h:34 */
    MEDIA_SMI_BWC_SCEN_VR = 1,            /* mt_smi.h:35 */
    MEDIA_SMI_BWC_SCEN_SWDEC_VP = 2,      /* mt_smi.h:36 */
    MEDIA_SMI_BWC_SCEN_VP = 3,            /* mt_smi.h:37 */
    MEDIA_SMI_BWC_SCEN_VR_SLOW = 4,       /* mt_smi.h:38 */
    MEDIA_SMI_BWC_SCEN_MM_GPU = 5,        /* mt_smi.h:39 */
    MEDIA_SMI_BWC_SCEN_WFD = 6,           /* mt_smi.h:40 */
    MEDIA_SMI_BWC_SCEN_VENC = 7,          /* mt_smi.h:41 */
    MEDIA_SMI_BWC_SCEN_ICFP = 8,          /* mt_smi.h:42 */
    MEDIA_SMI_BWC_SCEN_UI_IDLE = 9,       /* mt_smi.h:43 */
    MEDIA_SMI_BWC_SCEN_VSS = 10,          /* mt_smi.h:44 */
    MEDIA_SMI_BWC_SCEN_FORCE_MMDVFS = 11, /* mt_smi.h:45 */
    MEDIA_SMI_BWC_SCEN_HDMI = 12,         /* mt_smi.h:46 */
    MEDIA_SMI_BWC_SCEN_HDMI4K = 13,       /* mt_smi.h:47 */
    MEDIA_SMI_BWC_SCEN_CNT = 14           /* mt_smi.h:48 */
} MTK_SMI_BWC_SCEN;

typedef enum {
    MEDIA_SMI_BWC_INFO_CON_PROFILE = 0,        /* mt_smi.h:106 */
    MEDIA_SMI_BWC_INFO_SENSOR_SIZE = 1,        /* mt_smi.h:107 */
    MEDIA_SMI_BWC_INFO_VIDEO_RECORD_SIZE = 2,  /* mt_smi.h:108 */
    MEDIA_SMI_BWC_INFO_DISP_SIZE = 3,          /* mt_smi.h:109 */
    MEDIA_SMI_BWC_INFO_TV_OUT_SIZE = 4,        /* mt_smi.h:110 */
    MEDIA_SMI_BWC_INFO_FPS = 5,                /* mt_smi.h:111 */
    MEDIA_SMI_BWC_INFO_VIDEO_ENCODE_CODEC = 6, /* mt_smi.h:112 */
    MEDIA_SMI_BWC_INFO_VIDEO_DECODE_CODEC = 7, /* mt_smi.h:113 */
    MEDIA_SMI_BWC_INFO_HW_OVL_LIMIT = 8,       /* mt_smi.h:114 */
    MEDIA_SMI_BWC_INFO_CNT = 9                 /* mt_smi.h:115 */
} MEDIA_SMI_BWC_INFO_ID;

/* MMDVFS command types and camera-mode bits (mt_smi.h:81-86,101-103). */
#define MEDIA_MMDVFS_CMD_TYPE_SET 0
#define MEDIA_MMDVFS_CMD_TYPE_QUERY 1
#define MEDIA_MMDVFS_CMD_TYPE_MMSYS_SET 2

#define MEDIA_MMDVFS_CAMERA_MODE_FLAG_DEFAULT 1
#define MEDIA_MMDVFS_CAMERA_MODE_FLAG_PIP (1 << 1)
#define MEDIA_MMDVFS_CAMERA_MODE_FLAG_VFB (1 << 2)
#define MEDIA_MMDVFS_CAMERA_MODE_FLAG_EIS_2_0 (1 << 3)
#define MEDIA_MMDVFS_CAMERA_MODE_FLAG_IVHDR (1 << 4)
#define MEDIA_MMDVFS_CAMERA_MODE_FLAG_STEREO (1 << 5)

/* MMDVFS vararg protocol of the stock library (SPEC.md part 2). Pairs of
 * (type, value) follow the profile argument; MEDIA_MMDVFS_ARG_END
 * terminates the list. Types without a case are logged as unknown and
 * consumed. The MT6757 stock library uses different type numbers
 * (platform/mt6757-k4.4/media_bwc.h). */
#define MEDIA_MMDVFS_ARG_SENSOR_SIZE 0
#define MEDIA_MMDVFS_ARG_SENSOR_FPS 1
#define MEDIA_MMDVFS_ARG_VENC_SIZE 7
#define MEDIA_MMDVFS_ARG_END 8

/* Camera-mode argument types: X(type, bit). The stock parse loop clears
 * the bit and sets it when the value is non-zero. */
#define MEDIA_MMDVFS_CAMERA_ARGS(X) \
    X(2, MEDIA_MMDVFS_CAMERA_MODE_FLAG_PIP) \
    X(3, MEDIA_MMDVFS_CAMERA_MODE_FLAG_VFB) \
    X(4, MEDIA_MMDVFS_CAMERA_MODE_FLAG_EIS_2_0) \
    X(5, MEDIA_MMDVFS_CAMERA_MODE_FLAG_IVHDR)

/* Stock libbwc.so ABI capability: the MT6735 BWC::_Profile_Add and
 * BWC::_Profile_Remove return the __android_log_print result of their
 * "should not be used outside BWC lib" log (stock 0x5c30 and 0x5c70 tail
 * calls; the epilogue pops straight back with the log result in r0). The
 * MT6757 stock library's stack-canary epilogue overwrites r0 with the
 * canary difference, so they return 0 (stock 0x6df0-0x6e00 and
 * 0x6e68-0x6e78). Defined only on platforms whose stock library returns
 * the log result. */
#define MEDIA_BWC_PROFILE_ADD_RETURNS_LOG 1

/* Stock libbwc.so ABI capability: the MT6735 BWC::*_Set wrappers
 * (SensorSize_Set, VideoRecordSize_Set, DisplaySize_Set, TvOutSize_Set,
 * Fps_Set, VideoEncodeCodec_Set, VideoDecodeCodec_Set) return the
 * BWCHelper::set_bwc_mm_property result. The MT6757 stock wrappers discard
 * it: their stack-canary epilogue leaves the canary difference (0) in r0,
 * so they return 0 even when the property set fails (stock SensorSize_Set
 * 0x6a36-0x6a46, Fps_Set 0x6c36-0x6c46). Defined only on platforms whose
 * stock library returns the helper result. */
#define MEDIA_BWC_SETTER_RETURNS_HELPER_RESULT 1

/* MMDVFS query result steps, mmdvfs_mgr.c:75-84. */
typedef enum {
    MEDIA_MMDVFS_STEP_LOW = 0,
    MEDIA_MMDVFS_STEP_HIGH = 1,
    MEDIA_MMDVFS_STEP_LOW2LOW = 2,
    MEDIA_MMDVFS_STEP_HIGH2LOW = 3,
    MEDIA_MMDVFS_STEP_LOW2HIGH = 4,
    MEDIA_MMDVFS_STEP_HIGH2HIGH = 5
} MEDIA_MMDVFS_STEP;

/* Scenario slots tracked by the D1 MMDVFS driver, mmdvfs_mgr.h:128-131. */
#define MEDIA_MMDVFS_SCEN_COUNT 20

/* Initial hw_ovl_limit = SF_HWC_PIXEL_MAX_NORMAL (1920*1080*7), smi_common.c:54-55,274-278. */
#define MEDIA_BWC_DEFAULT_HW_OVL_LIMIT 0xdd7c00

typedef struct {
    int scenario;
    int b_on_off;
} MTK_SMI_BWC_CONFIG; /* mt_smi.h:62-65 */

typedef struct {
    int property;
    int value1;
    int value2;
} MTK_SMI_BWC_INFO_SET; /* mt_smi.h:118-122 */

typedef struct {
    unsigned int flag;
    int concurrent_profile;
    int sensor_size[2];
    int video_record_size[2];
    int display_size[2];
    int tv_out_size[2];
    int fps;
    int video_encode_codec;
    int video_decode_codec;
    int hw_ovl_limit;
} MTK_SMI_BWC_MM_INFO; /* mt_smi.h:125-136 */

/* The stock userspace header names the same 56-byte structure
 * MTK_SMI_BWC_MM_INFO_USER; the C++ method symbols carry that name, so it is
 * a separate type (a typedef alias would mangle as the kernel name). */
typedef struct {
    unsigned int flag;
    int concurrent_profile;
    int sensor_size[2];
    int video_record_size[2];
    int display_size[2];
    int tv_out_size[2];
    int fps;
    int video_encode_codec;
    int video_decode_codec;
    int hw_ovl_limit;
} MTK_SMI_BWC_MM_INFO_USER;

typedef struct {
    unsigned int type;
    MTK_SMI_BWC_SCEN scen;
    unsigned int sensor_size;
    unsigned int sensor_fps;
    unsigned int camera_mode;
    unsigned int venc_size;
    unsigned int ret;
} MTK_MMDVFS_CMD; /* mt_smi.h:88-99 */

MEDIA_STATIC_ASSERT(sizeof(MTK_SMI_BWC_CONFIG) == 8, "MTK_SMI_BWC_CONFIG layout");
MEDIA_STATIC_ASSERT(sizeof(MTK_SMI_BWC_INFO_SET) == 12, "MTK_SMI_BWC_INFO_SET layout");
MEDIA_STATIC_ASSERT(sizeof(MTK_SMI_BWC_MM_INFO) == 56, "MTK_SMI_BWC_MM_INFO layout");
MEDIA_STATIC_ASSERT(sizeof(MTK_SMI_BWC_MM_INFO_USER) == 56, "MTK_SMI_BWC_MM_INFO_USER layout");
MEDIA_STATIC_ASSERT(sizeof(MTK_MMDVFS_CMD) == 28, "MTK_MMDVFS_CMD layout");

#endif /* MTKOSS_MEDIA_BWC_H */
