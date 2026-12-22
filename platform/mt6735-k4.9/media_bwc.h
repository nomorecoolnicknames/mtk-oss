// SPDX-License-Identifier: Apache-2.0
/*
 * SMI/BWC and MMDVFS kernel ABI for the MediaTek MT6735/MT6737 family on the
 * 4.9 kernel. Line references are to the kernel tree:
 *   drivers/misc/mediatek/include/mt-plat/mtk_smi.h
 *   drivers/misc/mediatek/smi/smi_legacy.c
 *   drivers/misc/mediatek/smi/mmdvfs_mgr.c
 *   drivers/misc/mediatek/smi/mmdvfs_mgr.h
 *   drivers/misc/mediatek/smi/smi_configuration.h
 *   drivers/misc/mediatek/emi_bwl/mt6735/emi_bwl.c
 *
 * Porting note (3.18 -> 4.9): the 3.18 header cited mt-plat/mt_smi.h and
 * smi/smi_common.c. On 4.9 the SMI driver actually built for this platform
 * (CONFIG_MTK_SMI_VARIANT is not set, so smi/Makefile builds smi_legacy.o
 * only; mtk-smi.c is not in any obj-y line) is smi_legacy.c, which includes
 * <mtk_smi.h> -- drivers/misc/mediatek/include/mt-plat/mtk_smi.h. A twin
 * header mt-plat/mt_smi.h still exists but belongs to the unbuilt variant
 * driver and carries a DIFFERENT scenario enum; every value below follows
 * mtk_smi.h, the header the compiled driver uses.
 *
 * WARNING: the BWC scenario enum was reordered wholesale on 4.9
 * (mtk_smi.h:44-65). Most MEDIA_SMI_BWC_SCEN_* values differ from 3.18;
 * each entry notes its 3.18 value.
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
#define MEDIA_BWC_SMI_DEVICE "/dev/MTK_SMI" /* smi_legacy.c:1372 (name), :1398 (class_create), :1405-1406 (device_create); major 190 at mtk_smi.h:17 */
#define MEDIA_BWC_EMI_SCENARIO_PATH \
    "/sys/bus/platform/drivers/mem_bw_ctrl/concurrency_scenario" /* emi_bwl.c:36-38 (driver name), :530 (DRIVER_ATTR), :561-562 (driver_create_file) */
#define MEDIA_BWC_DDR_TYPE_PATH \
    "/sys/bus/platform/drivers/ddr_type/ddr_type" /* emi_bwl.c:43-45 (driver name), :468 (DRIVER_ATTR), :572 (driver_create_file) */

/* DDR type strings printed by ddr_type_show (emi_bwl.c:444-451). */
#define MEDIA_BWC_DDR_LPDDR3_1600 "LPDDR3_1600" /* emi_bwl.c:446-447 */
#define MEDIA_BWC_DDR_LPDDR2_1066 "LPDDR2_1066" /* emi_bwl.c:448-449 */

/* Answer of the emulated ddr_type file in the tests (test-world fixture). */
#define MEDIA_BWC_DDR_DEFAULT MEDIA_BWC_DDR_LPDDR3_1600

/* SMI ioctl requests, mtk_smi.h:19-22 (MTK_IOW/IOR/IOWR, magic 'O'), :174-191.
 * Dispatch: smi_legacy.c:872-960 (smi_ioctl; cases at :884, :897, :910, :944).
 * Note: MTK_IOC_SMI_BWC_STATE (mtk_smi.h:175) exists in the header but has NO
 * case in the 4.9 smi_legacy.c dispatch -- the 3.18 libbwc get_smi_bw_state
 * query has no kernel handler on this kernel. */
#define MEDIA_BWC_IOC_SMI_BWC_CONFIG _IOW('O', 24, MTK_SMI_BWC_CONFIG)      /* mtk_smi.h:174 */
#define MEDIA_BWC_IOC_SMI_BWC_INFO_SET _IOWR('O', 28, MTK_SMI_BWC_INFO_SET) /* mtk_smi.h:182 */
#define MEDIA_BWC_IOC_SMI_BWC_INFO_GET _IOWR('O', 29, MTK_SMI_BWC_MM_INFO)  /* mtk_smi.h:184 */
#define MEDIA_BWC_IOC_MMDVFS_CMD _IOW('O', 88, MTK_MMDVFS_CMD)              /* mtk_smi.h:190-191; struct grew 28 -> 44 bytes on 4.9, so the encoded request number differs from 3.18 */

/* Concurrency scenarios, mtk_smi.h:44-65. The 4.9 enum was reordered
 * wholesale vs 3.18; each entry keeps its 3.18 name and notes the 3.18
 * value. Entries marked "new on k4.9" have no 3.18 counterpart. */
typedef enum {
    MEDIA_SMI_BWC_SCEN_NORMAL = 0,        /* mtk_smi.h:45; 3.18: 0 (unchanged) */
    MEDIA_SMI_BWC_SCEN_UI_IDLE = 1,       /* mtk_smi.h:46; 3.18: 9 */
    MEDIA_SMI_BWC_SCEN_VPMJC = 2,         /* mtk_smi.h:47; new on k4.9 */
    MEDIA_SMI_BWC_SCEN_FORCE_MMDVFS = 3,  /* mtk_smi.h:48; 3.18: 11 */
    MEDIA_SMI_BWC_SCEN_HDMI = 4,          /* mtk_smi.h:49; 3.18: 12 */
    MEDIA_SMI_BWC_SCEN_HDMI4K = 5,        /* mtk_smi.h:50; 3.18: 13 */
    MEDIA_SMI_BWC_SCEN_WFD = 6,           /* mtk_smi.h:51; 3.18: 6 (unchanged) */
    MEDIA_SMI_BWC_SCEN_VENC = 7,          /* mtk_smi.h:52; 3.18: 7 (unchanged) */
    MEDIA_SMI_BWC_SCEN_SWDEC_VP = 8,      /* mtk_smi.h:53; 3.18: 2 */
    MEDIA_SMI_BWC_SCEN_VP = 9,            /* mtk_smi.h:54; 3.18: 3 */
    MEDIA_SMI_BWC_SCEN_VP_HIGH_FPS = 10,  /* mtk_smi.h:55; new on k4.9 */
    MEDIA_SMI_BWC_SCEN_VP_HIGH_RESOLUTION = 11, /* mtk_smi.h:56; new on k4.9 */
    MEDIA_SMI_BWC_SCEN_VR = 12,           /* mtk_smi.h:57; 3.18: 1 */
    MEDIA_SMI_BWC_SCEN_VR_SLOW = 13,      /* mtk_smi.h:58; 3.18: 4 */
    MEDIA_SMI_BWC_SCEN_VSS = 14,          /* mtk_smi.h:59; 3.18: 10 */
    MEDIA_SMI_BWC_SCEN_CAM_PV = 15,       /* mtk_smi.h:60; new on k4.9 */
    MEDIA_SMI_BWC_SCEN_CAM_CP = 16,       /* mtk_smi.h:61; new on k4.9 */
    MEDIA_SMI_BWC_SCEN_ICFP = 17,         /* mtk_smi.h:62; 3.18: 8 */
    MEDIA_SMI_BWC_SCEN_MM_GPU = 18,       /* mtk_smi.h:63; 3.18: 5 */
    MEDIA_SMI_BWC_SCEN_CNT = 19           /* mtk_smi.h:64; 3.18: 14 */
} MTK_SMI_BWC_SCEN;

/* The stock libbwc.so of the phones on this kernel line was built for the
 * 3.18 kernel of the same SoC (M5c stock libbwc.so: MMDVFS request 0x401c4f58
 * in mmdvfs_query/mmdvfs_set, 28-byte command). Its profile tables therefore
 * hold 3.18 scenario numbers, which mean something else to this kernel: stock
 * 8 is ICFP, 8 here is SWDEC_VP. The library keeps the stock numbers in its
 * tables and its C++ API and converts them just before the ioctl.
 * X(number in the 3.18 mt_smi.h:34-47 enum, scenario name). */
#define MEDIA_BWC_STOCK_SCENARIOS(X) \
    X(0, NORMAL) \
    X(1, VR) \
    X(2, SWDEC_VP) \
    X(3, VP) \
    X(4, VR_SLOW) \
    X(5, MM_GPU) \
    X(6, WFD) \
    X(7, VENC) \
    X(8, ICFP) \
    X(9, UI_IDLE) \
    X(10, VSS) \
    X(11, FORCE_MMDVFS) \
    X(12, HDMI) \
    X(13, HDMI4K)

/* smi_bwc_config refuses an unknown scenario with -EINVAL
 * (smi_legacy.c:512-516); 3.18 returned a raw -1. */
#define MEDIA_SMI_CONFIG_BAD_ERRNO EINVAL

/* BWC.MM property ids, mtk_smi.h:136-147. Values unchanged from 3.18. */
typedef enum {
    MEDIA_SMI_BWC_INFO_CON_PROFILE = 0,        /* mtk_smi.h:137 */
    MEDIA_SMI_BWC_INFO_SENSOR_SIZE = 1,        /* mtk_smi.h:138 */
    MEDIA_SMI_BWC_INFO_VIDEO_RECORD_SIZE = 2,  /* mtk_smi.h:139 */
    MEDIA_SMI_BWC_INFO_DISP_SIZE = 3,          /* mtk_smi.h:140 */
    MEDIA_SMI_BWC_INFO_TV_OUT_SIZE = 4,        /* mtk_smi.h:141 */
    MEDIA_SMI_BWC_INFO_FPS = 5,                /* mtk_smi.h:142 */
    MEDIA_SMI_BWC_INFO_VIDEO_ENCODE_CODEC = 6, /* mtk_smi.h:143 */
    MEDIA_SMI_BWC_INFO_VIDEO_DECODE_CODEC = 7, /* mtk_smi.h:144 */
    MEDIA_SMI_BWC_INFO_HW_OVL_LIMIT = 8,       /* mtk_smi.h:145 */
    MEDIA_SMI_BWC_INFO_CNT = 9                 /* mtk_smi.h:146 */
} MEDIA_SMI_BWC_INFO_ID;

/* MMDVFS command types, mtk_smi.h:127-133. */
#define MEDIA_MMDVFS_CMD_TYPE_SET 0    /* mtk_smi.h:127; 3.18: 0 (unchanged) */
#define MEDIA_MMDVFS_CMD_TYPE_QUERY 1  /* mtk_smi.h:128; 3.18: 1 (unchanged) */
/* unknown on k4.9: the 3.18 MEDIA_MMDVFS_CMD_TYPE_MMSYS_SET (value 2) has no
 * equivalent -- mtk_smi.h:129 defines value 2 as MTK_MMDVFS_CMD_TYPE_GET and
 * no MMSYS_SET command exists; would be settled by the 4.9 stock libbwc /
 * libmmdvfs userspace. Name kept with the 3.18 value for compile
 * compatibility; do not rely on it. */
#define MEDIA_MMDVFS_CMD_TYPE_MMSYS_SET 2 /* 3.18: 2; unknown on k4.9 (4.9 value 2 is CMD_TYPE_GET) */
/* New on k4.9 (mtk_smi.h:129-133): */
#define MEDIA_MMDVFS_CMD_TYPE_GET 2       /* mtk_smi.h:129 */
#define MEDIA_MMDVFS_CMD_TYPE_CONFIG 3    /* mtk_smi.h:130 */
#define MEDIA_MMDVFS_CMD_TYPE_STEP_SET 4  /* mtk_smi.h:131 */
#define MEDIA_MMDVFS_CMD_TYPE_VPU_STEP_SET 10 /* mtk_smi.h:132 */
#define MEDIA_MMDVFS_CMD_TYPE_VPU_STEP_GET 11 /* mtk_smi.h:133 */

/* Camera-mode bits, mtk_smi.h:100-108. The first six are unchanged from
 * 3.18; MVHDR/ZVHDR/DUAL_ZOOM are new on 4.9. */
#define MEDIA_MMDVFS_CAMERA_MODE_FLAG_DEFAULT 1        /* mtk_smi.h:100 */
#define MEDIA_MMDVFS_CAMERA_MODE_FLAG_PIP (1 << 1)     /* mtk_smi.h:101 */
#define MEDIA_MMDVFS_CAMERA_MODE_FLAG_VFB (1 << 2)     /* mtk_smi.h:102 */
#define MEDIA_MMDVFS_CAMERA_MODE_FLAG_EIS_2_0 (1 << 3) /* mtk_smi.h:103 */
#define MEDIA_MMDVFS_CAMERA_MODE_FLAG_IVHDR (1 << 4)   /* mtk_smi.h:104 */
#define MEDIA_MMDVFS_CAMERA_MODE_FLAG_STEREO (1 << 5)  /* mtk_smi.h:105 */
#define MEDIA_MMDVFS_CAMERA_MODE_FLAG_MVHDR (1 << 6)     /* mtk_smi.h:106; new on k4.9 */
#define MEDIA_MMDVFS_CAMERA_MODE_FLAG_ZVHDR (1 << 7)     /* mtk_smi.h:107; new on k4.9 */
#define MEDIA_MMDVFS_CAMERA_MODE_FLAG_DUAL_ZOOM (1 << 8) /* mtk_smi.h:108; new on k4.9 */

/* MMDVFS vararg protocol of the stock library (SPEC.md part 2): a userspace
 * ABI, the same in the M5c and the CT07 stock libbwc.so. */
#define MEDIA_MMDVFS_ARG_SENSOR_SIZE 0
#define MEDIA_MMDVFS_ARG_SENSOR_FPS 1
#define MEDIA_MMDVFS_ARG_VENC_SIZE 7
#define MEDIA_MMDVFS_ARG_END 8
#define MEDIA_MMDVFS_CAMERA_ARGS(X) \
    X(2, MEDIA_MMDVFS_CAMERA_MODE_FLAG_PIP) \
    X(3, MEDIA_MMDVFS_CAMERA_MODE_FLAG_VFB) \
    X(4, MEDIA_MMDVFS_CAMERA_MODE_FLAG_EIS_2_0) \
    X(5, MEDIA_MMDVFS_CAMERA_MODE_FLAG_IVHDR)

/* Stock libbwc.so return values, as on 3.18 (platform/mt6735-k3.18/
 * media_bwc.h explains both); the M5c stock library behaves the same. */
#define MEDIA_BWC_PROFILE_ADD_RETURNS_LOG 1
#define MEDIA_BWC_SETTER_RETURNS_HELPER_RESULT 1

/* The manager built here is the SMI_D2 variant of mmdvfs_mgr.c: a camera
 * scenario needs the high step from this sensor size on (mmdvfs_mgr.c:54,
 * :164-172), and entering or leaving a scenario moves the step as well
 * (:344-399). Selects the emulated model of the tests. */
#define MEDIA_MMDVFS_D2_MODEL 1
#define MEDIA_MMDVFS_PIXEL_NUM_SENSOR_6M 5800000
/* MMDVFS_CAM_MON_SCEN = SMI_BWC_SCEN_CNT, mmdvfs_mgr.h:71. */
#define MEDIA_MMDVFS_SCEN_CAM_MON 19

/* MMDVFS query result steps, mmdvfs_mgr.c:77-84 ("remember to sync with user
 * space"). Values unchanged from 3.18. mmdvfs_mgr.c is the manager built for
 * this platform (smi/Makefile: CONFIG_MACH_MT6735M + CONFIG_MTK_FB=y selects
 * mmdvfs_mgr.o over mmdvfs_mgr_default.o). */
typedef enum {
    MEDIA_MMDVFS_STEP_LOW = 0,       /* mmdvfs_mgr.c:78 */
    MEDIA_MMDVFS_STEP_HIGH = 1,      /* mmdvfs_mgr.c:78 */
    MEDIA_MMDVFS_STEP_LOW2LOW = 2,   /* mmdvfs_mgr.c:80 */
    MEDIA_MMDVFS_STEP_HIGH2LOW = 3,  /* mmdvfs_mgr.c:81 */
    MEDIA_MMDVFS_STEP_LOW2HIGH = 4,  /* mmdvfs_mgr.c:82 */
    MEDIA_MMDVFS_STEP_HIGH2HIGH = 5  /* mmdvfs_mgr.c:83 */
} MEDIA_MMDVFS_STEP;

/* Scenario slots tracked by the MMDVFS driver: mmdvfs_mgr.h:71-76 starts at
 * MMDVFS_CAM_MON_SCEN = SMI_BWC_SCEN_CNT (19, mtk_smi.h:64) and adds 11 more
 * entries, so MMDVFS_SCEN_COUNT = 30. 3.18: 20. */
#define MEDIA_MMDVFS_SCEN_COUNT 30 /* mmdvfs_mgr.h:71-76; 3.18: 20 */

/* Initial hw_ovl_limit = SF_HWC_PIXEL_MAX_NORMAL (1920*1080*7 = 0xdd7c00),
 * the initializer of g_smi_bwc_mm_info.hw_ovl_limit (smi_legacy.c:81-85; the
 * same constant is in smi_configuration.h:26). Unchanged from 3.18. */
#define MEDIA_BWC_DEFAULT_HW_OVL_LIMIT 0xdd7c00 /* smi_legacy.c:81,84 */

typedef struct {
    int scenario;
    int b_on_off;
} MTK_SMI_BWC_CONFIG; /* mtk_smi.h:79-83; layout unchanged from 3.18 */

typedef struct {
    int property;
    int value1;
    int value2;
} MTK_SMI_BWC_INFO_SET; /* mtk_smi.h:149-153; layout unchanged from 3.18 */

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
} MTK_SMI_BWC_MM_INFO; /* mtk_smi.h:156-167; layout unchanged from 3.18 */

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

/* MMDVFS command, mtk_smi.h:111-125. LAYOUT CHANGED vs 3.18: the 3.18 struct
 * was { type, scen, sensor_size, sensor_fps, camera_mode, venc_size, ret }
 * (28 bytes); 4.9 inserts boost_disable, ddr_type, step after camera_mode and
 * preview_size after venc_size (44 bytes). Because MEDIA_BWC_IOC_MMDVFS_CMD
 * encodes sizeof(MTK_MMDVFS_CMD), the ioctl request number itself differs
 * from 3.18. */
typedef struct {
    unsigned int type;
    MTK_SMI_BWC_SCEN scen;
    unsigned int sensor_size;
    unsigned int sensor_fps;
    unsigned int camera_mode;
    unsigned int boost_disable; /* new on k4.9, mtk_smi.h:118 */
    unsigned int ddr_type;      /* new on k4.9, mtk_smi.h:119 */
    unsigned int step;          /* new on k4.9, mtk_smi.h:120 */
    unsigned int venc_size;
    unsigned int preview_size;  /* new on k4.9, mtk_smi.h:122 */
    unsigned int ret;
} MTK_MMDVFS_CMD; /* mtk_smi.h:111-125; 3.18: 28 bytes, 4.9: 44 bytes */

MEDIA_STATIC_ASSERT(sizeof(MTK_SMI_BWC_CONFIG) == 8, "MTK_SMI_BWC_CONFIG layout");
MEDIA_STATIC_ASSERT(sizeof(MTK_SMI_BWC_INFO_SET) == 12, "MTK_SMI_BWC_INFO_SET layout");
MEDIA_STATIC_ASSERT(sizeof(MTK_SMI_BWC_MM_INFO) == 56, "MTK_SMI_BWC_MM_INFO layout");
MEDIA_STATIC_ASSERT(sizeof(MTK_SMI_BWC_MM_INFO_USER) == 56, "MTK_SMI_BWC_MM_INFO_USER layout");
MEDIA_STATIC_ASSERT(sizeof(MTK_MMDVFS_CMD) == 44, "MTK_MMDVFS_CMD layout (3.18: 28)");

#endif /* MTKOSS_MEDIA_BWC_H */
