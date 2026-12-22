// SPDX-License-Identifier: Apache-2.0
/*
 * /dev/mtk_disp_mgr user-space ABI for the MTK 4.9 display driver.
 * Transcribed from drivers/misc/mediatek/video/include/disp_session.h and
 * drivers/misc/mediatek/video/mt6735/videox/mtk_disp_mgr.c of the 4.9
 * kernel (Linux 4.9, CONFIG_MACH_MT6735M=y, so the mt6735m variant of the
 * driver is built: drivers/misc/mediatek/video/mt6735/videox/Makefile:59-62
 * and drivers/misc/mediatek/video/mt6735/dispsys/Makefile:53-56).
 *
 * This header describes the NATIVE 4.9 ABI: the layouts and ioctl numbers
 * disp_session.h defines and mtk_disp_mgr_ioctl()
 * (mtk_disp_mgr.c:2439, fops at :2641-2651) dispatches. Two further
 * interfaces exist on the same node and are documented at the bottom of
 * this file:
 *  - a 32-bit compat path (mtk_disp_mgr_compat_ioctl, mtk_disp_mgr.c:2552;
 *    case labels built from drivers/misc/mediatek/video/mt6735/videox/
 *    compat_mtk_disp_mgr.h) whose struct layouts are out of sync with the
 *    native header (compat_disp_input_config lacks dataspace, dim_color,
 *    src_v_pitch and compress; compat_disp_session_input_config lacks
 *    ccorr_config; compat_disp_session_info lacks density;
 *    compat_disp_caps_info and compat_disp_layer_info are smaller).
 *    A 32-bit caller is served EXACTLY what that switch matches: when the
 *    driver's compat handler returns -ENOIOCTLCMD the vfs does not fall
 *    back to unlocked_ioctl - fs/compat_ioctl.c:1600-1617 sends the word
 *    to the generic compat table and do_ioctl_trans() and then returns
 *    -ENOTTY (drivers pass pointer-free commands through themselves
 *    inside their compat handler, e.g. compat_ion_ioctl). So a 32-bit
 *    caller using the native ILP32 sizes below is served only where the
 *    compat layout agrees with the native one; SET_INPUT_BUFFER (206),
 *    GET_SESSION_INFO (208), GET_DISPLAY_CAPS (219) and QUERY_VALID_LAYER
 *    (222) match no compat label and are unserved.
 *  - a vendor "legacy" shim that re-serves 3.18-layout calls
 *    (disp_session.h:583-716, handlers in mtk_disp_mgr.c). It is a
 *    device-tree patch, not the native ABI, and its case labels are
 *    compiled LP64, so it is reachable only from 64-bit callers; from a
 *    32-bit caller every legacy word gets -ENOTTY (same vfs path as
 *    above). The kernel comments around it say the device's userspace
 *    speaks the 3.18 layout, and the call-site scan of the phone's own
 *    stock composer blobs confirms it for both of them (32-bit and
 *    64-bit) - see components/hwc/SPEC.md, the mt6735-k4.9 section. The
 *    native-numbers caller is forge_hwc.c, the device tree's own open
 *    build, not the stock blob.
 *
 * Ioctl command words encode the struct size through _IOW, so the sizes
 * matter as much as the numbers; the static asserts at the bottom give
 * both the LP64 (arm64) and ILP32 (arm32) sizes.
 */
#pragma once

#include <stdint.h>
#include <sys/ioctl.h>

/* disp_session.h:18; class_create/device_create with this name at
 * mtk_disp_mgr.c:2674-2677 (3.18 cited mtk_disp_mgr.c:2260-2263). */
#define DISP_SESSION_DEVICE "mtk_disp_mgr"
#define HWC_DISP_DEVICE "/dev/" DISP_SESSION_DEVICE

/* disp_session.h:20-21 */
#define DISP_NO_ION_FD ((int)(~0U >> 1))
#define DISP_NO_USE_LAEYR_ID ((int)(~0U >> 1))

/* disp_session.h:23-27 */
#define MAKE_DISP_FORMAT_ID(id, bpp) (((id) << 8) | (bpp))
#define DISP_SESSION_MODE(id) (((id) >> 24) & 0xff)
#define DISP_SESSION_TYPE(id) (((id) >> 16) & 0xff)
#define DISP_SESSION_DEV(id) ((id)&0xff)
#define MAKE_DISP_SESSION(type, dev) (unsigned int)((type) << 16 | (dev))

/* disp_session.h:29 (size of disp_caps_info.rsz_in_res_list) */
#define RSZ_RES_LIST_NUM 8

/* disp_session.h:35-46. 4.9 adds DISP_IF_SLIMPORT (11); 3.18 ended at
 * DISP_IF_EPD (10). Values 5 and 6 are unused in both lines. */
typedef enum {
    DISP_IF_TYPE_DBI = 0,
    DISP_IF_TYPE_DPI,
    DISP_IF_TYPE_DSI0,
    DISP_IF_TYPE_DSI1,
    DISP_IF_TYPE_DSIDUAL,
    DISP_IF_HDMI = 7,
    DISP_IF_HDMI_SMARTBOOK,
    DISP_IF_MHL,
    DISP_IF_EPD,
    DISP_IF_SLIMPORT
} DISP_IF_TYPE;

/* disp_session.h:48-52 (unchanged from 3.18) */
typedef enum {
    DISP_IF_FORMAT_RGB565 = 0,
    DISP_IF_FORMAT_RGB666,
    DISP_IF_FORMAT_RGB888
} DISP_IF_FORMAT;

/* disp_session.h:54-58 (unchanged from 3.18) */
typedef enum { DISP_IF_MODE_VIDEO = 0, DISP_IF_MODE_COMMAND } DISP_IF_MODE;

/* disp_session.h:60-65 (unchanged from 3.18) */
typedef enum {
    DISP_ORIENTATION_0 = 0,
    DISP_ORIENTATION_90 = 1,
    DISP_ORIENTATION_180 = 2,
    DISP_ORIENTATION_270 = 3
} DISP_ORIENTATION;

/* disp_session.h:67-96. 4.9 adds the PARGB/PABGR/PRGBA/PBGRA variants,
 * DIM, the 1010102 and FP16 formats and DISP_FORMAT_NUM; every 3.18
 * value is unchanged. */
typedef enum {
    DISP_FORMAT_UNKNOWN = 0,
    DISP_FORMAT_RGB565 = MAKE_DISP_FORMAT_ID(1, 2),
    DISP_FORMAT_RGB888 = MAKE_DISP_FORMAT_ID(2, 3),
    DISP_FORMAT_BGR888 = MAKE_DISP_FORMAT_ID(3, 3),
    DISP_FORMAT_ARGB8888 = MAKE_DISP_FORMAT_ID(4, 4),
    DISP_FORMAT_ABGR8888 = MAKE_DISP_FORMAT_ID(5, 4),
    DISP_FORMAT_RGBA8888 = MAKE_DISP_FORMAT_ID(6, 4),
    DISP_FORMAT_BGRA8888 = MAKE_DISP_FORMAT_ID(7, 4),
    DISP_FORMAT_YUV422 = MAKE_DISP_FORMAT_ID(8, 2),
    DISP_FORMAT_XRGB8888 = MAKE_DISP_FORMAT_ID(9, 4),
    DISP_FORMAT_XBGR8888 = MAKE_DISP_FORMAT_ID(10, 4),
    DISP_FORMAT_RGBX8888 = MAKE_DISP_FORMAT_ID(11, 4),
    DISP_FORMAT_BGRX8888 = MAKE_DISP_FORMAT_ID(12, 4),
    DISP_FORMAT_UYVY = MAKE_DISP_FORMAT_ID(13, 2),
    DISP_FORMAT_YUV420_P = MAKE_DISP_FORMAT_ID(14, 2),
    DISP_FORMAT_YV12 = MAKE_DISP_FORMAT_ID(16, 1),
    DISP_FORMAT_PARGB8888 = MAKE_DISP_FORMAT_ID(17, 4),
    DISP_FORMAT_PABGR8888 = MAKE_DISP_FORMAT_ID(18, 4),
    DISP_FORMAT_PRGBA8888 = MAKE_DISP_FORMAT_ID(19, 4),
    DISP_FORMAT_PBGRA8888 = MAKE_DISP_FORMAT_ID(20, 4),
    DISP_FORMAT_DIM = MAKE_DISP_FORMAT_ID(21, 0),
    DISP_FORMAT_RGBA1010102 = MAKE_DISP_FORMAT_ID(22, 4),
    DISP_FORMAT_PRGBA1010102 = MAKE_DISP_FORMAT_ID(23, 4),
    DISP_FORMAT_RGBA_FP16 = MAKE_DISP_FORMAT_ID(24, 8),
    DISP_FORMAT_PRGBA_FP16 = MAKE_DISP_FORMAT_ID(25, 8),
    DISP_FORMAT_NUM = MAKE_DISP_FORMAT_ID(26, 0),
    DISP_FORMAT_BPP_MASK = 0xFF
} DISP_FORMAT;

/* disp_session.h:98-108 (unchanged from 3.18) */
typedef enum {
    DISP_LAYER_2D = 0,
    DISP_LAYER_3D_SBS_0 = 0x1,
    DISP_LAYER_3D_SBS_90 = 0x2,
    DISP_LAYER_3D_SBS_180 = 0x3,
    DISP_LAYER_3D_SBS_270 = 0x4,
    DISP_LAYER_3D_TAB_0 = 0x10,
    DISP_LAYER_3D_TAB_90 = 0x20,
    DISP_LAYER_3D_TAB_180 = 0x30,
    DISP_LAYER_3D_TAB_270 = 0x40
} DISP_LAYER_TYPE;

/* disp_session.h:110-118 (unchanged from 3.18) */
typedef enum {
    DISP_NORMAL_BUFFER = 0,
    DISP_PROTECT_BUFFER = 1,
    DISP_SECURE_BUFFER = 2,
    DISP_SECURE_BUFFER_SHIFT = 0x10002
} DISP_BUFFER_TYPE;

/* disp_session.h:120-127 (unchanged from 3.18) */
typedef enum { DISP_BUFFER_ION = 0, DISP_BUFFER_ALPHA = 1, DISP_BUFFER_MVA = 2 } DISP_BUFFER_SOURCE;

/* disp_session.h:129-134 (unchanged from 3.18) */
typedef enum {
    DISP_ALPHA_ONE = 0,
    DISP_ALPHA_SRC = 1,
    DISP_ALPHA_SRC_INVERT = 2,
    DISP_ALPHA_INVALID = 3
} DISP_ALPHA_TYPE;

/* disp_session.h:136-140 (unchanged from 3.18) */
typedef enum {
    DISP_SESSION_PRIMARY = 1,
    DISP_SESSION_EXTERNAL = 2,
    DISP_SESSION_MEMORY = 3
} DISP_SESSION_TYPE_T;

/* disp_session.h:142-146 (unchanged from 3.18) */
typedef enum {
    DISP_YUV_BT601_FULL = 0,
    DISP_YUV_BT601 = 1,
    DISP_YUV_BT709 = 2
} DISP_YUV_RANGE_ENUM;

/* disp_session.h:148-166. 4.9 inserts the DUAL_* and TRIPLE_* modes
 * before DISP_SESSION_MODE_NUM, so MODE_NUM moves 6 -> 10; every 3.18
 * mode keeps its value. */
typedef enum {
    DISP_INVALID_SESSION_MODE = 0,
    DISP_SESSION_DIRECT_LINK_MODE = 1,
    DISP_SESSION_DECOUPLE_MODE = 2,
    DISP_SESSION_DIRECT_LINK_MIRROR_MODE = 3,
    DISP_SESSION_DECOUPLE_MIRROR_MODE = 4,
    DISP_SESSION_RDMA_MODE,
    DISP_SESSION_DUAL_DIRECT_LINK_MODE,
    DISP_SESSION_DUAL_DECOUPLE_MODE,
    DISP_SESSION_DUAL_RDMA_MODE,
    DISP_SESSION_TRIPLE_DIRECT_LINK_MODE,
    DISP_SESSION_MODE_NUM
} DISP_MODE;

/* disp_session.h:168-175 (unchanged from 3.18) */
typedef enum {
    SESSION_USER_INVALID = -1,
    SESSION_USER_HWC = 0,
    SESSION_USER_GUIEXT = 1,
    SESSION_USER_AEE = 2,
    SESSION_USER_PANDISP = 3,
    SESSION_USER_CNT
} DISP_SESSION_USER;

/* disp_session.h:177-181 (unchanged from 3.18) */
typedef enum {
    DISP_OUTPUT_UNKNOWN = 0,
    DISP_OUTPUT_MEMORY = 1,
    DISP_OUTPUT_DECOUPLE = 2
} DISP_DC_TYPE;

/* disp_session.h:183-188 (unchanged from 3.18) */
typedef enum {
    TRIGGER_NORMAL = 0,
    TRIGGER_SUSPEND = 1,
    TRIGGER_RESUME = 2,
    TRIGGER_MODE_MAX_NUM
} EXTD_TRIGGER_MODE;

/* disp_session.h:190-200 (layout unchanged from 3.18) */
typedef struct disp_session_config_t {
    DISP_SESSION_TYPE_T type;
    unsigned int device_id;
    DISP_MODE mode;
    unsigned int session_id;
    DISP_SESSION_USER user;
    unsigned int present_fence_idx;
    DISP_DC_TYPE dc_type;
    int need_merge;
    EXTD_TRIGGER_MODE tigger_mode;
} disp_session_config;

/* disp_session.h:202-207 (layout unchanged from 3.18) */
typedef struct {
    unsigned int session_id;
    unsigned int vsync_cnt;
    unsigned long long vsync_ts;
    int lcm_fps;
} disp_session_vsync_config;

/* disp_session.h:209-214 (new in 4.9) */
typedef struct layer_dirty_roi_t {
    uint16_t dirty_x;
    uint16_t dirty_y;
    uint16_t dirty_w;
    uint16_t dirty_h;
} layer_dirty_roi;

/* disp_session.h:216-265. Completely re-laid-out against 3.18: the
 * pointers moved to the front, the geometry fields shrank from
 * unsigned int to uint16_t, the small flags from unsigned int to
 * uint8_t, and 4.9 added dataspace, src_fence_fd/src_fence_struct,
 * dim_color, dirty_roi_addr/dirty_roi_num, src_v_pitch, ext_sel_layer
 * and compress. Every 3.18 field NAME still exists, so existing users
 * compile unchanged, but the byte layout and the ioctl word (which
 * encodes the size) are different. */
typedef struct disp_input_config_t {
    void* src_base_addr;
    void* src_phy_addr;
    DISP_BUFFER_SOURCE buffer_source;
    DISP_BUFFER_TYPE security;
    DISP_FORMAT src_fmt;
    DISP_ALPHA_TYPE src_alpha;
    DISP_ALPHA_TYPE dst_alpha;
    DISP_YUV_RANGE_ENUM yuv_range;
    int dataspace;

    DISP_ORIENTATION layer_rotation;
    DISP_LAYER_TYPE layer_type;
    DISP_ORIENTATION video_rotation;

    uint32_t next_buff_idx;
    int src_fence_fd;     /* fence to wait before using this buffer, -1 if invalid */
    void* src_fence_struct; /* kernel-internal fence struct */

    uint32_t src_color_key;
    uint32_t frm_sequence;
    uint32_t dim_color;

    void* dirty_roi_addr;
    uint16_t dirty_roi_num;

    uint16_t src_v_pitch;
    uint16_t src_pitch;
    uint16_t src_offset_x, src_offset_y;
    uint16_t src_width, src_height;
    uint16_t tgt_offset_x, tgt_offset_y;
    uint16_t tgt_width, tgt_height;

    uint8_t alpha_enable;
    uint8_t alpha;
    uint8_t sur_aen;
    uint8_t src_use_color_key;
    uint8_t layer_id;
    uint8_t layer_enable;
    uint8_t src_direct_link;

    uint8_t isTdshp;
    uint8_t identity;
    uint8_t connected_type;
    int8_t ext_sel_layer;

    uint8_t compress;
} disp_input_config;

/* disp_session.h:267-285. 4.9 inserts src_fence_fd and
 * src_fence_struct before frm_sequence; the 3.18 fields are otherwise
 * unchanged. */
typedef struct disp_output_config_t {
    void* va;
    void* pa;
    DISP_FORMAT fmt;
    unsigned int x;
    unsigned int y;
    unsigned int width;
    unsigned int height;
    unsigned int pitch;
    unsigned int pitchUV;
    DISP_BUFFER_TYPE security;
    unsigned int buff_idx;
    unsigned int interface_idx;
    int src_fence_fd;       /* fence to wait before using this buffer, -1 if invalid */
    void* src_fence_struct; /* kernel-internal fence struct */
    unsigned int frm_sequence;
} disp_output_config;

/* disp_session.h:287-291 (new in 4.9). is_dirty is a kernel bool
 * (1 byte); uint8_t keeps the same layout in userspace. */
typedef struct disp_ccorr_config_t {
    uint8_t is_dirty;
    int mode;
    int color_matrix[16];
} disp_ccorr_config;

/* disp_session.h:293-299. 4.9 grows the layer array from 8 to 12
 * records and appends ccorr_config; the 3.18 header fields are
 * unchanged. */
typedef struct disp_session_input_config_t {
    DISP_SESSION_USER setter;
    unsigned int session_id;
    unsigned int config_layer_num;
    disp_input_config config[12];
    disp_ccorr_config ccorr_config;
} disp_session_input_config;

/* disp_session.h:301-304 (member layout follows disp_output_config) */
typedef struct disp_session_output_config_t {
    unsigned int session_id;
    disp_output_config config;
} disp_session_output_config;

/* disp_session.h:306-309 (unchanged from 3.18) */
typedef struct disp_session_layer_num_config_t {
    unsigned int session_id;
    unsigned int max_layer_num;
} disp_session_layer_num_config;

/* disp_session.h:311-343 (new in 4.9; the FRAME_CONFIG payload is still
 * disp_session_output_config, see the ioctl table) */
typedef struct disp_frame_cfg_t {
    DISP_SESSION_USER setter;
    unsigned int session_id;

    unsigned int input_layer_num;
    disp_input_config input_cfg[12];
    unsigned int overlap_layer_num;

    unsigned int const_layer_num;
    disp_input_config const_layer[1];

    int output_en;
    disp_output_config output_cfg;

    DISP_MODE mode;
    unsigned int present_fence_idx;
    int prev_present_fence_fd;
    void* prev_present_fence_struct;
    EXTD_TRIGGER_MODE tigger_mode;
    DISP_SESSION_USER user;

    disp_ccorr_config ccorr_config;

    int res_idx;
    unsigned int hrt_weight;
    unsigned int hrt_idx;
} disp_frame_cfg;

/* disp_session.h:345-371. 4.9 inserts physicalWidthUm,
 * physicalHeightUm and density after physicalHeight; the 3.18 fields
 * keep their order and meaning. primary_display_get_info()
 * (drivers/misc/mediatek/video/mt6735/videox/primary_display.c:8661)
 * fills displayFormat = DISP_IF_FORMAT_RGB888 (:8739), the panel size
 * from the LCM driver params (:8741-8742), vsyncFPS = lcm_fps (:8760)
 * and, when the LCM driver defines no density, a width-based default
 * table (:8752-8757: >=1080 -> 480, >=720 -> 320, else 240). */
typedef struct disp_session_info_t {
    unsigned int session_id;
    unsigned int maxLayerNum;
    unsigned int isHwVsyncAvailable;
    DISP_IF_TYPE displayType;
    unsigned int displayWidth;
    unsigned int displayHeight;
    unsigned int displayFormat;
    DISP_IF_MODE displayMode;
    unsigned int vsyncFPS;
    unsigned int physicalWidth;
    unsigned int physicalHeight;
    unsigned int physicalWidthUm;  /* length: um, more precise */
    unsigned int physicalHeightUm; /* length: um, more precise */
    unsigned int density;
    unsigned int isConnected;
    unsigned int isHDCPSupported;
    unsigned int isOVLDisabled;
    unsigned int is3DSupport;
    unsigned int const_layer_num;
    unsigned int updateFPS;       /* real_fps * 100 */
    unsigned int is_updateFPS_stable;
} disp_session_info;

/* disp_session.h:373-386 (layout unchanged from 3.18) */
typedef struct disp_buffer_info_t {
    unsigned int session_id;
    unsigned int layer_id;
    unsigned int layer_en;
    int ion_fd;
    unsigned int cache_sync;
    unsigned int index;
    int fence_fd;
    unsigned int interface_index;
    int interface_fence_fd;
} disp_buffer_info;

/* disp_session.h:388-394. Same member order as 3.18; 4.9 types
 * present_fence_fd as int instead of unsigned int (same size and
 * offset). Filled by _ioctl_prepare_present_fence()
 * (mtk_disp_mgr.c:652-677, on top of _present_fence_create() at :610).
 * The 3.18 header used the tag disp_present_fence_info_t for this
 * typedef; the tag is kept. */
typedef struct disp_present_fence_info_t {
    unsigned int session_id;
    int present_fence_fd;
    unsigned int present_fence_index;
} disp_present_fence;

/* "No present fence" sentinel, typed like the field (int on 4.9,
 * disp_session.h:388-394; unsigned int on 3.18) so comparisons against
 * it do not trip -Wsign-compare.  Same value, same offset. */
#define DISP_PRESENT_FENCE_FD_NONE ((int)-1)

/* disp_session.h:396-403 (new name in 4.9; NOT the GET_PRESENT_FENCE
 * payload - that is disp_present_fence above) */
typedef struct {
    unsigned int session_id;
    unsigned int index;
    int fence_fd;
} disp_present_fence_info;

/* disp_session.h:405-409 (unchanged from 3.18) */
typedef enum {
    DISP_OUTPUT_CAP_DIRECT_LINK = 0,
    DISP_OUTPUT_CAP_DECOUPLE,
    DISP_OUTPUT_CAP_SWITCHABLE
} DISP_CAP_OUTPUT_MODE;

/* disp_session.h:411-414 (unchanged from 3.18) */
typedef enum { DISP_OUTPUT_CAP_SINGLE_PASS = 0, DISP_OUTPUT_CAP_MULTI_PASS } DISP_CAP_OUTPUT_PASS;

/* disp_session.h:416-427. DISP_FEATURE_TIME_SHARING is unchanged;
 * 4.9 adds the remaining bits. */
typedef enum {
    DISP_FEATURE_TIME_SHARING = 0x00000001,
    DISP_FEATURE_HRT = 0x00000002,
    DISP_FEATURE_PARTIAL = 0x00000004,
    DISP_FEATURE_FENCE_WAIT = 0x00000008,
    DISP_FEATURE_RSZ = 0x00000010,
    DISP_FEATURE_NO_PARGB = 0x00000020,
    DISP_FEATURE_DISP_SELF_REFRESH = 0x00000040,
    DISP_FEATURE_RPO = 0x00000080,
    DISP_FEATURE_FBDC = 0x00000100,
    DISP_FEATURE_FORCE_DISABLE_AOD = 0x00000200
} DISP_FEATURE;

/* disp_session.h:429-464. Grown against 3.18 (which had only the first
 * six members): lcm_degree, the resizer resolution list, three-session
 * support, color mode and luminance were added. CONFIG_FOR_SOURCE_PQ
 * is not set on this kernel (no entry in
 * arch/arm64/configs/m5c_defconfig), so max_pq_num is absent, as on
 * the 3.18 line. */
typedef struct disp_caps_t {
    int output_mode;
    int output_pass;
    unsigned int max_layer_num;
    unsigned int disp_feature;
    int is_support_frame_cfg_ioctl;
    int is_output_rotated;
    int lcm_degree;
    unsigned int rsz_in_res_list[RSZ_RES_LIST_NUM][3];
    unsigned int rsz_list_length;
    unsigned int rsz_in_max[2];
    int is_support_three_session;
    int lcm_color_mode;
    unsigned int max_luminance;
    unsigned int average_luminance;
    unsigned int min_luminance;
} disp_caps_info;

/* disp_session.h:466-469 (unchanged from 3.18) */
typedef struct disp_session_buf_t {
    unsigned int session_id;
    unsigned int buf_hnd[3];
} disp_session_buf_info;

/* disp_session.h:471-478 (new in 4.9) */
typedef enum {
    LAYERING_OVL_ONLY = 0x00000001,
    MDP_RSZ_LAYER = 0x00000002,
    DISP_RSZ_LAYER = 0x00000004,
    MDP_ROT_LAYER = 0x00000008,
    MDP_HDR_LAYER = 0x00000010,
    NO_FBDC = 0x00000020
} LAYERING_CAPS;

/* disp_session.h:480-492 (new in 4.9) */
typedef struct layer_config_t {
    unsigned int ovl_id;
    DISP_FORMAT src_fmt;
    int dataspace;
    unsigned int dst_offset_x, dst_offset_y;
    unsigned int dst_width, dst_height;
    int ext_sel_layer;
    unsigned int src_offset_x, src_offset_y;
    unsigned int src_width, src_height;
    unsigned int layer_caps;
    unsigned int clip; /* driver internal use */
    uint8_t compress;
} layer_config;

/* disp_session.h:494-505 (new in 4.9; QUERY_VALID_LAYER payload) */
typedef struct disp_layer_info_t {
    layer_config* input_config[2];
    int disp_mode[2];
    int layer_num[2];
    int gles_head[2];
    int gles_tail[2];
    int hrt_num;
    int res_idx;
    unsigned int hrt_weight;
    unsigned int hrt_idx;
} disp_layer_info;

/* disp_session.h:507-511 (new in 4.9) */
typedef enum {
    DISP_SCENARIO_NORMAL,
    DISP_SCENARIO_SELF_REFRESH,
    DISP_SCENARIO_FORCE_DC,
    DISP_SCENARIO_NUM
} DISP_SCENARIO;

/* disp_session.h:513-516 (new in 4.9; SET_SCENARIO payload) */
typedef struct disp_scenario_config_t {
    unsigned int session_id;
    unsigned int scenario;
} disp_scenario_config;

/* disp_session.h:518-523 (new in 4.9) */
typedef enum {
    DISP_UT_ERROR_OVL = 0x00000001,
    DISP_UT_ERROR_WDMA = 0x00000002,
    DISP_UT_ERROR_RDMA = 0x00000004,
    DISP_UT_ERROR_CMDQ_TIMEOUT = 0x00000008
} DISP_UT_ERROR;

/* disp_session.h:525-532 (new in 4.9) */
typedef enum {
    WAIT_FOR_REFRESH,
    REFRESH_FOR_ANTI_LATENCY2,
    REFRESH_FOR_SWITCH_DECOUPLE,
    REFRESH_FOR_SWITCH_DECOUPLE_MIRROR,
    REFRESH_TYPE_NUM
} DISP_SELF_REFRESH_TYPE;

/* disp_session.h:534-537. DISP_IOR and DISP_IO are new in 4.9. */
#define DISP_IOW(num, dtype) _IOW('O', num, dtype)
#define DISP_IOR(num, dtype) _IOR('O', num, dtype)
#define DISP_IOWR(num, dtype) _IOWR('O', num, dtype)
#define DISP_IO(num) _IO('O', num)

/* Ioctl table, disp_session.h:540-580 and :717-732, dispatched by
 * mtk_disp_mgr_ioctl() at mtk_disp_mgr.c:2439 (switch at :2459, default
 * case at :2542-2545). Numbers 201-214 are
 * unchanged from 3.18; 4.9 inserted DISP_IOCTL_GET_VSYNC_FPS at 215,
 * shifting every later number up by one (old 3.18 number in each
 * comment). */
#define DISP_IOCTL_CREATE_SESSION DISP_IOW(201, disp_session_config)
#define DISP_IOCTL_DESTROY_SESSION DISP_IOW(202, disp_session_config)
#define DISP_IOCTL_TRIGGER_SESSION DISP_IOW(203, disp_session_config)
#define DISP_IOCTL_PREPARE_INPUT_BUFFER DISP_IOW(204, disp_buffer_info)
#define DISP_IOCTL_PREPARE_OUTPUT_BUFFER DISP_IOW(205, disp_buffer_info)
#define DISP_IOCTL_SET_INPUT_BUFFER DISP_IOW(206, disp_session_input_config)
#define DISP_IOCTL_SET_OUTPUT_BUFFER DISP_IOW(207, disp_session_output_config)
#define DISP_IOCTL_GET_SESSION_INFO DISP_IOW(208, disp_session_info)
#define DISP_IOCTL_SET_SESSION_MODE DISP_IOW(209, disp_session_config)
#define DISP_IOCTL_GET_SESSION_MODE DISP_IOW(210, disp_session_config)
#define DISP_IOCTL_SET_SESSION_TYPE DISP_IOW(211, disp_session_config)
#define DISP_IOCTL_GET_SESSION_TYPE DISP_IOW(212, disp_session_config)
#define DISP_IOCTL_WAIT_FOR_VSYNC DISP_IOW(213, disp_session_vsync_config)
#define DISP_IOCTL_SET_MAX_LAYER_NUM DISP_IOW(214, disp_session_layer_num_config)
/* new in 4.9 (disp_session.h:570-571) */
#define DISP_IOCTL_GET_VSYNC_FPS DISP_IOW(215, unsigned int)
/* 3.18: 215 */
#define DISP_IOCTL_SET_VSYNC_FPS DISP_IOW(216, unsigned int)
/* 3.18: 216 */
#define DISP_IOCTL_GET_PRESENT_FENCE DISP_IOW(217, disp_present_fence)
/* 3.18: 217 */
#define DISP_IOCTL_GET_IS_DRIVER_SUSPEND DISP_IOW(218, unsigned int)
/* 3.18: 218 */
#define DISP_IOCTL_GET_DISPLAY_CAPS DISP_IOW(219, disp_caps_info)
/* 3.18: 219 */
#define DISP_IOCTL_INSERT_SESSION_BUFFERS DISP_IOW(220, disp_session_buf_info)
/* 3.18: 220 */
#define DISP_IOCTL_FRAME_CONFIG DISP_IOW(221, disp_session_output_config)
/* new in 4.9 (disp_session.h:721-732) */
#define DISP_IOCTL_QUERY_VALID_LAYER DISP_IOW(222, disp_layer_info)
#define DISP_IOCTL_SET_SCENARIO DISP_IOW(223, disp_scenario_config)
#define DISP_IOCTL_WAIT_ALL_JOBS_DONE DISP_IOW(224, unsigned int)
#define DISP_IOCTL_SCREEN_FREEZE DISP_IOW(225, unsigned int)
#define DISP_IOCTL_GET_UT_RESULT DISP_IOW(226, unsigned int)
#define DISP_IOCTL_WAIT_DISP_SELF_REFRESH DISP_IOW(227, unsigned int)

/* A second, independent ioctl family shares /dev/mtk_disp_mgr: the
 * PQ/AAL/color commands with magic 'x' defined in
 * drivers/misc/mediatek/video/mt6735/dispsys/ddp_drv.h:77-140 (e.g.
 * DISP_IOCTL_WRITE_REG _IOW('x',1,...), DISP_IOCTL_AAL_EVENTCTL
 * _IOW('x',15,int) at :110, DISP_IOCTL_GET_LCMINDEX _IOR('x',56,int)
 * at :140). mtk_disp_mgr_ioctl() forwards them to
 * primary_display_user_cmd() (mtk_disp_mgr.c:2538). They are outside
 * the session ABI above and were equally absent from the 3.18 header. */

/* drivers/misc/mediatek/video/mt6735/dispsys/mt6735m/ddp_ovl.h:25
 * (OVL_LAYER_NUM; the mt6735m variant is the one built, see the file
 * header). set_primary_buffer() rejects config_layer_num 0 or above it
 * at mtk_disp_mgr.c:1429; the session array itself is bounded by
 * MAX_OVL_CONFIG 12 (mtk_disp_mgr.c:118, checks at :1188 and :1291).
 * Value unchanged from 3.18 (which cited the mt6735 variant's
 * ddp_ovl.h:12). */
#define HWC_OVL_LAYER_NUM 4

/* drivers/misc/mediatek/video/mt6735/videox/mt6735m/disp_drv_platform.h:
 * PRIMARY_DISPLAY_HW_OVERLAY_LAYER_NUMBER is 4 (:145) and
 * PRIMARY_DISPLAY_SESSION_LAYER_COUNT is 4 (:152-153), so the enum at
 * :161-164 gives OUTPUT timeline 4, PRESENT timeline 5 (and
 * OUTPUT_INTERFACE 6, count 7). The getters live in
 * drivers/misc/mediatek/video/mt6735/videox/mtkfb_fence.c:934-951
 * (disp_sync_get_output_timeline_id / disp_sync_get_present_timeline_id).
 * Values unchanged from 3.18, which cited the mt6735 variant
 * (videox/mt6735/disp_drv_platform.h:127-147); on 4.9 the mt6735m
 * variant is the one compiled. */
#define HWC_DISP_SESSION_OUTPUT_TIMELINE_ID 4
#define HWC_DISP_SESSION_PRESENT_TIMELINE_ID 5

/* ---------------------------------------------------------------------------
 * Vendor "legacy" shim (device-tree patch, NOT the native 4.9 ABI).
 *
 * disp_session.h:583-716 defines 3.18-layout structs and ioctl numbers,
 * and mtk_disp_mgr_ioctl() dispatches them (cases at mtk_disp_mgr.c:2473,
 * :2475, :2481, :2487) to _ioctl_prepare_present_fence_legacy (:679),
 * _ioctl_set_input_buffer_legacy (:1623), _ioctl_get_info_legacy (:1942)
 * and _ioctl_get_display_caps_legacy (:2086). The kernel comments call
 * this "the ABI this device's userspace actually speaks", and the
 * call-site scan of the phone's own stock composer confirms it: both
 * stock blobs (32-bit and 64-bit) send exactly these 3.18-layout words
 * (components/hwc/SPEC.md, mt6735-k4.9 section). Caveats verified
 * against the code:
 *  - the case labels are compiled LP64 (the kernel is arm64), so the
 *    shim is reachable only from 64-bit callers, and only with the LP64
 *    sizes below; a 32-bit caller's legacy word matches no compat label
 *    and gets -ENOTTY (fs/compat_ioctl.c:1600-1617);
 *  - disp_present_fence_legacy orders its outputs (index, fence_fd),
 *    which matches neither the verified 3.18 disp_present_fence
 *    (present_fence_fd, present_fence_index) nor the 4.9 native one -
 *    and the stock 64-bit blob reads the 3.18 order (fd at offset 4,
 *    index at offset 8, proven through its disp_buffer_info reads in
 *    DispDevice::prepareOverlayInput), so the shim hands it a swapped
 *    fence fd and index on every call;
 *  - the header comments misstate the sizes (they call the 3.18 layer
 *    list "1168 bytes"; the verified 3.18 ILP32 size is 1068, the LP64
 *    size this kernel's case label encodes is 1168).
 * The names are kept here so a component can reach every interface this
 * kernel serves; which view a caller must use depends on its bitness -
 * see the block at the top of this file.
 * --------------------------------------------------------------------------- */

/* disp_session.h:605-623 (18 words, no pointers: same size in both
 * models) */
typedef struct disp_session_info_legacy_t {
    unsigned int session_id;
    unsigned int maxLayerNum;
    unsigned int isHwVsyncAvailable;
    unsigned int displayType;
    unsigned int displayWidth;
    unsigned int displayHeight;
    unsigned int displayFormat;
    unsigned int displayMode;
    unsigned int vsyncFPS;
    unsigned int physicalWidth;
    unsigned int physicalHeight;
    unsigned int isConnected;
    unsigned int isHDCPSupported;
    unsigned int isOVLDisabled;
    unsigned int is3DSupport;
    unsigned int const_layer_num;
    unsigned int updateFPS;
    unsigned int is_updateFPS_stable;
} disp_session_info_legacy;

#define DISP_IOCTL_GET_SESSION_INFO_LEGACY DISP_IOW(208, disp_session_info_legacy)

/* disp_session.h:629-636 (6 words) */
typedef struct disp_caps_info_legacy_t {
    unsigned int output_mode;
    unsigned int output_pass;
    unsigned int max_layer_num;
    unsigned int disp_feature;
    int is_support_frame_cfg_ioctl;
    int is_output_rotated;
} disp_caps_info_legacy;

#define DISP_IOCTL_GET_DISPLAY_CAPS_LEGACY DISP_IOW(218, disp_caps_info_legacy)

/* disp_session.h:657-690: the 3.18 disp_input_config field order
 * verbatim (all 3.18 field names, 3.18 types) */
typedef struct disp_input_config_legacy_t {
    unsigned int layer_id;
    unsigned int layer_enable;
    DISP_BUFFER_SOURCE buffer_source;
    void* src_base_addr;
    void* src_phy_addr;
    unsigned int src_direct_link;
    DISP_FORMAT src_fmt;
    unsigned int src_use_color_key;
    unsigned int src_color_key;
    unsigned int src_pitch;
    unsigned int src_offset_x, src_offset_y;
    unsigned int src_width, src_height;
    unsigned int tgt_offset_x, tgt_offset_y;
    unsigned int tgt_width, tgt_height;
    DISP_ORIENTATION layer_rotation;
    DISP_LAYER_TYPE layer_type;
    DISP_ORIENTATION video_rotation;
    unsigned int isTdshp;
    unsigned int next_buff_idx;
    int identity;
    int connected_type;
    DISP_BUFFER_TYPE security;
    unsigned int alpha_enable;
    unsigned int alpha;
    unsigned int sur_aen;
    DISP_ALPHA_TYPE src_alpha;
    DISP_ALPHA_TYPE dst_alpha;
    unsigned int frm_sequence;
    DISP_YUV_RANGE_ENUM yuv_range;
} disp_input_config_legacy;

/* disp_session.h:692-697 (8 records, 3.18 array size) */
typedef struct disp_session_input_config_legacy_t {
    DISP_SESSION_USER setter;
    unsigned int session_id;
    unsigned int config_layer_num;
    disp_input_config_legacy config[8];
} disp_session_input_config_legacy;

#define DISP_IOCTL_SET_INPUT_BUFFER_LEGACY DISP_IOW(206, disp_session_input_config_legacy)

/* disp_session.h:709-713. Member order (index, fence_fd) differs from
 * the verified 3.18 disp_present_fence (present_fence_fd,
 * present_fence_index) - see the caveat block above. */
typedef struct disp_present_fence_legacy_t {
    unsigned int session_id;
    unsigned int index;
    int fence_fd;
} disp_present_fence_legacy;

#define DISP_IOCTL_GET_PRESENT_FENCE_LEGACY DISP_IOW(216, disp_present_fence_legacy)

/* ---------------------------------------------------------------------------
 * Size asserts. The ioctl words encode these sizes through _IOW, and
 * this kernel serves both LP64 (arm64, native disp_ioctl) and ILP32
 * (arm32, compat path) callers, so both models are asserted. Sizes were
 * computed from the cited struct definitions with the platform C layout
 * rules (LP64: 8-byte pointers; ILP32: 4-byte pointers, 8-byte-aligned
 * uint64_t) and cross-checked by reproducing every static assert of the
 * verified k3.18 header under the ILP32 model.
 *
 * Note for ILP32 callers: the kernel's compat case labels
 * (compat_mtk_disp_mgr.h) are built from compat structs that are out of
 * sync with these native layouts (compat session_input_config 1212 vs
 * native-ILP32 1428, compat session_info 80 vs 84, compat caps_info 92 vs
 * 156, compat layer_info 44 vs 56). A 32-bit caller is served only what
 * mtk_disp_mgr_compat_ioctl's switch matches - the vfs does not fall
 * back to the native handler (fs/compat_ioctl.c:1600-1617 returns
 * -ENOTTY for an unmatched word). So of the commands above, a 32-bit
 * caller using the native ILP32 sizes is unserved on SET_INPUT_BUFFER
 * (206), GET_SESSION_INFO (208), GET_DISPLAY_CAPS (219) and
 * QUERY_VALID_LAYER (222); every other command's compat label equals
 * its native-ILP32 word and is served by the compat handler.
 * --------------------------------------------------------------------------- */

#if defined(__LP64__) && __LP64__
/* LP64 (arm64 userspace -> native mtk_disp_mgr_ioctl path) */
_Static_assert(sizeof(disp_session_config) == 36, "disp_session_config");
_Static_assert(sizeof(disp_session_vsync_config) == 24, "disp_session_vsync_config");
_Static_assert(sizeof(disp_input_config) == 136, "disp_input_config");
_Static_assert(sizeof(disp_output_config) == 80, "disp_output_config");
_Static_assert(sizeof(disp_ccorr_config) == 72, "disp_ccorr_config");
_Static_assert(sizeof(disp_session_input_config) == 1720, "disp_session_input_config");
_Static_assert(sizeof(disp_session_output_config) == 88, "disp_session_output_config");
_Static_assert(sizeof(disp_session_layer_num_config) == 8, "disp_session_layer_num_config");
_Static_assert(sizeof(disp_session_info) == 84, "disp_session_info");
_Static_assert(sizeof(disp_buffer_info) == 36, "disp_buffer_info");
_Static_assert(sizeof(disp_present_fence) == 12, "disp_present_fence");
_Static_assert(sizeof(disp_caps_info) == 156, "disp_caps_info");
_Static_assert(sizeof(disp_session_buf_info) == 16, "disp_session_buf_info");
_Static_assert(sizeof(disp_session_info_legacy) == 72, "disp_session_info_legacy");
_Static_assert(sizeof(disp_caps_info_legacy) == 24, "disp_caps_info_legacy");
_Static_assert(sizeof(disp_input_config_legacy) == 144, "disp_input_config_legacy");
_Static_assert(sizeof(disp_session_input_config_legacy) == 1168, "disp_session_input_config_legacy");
_Static_assert(sizeof(disp_present_fence_legacy) == 12, "disp_present_fence_legacy");
#else
/* ILP32 (arm32 userspace -> sizes a 32-bit caller encodes; see the
 * compat caveat above) */
_Static_assert(sizeof(disp_session_config) == 36, "disp_session_config");
_Static_assert(sizeof(disp_session_vsync_config) == 24, "disp_session_vsync_config");
_Static_assert(sizeof(disp_input_config) == 112, "disp_input_config");
_Static_assert(sizeof(disp_output_config) == 60, "disp_output_config");
_Static_assert(sizeof(disp_ccorr_config) == 72, "disp_ccorr_config");
_Static_assert(sizeof(disp_session_input_config) == 1428, "disp_session_input_config");
_Static_assert(sizeof(disp_session_output_config) == 64, "disp_session_output_config");
_Static_assert(sizeof(disp_session_layer_num_config) == 8, "disp_session_layer_num_config");
_Static_assert(sizeof(disp_session_info) == 84, "disp_session_info");
_Static_assert(sizeof(disp_buffer_info) == 36, "disp_buffer_info");
_Static_assert(sizeof(disp_present_fence) == 12, "disp_present_fence");
_Static_assert(sizeof(disp_caps_info) == 156, "disp_caps_info");
_Static_assert(sizeof(disp_session_buf_info) == 16, "disp_session_buf_info");
_Static_assert(sizeof(disp_session_info_legacy) == 72, "disp_session_info_legacy");
_Static_assert(sizeof(disp_caps_info_legacy) == 24, "disp_caps_info_legacy");
_Static_assert(sizeof(disp_input_config_legacy) == 132, "disp_input_config_legacy");
_Static_assert(sizeof(disp_session_input_config_legacy) == 1068, "disp_session_input_config_legacy");
_Static_assert(sizeof(disp_present_fence_legacy) == 12, "disp_present_fence_legacy");
#endif
