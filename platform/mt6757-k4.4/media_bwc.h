// SPDX-License-Identifier: Apache-2.0
/*
 * SMI/BWC and MMDVFS kernel ABI for the MediaTek MT6757 family on the 4.4
 * kernel. Line references are to the pristine kernel drop
 * (pro7s-kernel-4.4-base):
 *   drivers/misc/mediatek/smi/variant/mtk_smi.h
 *   drivers/misc/mediatek/smi/smi_common.c
 *   drivers/misc/mediatek/smi/mmdvfs_mgr.h
 *   drivers/misc/mediatek/smi/mmdvfs_mgr_v2.c
 *   drivers/misc/mediatek/emi_bwl/mt6757/emi_bwl.c
 *
 * Differences from the MT6735 3.18 ABI (platform/mt6735-k3.18/media_bwc.h):
 *  - The SMI_BWC_SCEN enum has 18 scenarios (MT6735: 14); VR_SLOW, MM_GPU,
 *    WFD, VENC, ICFP, UI_IDLE, VSS, FORCE_MMDVFS, HDMI, HDMI4K all shift.
 *  - The DDR type strings are LPDDR3_1866 / LPDDR4_2667 (MT6735: LPDDR3_1600
 *    / LPDDR2_1066).
 *  - MMDVFS_SCEN_COUNT is 24 (MT6735: 20); the mmdvfs voltage enum gains
 *    MMDVFS_VOLTAGE_LOW_LOW.
 *  - The device node, sysfs paths, ioctl numbers and structure layouts are
 *    unchanged.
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
#define MEDIA_BWC_SMI_DEVICE "/dev/MTK_SMI" /* smi_common.c:2046 */
#define MEDIA_BWC_EMI_SCENARIO_PATH \
    "/sys/bus/platform/drivers/mem_bw_ctrl/concurrency_scenario" /* emi_bwl.c:356,388 */
#define MEDIA_BWC_DDR_TYPE_PATH \
    "/sys/bus/platform/drivers/ddr_type/ddr_type" /* emi_bwl.c:265 */

/* DDR type strings printed by ddr_type_show (emi_bwl.c:237-249). */
#define MEDIA_BWC_DDR_LPDDR3_1866 "LPDDR3_1866"
#define MEDIA_BWC_DDR_LPDDR4_2667 "LPDDR4_2667"

/* SMI ioctl requests, variant/mtk_smi.h:18-21,178-196.
 * Same numbers as the MT6735 3.18 header. */
#define MEDIA_BWC_IOC_SMI_BWC_CONFIG _IOW('O', 24, MTK_SMI_BWC_CONFIG)      /* mtk_smi.h:183 */
#define MEDIA_BWC_IOC_SMI_BWC_INFO_SET _IOWR('O', 28, MTK_SMI_BWC_INFO_SET) /* mtk_smi.h:188 */
#define MEDIA_BWC_IOC_SMI_BWC_INFO_GET _IOWR('O', 29, MTK_SMI_BWC_MM_INFO)  /* mtk_smi.h:190 */
#define MEDIA_BWC_IOC_MMDVFS_CMD _IOW('O', 88, MTK_MMDVFS_CMD)              /* mtk_smi.h:196 */

/* Concurrency scenarios (variant/mtk_smi.h:45-65). 18 scenarios; the MT6735
 * 3.18 header has 14 with different values from VR_SLOW on. */
typedef enum {
    MEDIA_SMI_BWC_SCEN_NORMAL = 0,            /* mtk_smi.h:46 */
    MEDIA_SMI_BWC_SCEN_VR = 1,                /* mtk_smi.h:47 */
    MEDIA_SMI_BWC_SCEN_SWDEC_VP = 2,          /* mtk_smi.h:48 */
    MEDIA_SMI_BWC_SCEN_VP = 3,                /* mtk_smi.h:49 */
    MEDIA_SMI_BWC_SCEN_VP_HIGH_FPS = 4,       /* mtk_smi.h:50 */
    MEDIA_SMI_BWC_SCEN_VP_HIGH_RESOLUTION = 5, /* mtk_smi.h:51 */
    MEDIA_SMI_BWC_SCEN_VR_SLOW = 6,           /* mtk_smi.h:52 */
    MEDIA_SMI_BWC_SCEN_MM_GPU = 7,            /* mtk_smi.h:53 */
    MEDIA_SMI_BWC_SCEN_WFD = 8,               /* mtk_smi.h:54 */
    MEDIA_SMI_BWC_SCEN_VENC = 9,              /* mtk_smi.h:55 */
    MEDIA_SMI_BWC_SCEN_ICFP = 10,             /* mtk_smi.h:56 */
    MEDIA_SMI_BWC_SCEN_UI_IDLE = 11,          /* mtk_smi.h:57 */
    MEDIA_SMI_BWC_SCEN_VSS = 12,              /* mtk_smi.h:58 */
    MEDIA_SMI_BWC_SCEN_FORCE_MMDVFS = 13,     /* mtk_smi.h:59 */
    MEDIA_SMI_BWC_SCEN_HDMI = 14,             /* mtk_smi.h:60 */
    MEDIA_SMI_BWC_SCEN_HDMI4K = 15,           /* mtk_smi.h:61 */
    MEDIA_SMI_BWC_SCEN_VPMJC = 16,            /* mtk_smi.h:62 */
    MEDIA_SMI_BWC_SCEN_N3D = 17,              /* mtk_smi.h:63 */
    MEDIA_SMI_BWC_SCEN_CNT = 18               /* mtk_smi.h:64 */
} MTK_SMI_BWC_SCEN;

typedef enum {
    MEDIA_SMI_BWC_INFO_CON_PROFILE = 0,        /* mtk_smi.h:150 */
    MEDIA_SMI_BWC_INFO_SENSOR_SIZE = 1,        /* mtk_smi.h:151 */
    MEDIA_SMI_BWC_INFO_VIDEO_RECORD_SIZE = 2,  /* mtk_smi.h:152 */
    MEDIA_SMI_BWC_INFO_DISP_SIZE = 3,          /* mtk_smi.h:153 */
    MEDIA_SMI_BWC_INFO_TV_OUT_SIZE = 4,        /* mtk_smi.h:154 */
    MEDIA_SMI_BWC_INFO_FPS = 5,                /* mtk_smi.h:155 */
    MEDIA_SMI_BWC_INFO_VIDEO_ENCODE_CODEC = 6, /* mtk_smi.h:156 */
    MEDIA_SMI_BWC_INFO_VIDEO_DECODE_CODEC = 7, /* mtk_smi.h:157 */
    MEDIA_SMI_BWC_INFO_HW_OVL_LIMIT = 8,       /* mtk_smi.h:158 */
    MEDIA_SMI_BWC_INFO_CNT = 9                 /* mtk_smi.h:159 */
} MEDIA_SMI_BWC_INFO_ID;

/* MMDVFS command types and camera-mode bits (mtk_smi.h:93-104,138-139). */
#define MEDIA_MMDVFS_CMD_TYPE_SET 0
#define MEDIA_MMDVFS_CMD_TYPE_QUERY 1
#define MEDIA_MMDVFS_CMD_TYPE_MMSYS_SET 2

#define MEDIA_MMDVFS_CAMERA_MODE_FLAG_DEFAULT 1
#define MEDIA_MMDVFS_CAMERA_MODE_FLAG_PIP (1 << 1)
#define MEDIA_MMDVFS_CAMERA_MODE_FLAG_VFB (1 << 2)
#define MEDIA_MMDVFS_CAMERA_MODE_FLAG_EIS_2_0 (1 << 3)
#define MEDIA_MMDVFS_CAMERA_MODE_FLAG_IVHDR (1 << 4)
#define MEDIA_MMDVFS_CAMERA_MODE_FLAG_STEREO (1 << 5)

/* MMDVFS query result steps, mmdvfs_mgr_v2.c:76-84 (same as MT6735). */
typedef enum {
    MEDIA_MMDVFS_STEP_LOW = 0,
    MEDIA_MMDVFS_STEP_HIGH = 1,
    MEDIA_MMDVFS_STEP_LOW2LOW = 2,
    MEDIA_MMDVFS_STEP_HIGH2LOW = 3,
    MEDIA_MMDVFS_STEP_LOW2HIGH = 4,
    MEDIA_MMDVFS_STEP_HIGH2HIGH = 5
} MEDIA_MMDVFS_STEP;

/* Scenario slots tracked by the MMDVFS driver, mmdvfs_mgr.h:131-133.
 * SMI_BWC_SCEN_CNT=18, then CAM_MON=18, MHL=19, MJC=20, DISP=21, ISP=22,
 * VP_HIGH_RESOLUTION=23, COUNT=24. (MT6735 3.18: COUNT=20.) */
#define MEDIA_MMDVFS_SCEN_COUNT 24

/* Initial hw_ovl_limit = SF_HWC_PIXEL_MAX_NORMAL (1920*1080*7),
 * smi_common.c:84,348-351. CONFIG_MTK_SMI_VARIANT is not set in
 * tk6757_66_n1_defconfig, so variant/smi_variant.c (2560*1600*7) is not
 * compiled. */
#define MEDIA_BWC_DEFAULT_HW_OVL_LIMIT 0xdd7c00

typedef struct {
    int scenario;
    int b_on_off;
} MTK_SMI_BWC_CONFIG; /* mtk_smi.h:107-110 */

typedef struct {
    int property;
    int value1;
    int value2;
} MTK_SMI_BWC_INFO_SET; /* mtk_smi.h:162-166 */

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
} MTK_SMI_BWC_MM_INFO; /* mtk_smi.h:169-180 */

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
} MTK_MMDVFS_CMD; /* mtk_smi.h:106-120 */

MEDIA_STATIC_ASSERT(sizeof(MTK_SMI_BWC_CONFIG) == 8, "MTK_SMI_BWC_CONFIG layout");
MEDIA_STATIC_ASSERT(sizeof(MTK_SMI_BWC_INFO_SET) == 12, "MTK_SMI_BWC_INFO_SET layout");
MEDIA_STATIC_ASSERT(sizeof(MTK_SMI_BWC_MM_INFO) == 56, "MTK_SMI_BWC_MM_INFO layout");
MEDIA_STATIC_ASSERT(sizeof(MTK_SMI_BWC_MM_INFO_USER) == 56, "MTK_SMI_BWC_MM_INFO_USER layout");
MEDIA_STATIC_ASSERT(sizeof(MTK_MMDVFS_CMD) == 28, "MTK_MMDVFS_CMD layout");

#endif /* MTKOSS_MEDIA_BWC_H */
