// SPDX-License-Identifier: Apache-2.0
/*
 * SMI/BWC and MMDVFS kernel ABI for the MediaTek MT6757 family on the 4.4
 * kernel. Line references are to the pristine kernel drop
 * (pro7s-kernel-4.4-base):
 *   drivers/misc/mediatek/include/mt-plat/mtk_smi.h
 *   drivers/misc/mediatek/smi/smi_common.c
 *   drivers/misc/mediatek/smi/mmdvfs_mgr.h
 *   drivers/misc/mediatek/smi/mmdvfs_mgr_v2.c
 *   drivers/misc/mediatek/emi_bwl/mt6757/emi_bwl.c
 *
 * The compiled userspace ABI header is include/mt-plat/mtk_smi.h: the smi
 * Makefile adds that directory to the include path
 * (drivers/misc/mediatek/smi/Makefile:17) and CONFIG_MTK_SMI_VARIANT is not
 * set in tk6757_66_n1_defconfig, so smi/variant/mtk_smi.h is NOT compiled.
 * The two headers agree everywhere except MTK_MMDVFS_CMD: only mt-plat's
 * version has the boost_disable/ddr_type/step fields (40 bytes) that
 * mmdvfs_mgr_v2.c reads (mmdvfs_mgr_v2.c:1272-1277), and only it defines
 * the GET/CONFIG/STEP_SET command types. The stock MT6757 libbwc.so issues
 * MTK_IOC_MMDVFS_CMD as 0x40284f58, the 40-byte encoding, which confirms
 * which header the userspace library was built against.
 *
 * Differences from the MT6735 3.18 ABI (platform/mt6735-k3.18/media_bwc.h):
 *  - The SMI_BWC_SCEN enum has 18 scenarios (MT6735: 14); VR_SLOW, MM_GPU,
 *    WFD, VENC, ICFP, UI_IDLE, VSS, FORCE_MMDVFS, HDMI, HDMI4K all shift.
 *  - The DDR type strings are LPDDR3_1866 / LPDDR4_2667 (MT6735: LPDDR3_1600
 *    / LPDDR2_1066).
 *  - MTK_MMDVFS_CMD is 40 bytes (MT6735: 28) and the MMDVFS command types
 *    are SET/QUERY/GET/CONFIG/STEP_SET (MT6735: SET/QUERY/MMSYS_SET); the
 *    MMDVFS ioctl number encodes the larger struct (0x40284f58 vs
 *    0x401c4f58).
 *  - MMDVFS_SCEN_COUNT is 24 (MT6735: 20); the mmdvfs voltage enum gains
 *    MMDVFS_VOLTAGE_LOW_LOW.
 *  - The stock libbwc.so's BWC::emi_bw_ctrl_set takes a caller-supplied
 *    char* buffer (MT6735: internal buffer); see
 *    MEDIA_BWC_EMI_CTRL_SET_WITH_BUFFER.
 *  - The device node, sysfs paths, SMI ioctl numbers and the SMI structure
 *    layouts are unchanged.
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

/* Default answer of the emulated ddr_type sysfs file in the tests. This is
 * a test-world fixture, not a hardware claim: the phone's DDR type is
 * detected at runtime by get_ddr_type() (emi_bwl.c:201) and is not recorded
 * in the stock dump (both strings appear in the stock kernel binary because
 * ddr_type_show prints either). The tests override it per case with
 * EMU_DDR_TYPE. */
#define MEDIA_BWC_DDR_DEFAULT MEDIA_BWC_DDR_LPDDR4_2667

/* SMI ioctl requests, include/mt-plat/mtk_smi.h:19-21,164,170,172,178.
 * The SMI numbers are the same as the MT6735 3.18 header; MMDVFS_CMD
 * encodes the 40-byte MTK_MMDVFS_CMD. */
#define MEDIA_BWC_IOC_SMI_BWC_CONFIG _IOW('O', 24, MTK_SMI_BWC_CONFIG)      /* mtk_smi.h:164 */
#define MEDIA_BWC_IOC_SMI_BWC_INFO_SET _IOWR('O', 28, MTK_SMI_BWC_INFO_SET) /* mtk_smi.h:170 */
#define MEDIA_BWC_IOC_SMI_BWC_INFO_GET _IOWR('O', 29, MTK_SMI_BWC_MM_INFO)  /* mtk_smi.h:172 */
#define MEDIA_BWC_IOC_MMDVFS_CMD _IOW('O', 88, MTK_MMDVFS_CMD)              /* mtk_smi.h:178 */

/* Concurrency scenarios (include/mt-plat/mtk_smi.h:45-65). 18 scenarios; the
 * MT6735 3.18 header has 14 with different values from VR_SLOW on. */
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
    MEDIA_SMI_BWC_INFO_CON_PROFILE = 0,        /* mtk_smi.h:127 */
    MEDIA_SMI_BWC_INFO_SENSOR_SIZE = 1,        /* mtk_smi.h:128 */
    MEDIA_SMI_BWC_INFO_VIDEO_RECORD_SIZE = 2,  /* mtk_smi.h:129 */
    MEDIA_SMI_BWC_INFO_DISP_SIZE = 3,          /* mtk_smi.h:130 */
    MEDIA_SMI_BWC_INFO_TV_OUT_SIZE = 4,        /* mtk_smi.h:131 */
    MEDIA_SMI_BWC_INFO_FPS = 5,                /* mtk_smi.h:132 */
    MEDIA_SMI_BWC_INFO_VIDEO_ENCODE_CODEC = 6, /* mtk_smi.h:133 */
    MEDIA_SMI_BWC_INFO_VIDEO_DECODE_CODEC = 7, /* mtk_smi.h:134 */
    MEDIA_SMI_BWC_INFO_HW_OVL_LIMIT = 8,       /* mtk_smi.h:135 */
    MEDIA_SMI_BWC_INFO_CNT = 9                 /* mtk_smi.h:136 */
} MEDIA_SMI_BWC_INFO_ID;

/* MMDVFS command types (include/mt-plat/mtk_smi.h:120-124). The MT6735
 * 3.18 header defines SET/QUERY/MMSYS_SET instead. */
#define MEDIA_MMDVFS_CMD_TYPE_SET 0
#define MEDIA_MMDVFS_CMD_TYPE_QUERY 1
#define MEDIA_MMDVFS_CMD_TYPE_GET 2
#define MEDIA_MMDVFS_CMD_TYPE_CONFIG 3
#define MEDIA_MMDVFS_CMD_TYPE_STEP_SET 4

/* Camera-mode bits (include/mt-plat/mtk_smi.h:98-103). */
#define MEDIA_MMDVFS_CAMERA_MODE_FLAG_DEFAULT 1
#define MEDIA_MMDVFS_CAMERA_MODE_FLAG_PIP (1 << 1)
#define MEDIA_MMDVFS_CAMERA_MODE_FLAG_VFB (1 << 2)
#define MEDIA_MMDVFS_CAMERA_MODE_FLAG_EIS_2_0 (1 << 3)
#define MEDIA_MMDVFS_CAMERA_MODE_FLAG_IVHDR (1 << 4)
#define MEDIA_MMDVFS_CAMERA_MODE_FLAG_STEREO (1 << 5)

/* MMDVFS vararg protocol of the stock library (SPEC.md part 2; stock
 * libbwc.so parse loop at 0x7538, jump table at 0x7564-0x758c). Pairs of
 * (type, value) follow the profile argument; MEDIA_MMDVFS_ARG_END
 * terminates the list. Types above 10 other than the terminator are
 * logged as unknown and consumed. The MT6735 stock library uses different
 * type numbers (platform/mt6735-k3.18/media_bwc.h). */
#define MEDIA_MMDVFS_ARG_SENSOR_SIZE 0
#define MEDIA_MMDVFS_ARG_SENSOR_FPS 1
#define MEDIA_MMDVFS_ARG_VENC_SIZE 10
#define MEDIA_MMDVFS_ARG_END 11

/* Camera-mode argument types: X(type, bit). The stock parse loop clears
 * the bit and sets it when the value is non-zero. Types 7 and 8 alias
 * IVHDR and type 9 aliases STEREO in the stock jump table. */
#define MEDIA_MMDVFS_CAMERA_ARGS(X) \
    X(2, MEDIA_MMDVFS_CAMERA_MODE_FLAG_PIP) \
    X(3, MEDIA_MMDVFS_CAMERA_MODE_FLAG_VFB) \
    X(4, MEDIA_MMDVFS_CAMERA_MODE_FLAG_EIS_2_0) \
    X(5, MEDIA_MMDVFS_CAMERA_MODE_FLAG_IVHDR) \
    X(6, MEDIA_MMDVFS_CAMERA_MODE_FLAG_STEREO) \
    X(7, MEDIA_MMDVFS_CAMERA_MODE_FLAG_IVHDR) \
    X(8, MEDIA_MMDVFS_CAMERA_MODE_FLAG_IVHDR) \
    X(9, MEDIA_MMDVFS_CAMERA_MODE_FLAG_STEREO)

/* MMDVFS query result steps, mmdvfs_mgr_v2.c:168-175 (same values as
 * MT6735). */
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

/* Stock libbwc.so ABI capability: the MT6757 stock library's
 * BWC::emi_bw_ctrl_set has the signature
 * (BWC_PROFILE_TYPE, BWC_VCODEC_TYPE, bool, char*)
 * (_ZN3BWC15emi_bw_ctrl_setE16BWC_PROFILE_TYPE15BWC_VCODEC_TYPEbPc): it
 * builds "<emi> ON|OFF" in the caller's buffer and writes that, returning
 * -1 when the buffer is NULL. The MT6735 stock library's 3-argument version
 * uses an internal buffer. Defined only on platforms whose stock library
 * has the 4-argument form. */
#define MEDIA_BWC_EMI_CTRL_SET_WITH_BUFFER 1

/* Stock libbwc.so ABI capability: the MT6757 stock library exports
 * BWC::emi_ddr_type_string_get(char*, int)
 * (_ZN3BWC23emi_ddr_type_string_getEPci, stock 0x7144) and
 * BWC::emi_ddr_type_get() reads the DDR type through it; Profile_Change
 * calls it directly as well. The MT6735 stock library has no such export
 * and emi_ddr_type_get() reads the sysfs file inline. */
#define MEDIA_BWC_DDR_TYPE_STRING_GET 1

/* Stock libbwc.so ABI capability: the MT6757 BWCProfile constructor takes
 * const char* (_ZN10BWCProfileC1EiPKciS1_); the MT6735 one takes char*
 * (_ZN10BWCProfileC1EiPciS0_). */
#define MEDIA_BWC_PROFILE_CTOR_CONST 1

/* Stock libbwc.so ABI capability: the MT6757 stock library exports the
 * MMDVFS v2 helpers mmdvfs_get_current_step, mmdvfs_get_current_mmclk,
 * mmdvfs_get_current_mmclk_step, mmdvfs_platform_config,
 * mmdvfs_resovle_step_from_cmd, mmdvfs_resovle_mmclk_from_cmd and
 * mmdvfs_direct_mmclk_step_set (stock 0x76f8-0x7a00); the MT6735 stock
 * library exports only mmdvfs_query/mmdvfs_set. */
#define MEDIA_BWC_MMDVFS_V2_EXPORTS 1

/* Test-harness capability: the MT6757 stock libraries call the fortified
 * __read_chk/__write_chk, and the phone's libc implements them with an
 * internal tail call that bypasses LD_PRELOAD interposition of read/write
 * (stock libc.so __write_chk at 0x50cac branches to the internal 0x75200).
 * The emulated kernel shim therefore interposes the chk variants itself.
 * The MT6735 stock libraries call read/write directly. */
#define MEDIA_BWC_FORTIFY_SYSCALL_WRAPPERS 1

/* Emulated-kernel model selector: the MT6757 kernel builds
 * mmdvfs_mgr_v2.c with MMDVFS_O1 (drivers/misc/mediatek/smi/Makefile:
 * mt6757 -> -DSMI_OLY -> mmdvfs_mgr_v2.c:26-27) and the v2 command model
 * (SET/QUERY/GET/CONFIG/STEP_SET, mmdvfs_mgr_v2.c:1200-1290). The MT6735
 * 3.18 kernel builds the D1 mmdvfs_mgr.c model instead. */
#define MEDIA_MMDVFS_V2_MODEL 1

/* MMDVFS v2 model constants (drivers/misc/mediatek/include/mt-plat/
 * mtk_smi.h:68-77 and drivers/misc/mediatek/smi/mmdvfs_mgr.h). The voltage
 * enum values are the scenario voltage levels, distinct from the
 * MEDIA_MMDVFS_STEP query results above. */
#define MEDIA_MMDVFS_VOLTAGE_LOW 0         /* mtk_smi.h:71 */
#define MEDIA_MMDVFS_VOLTAGE_HIGH 1        /* mtk_smi.h:73 */
#define MEDIA_MMDVFS_VOLTAGE_DEFAULT_STEP 2 /* mtk_smi.h:74 */
#define MEDIA_MMDVFS_VOLTAGE_LOW_LOW 3     /* mtk_smi.h:75 */
#define MEDIA_MMDVFS_VOLTAGE_COUNT 4       /* mtk_smi.h:76 */

/* QUERY voltage rank table {1, 2, -1, 0} indexed by voltage,
 * mmdvfs_mgr_v2.c:1231-1233. */
#define MEDIA_MMDVFS_VOLTAGE_RANK_LOW 1
#define MEDIA_MMDVFS_VOLTAGE_RANK_HIGH 2
#define MEDIA_MMDVFS_VOLTAGE_RANK_DEFAULT_STEP (-1)
#define MEDIA_MMDVFS_VOLTAGE_RANK_LOW_LOW 0

/* mmsys clock levels, mmdvfs_mgr.h:51-53. */
#define MEDIA_MMSYS_CLK_LOW 0
#define MEDIA_MMSYS_CLK_HIGH 1
#define MEDIA_MMSYS_CLK_MEDIUM 2
#define MEDIA_MMSYS_CLK_COUNT 3

/* GET result and STEP_SET request field packing, mmdvfs_mgr.h:126-129. */
#define MEDIA_MMDVFS_STEP_FIELD_LEN 8
#define MEDIA_MMDVFS_STEP_FIELD_MASK 0xFF
#define MEDIA_MMDVFS_MMCLK_FIELD_MASK 0xFF00
#define MEDIA_MMDVFS_DDR_TYPE_AUTO_SELECT 0xFF /* mmdvfs_mgr.h:129 */

/* Sensor pixel count that forces the high voltage step,
 * mmdvfs_mgr_v2.c:77-81 (MMDVFS_PIXEL_NUM_10M). */
#define MEDIA_MMDVFS_PIXEL_NUM_SENSOR_FULL 10000000

typedef struct {
    int scenario;
    int b_on_off;
} MTK_SMI_BWC_CONFIG; /* mtk_smi.h:79-82 */

typedef struct {
    int property;
    int value1;
    int value2;
} MTK_SMI_BWC_INFO_SET; /* mtk_smi.h:139-143 */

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
} MTK_SMI_BWC_MM_INFO; /* mtk_smi.h:146-157 */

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
    unsigned int boost_disable;
    unsigned int ddr_type;
    unsigned int step;
    unsigned int venc_size;
    unsigned int ret;
} MTK_MMDVFS_CMD; /* mtk_smi.h:105-118, 40 bytes */

MEDIA_STATIC_ASSERT(sizeof(MTK_SMI_BWC_CONFIG) == 8, "MTK_SMI_BWC_CONFIG layout");
MEDIA_STATIC_ASSERT(sizeof(MTK_SMI_BWC_INFO_SET) == 12, "MTK_SMI_BWC_INFO_SET layout");
MEDIA_STATIC_ASSERT(sizeof(MTK_SMI_BWC_MM_INFO) == 56, "MTK_SMI_BWC_MM_INFO layout");
MEDIA_STATIC_ASSERT(sizeof(MTK_SMI_BWC_MM_INFO_USER) == 56, "MTK_SMI_BWC_MM_INFO_USER layout");
MEDIA_STATIC_ASSERT(sizeof(MTK_MMDVFS_CMD) == 40, "MTK_MMDVFS_CMD layout");

#endif /* MTKOSS_MEDIA_BWC_H */
