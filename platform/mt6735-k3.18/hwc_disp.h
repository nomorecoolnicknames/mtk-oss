// SPDX-License-Identifier: Apache-2.0
/*
 * /dev/mtk_disp_mgr user-space ABI for the MTK 3.18 display driver.
 * Transcribed from drivers/misc/mediatek/video/include/disp_session.h and
 * drivers/misc/mediatek/video/mt6735/videox/mtk_disp_mgr.c.
 */
#pragma once

#include <stdint.h>
#include <sys/ioctl.h>

/* disp_session.h:4, mtk_disp_mgr.c:2260-2263 (class/device named mtk_disp_mgr) */
#define DISP_SESSION_DEVICE "mtk_disp_mgr"
#define HWC_DISP_DEVICE "/dev/" DISP_SESSION_DEVICE

/* disp_session.h:7-8 */
#define DISP_NO_ION_FD ((int)(~0U >> 1))
#define DISP_NO_USE_LAEYR_ID ((int)(~0U >> 1))

/* disp_session.h:10-14 */
#define MAKE_DISP_FORMAT_ID(id, bpp) (((id) << 8) | (bpp))
#define DISP_SESSION_MODE(id) (((id) >> 24) & 0xff)
#define DISP_SESSION_TYPE(id) (((id) >> 16) & 0xff)
#define DISP_SESSION_DEV(id) ((id)&0xff)
#define MAKE_DISP_SESSION(type, dev) (unsigned int)((type) << 16 | (dev))

/* disp_session.h:22-32 */
typedef enum {
    DISP_IF_TYPE_DBI = 0,
    DISP_IF_TYPE_DPI,
    DISP_IF_TYPE_DSI0,
    DISP_IF_TYPE_DSI1,
    DISP_IF_TYPE_DSIDUAL,
    DISP_IF_HDMI = 7,
    DISP_IF_HDMI_SMARTBOOK,
    DISP_IF_MHL,
    DISP_IF_EPD
} DISP_IF_TYPE;

/* disp_session.h:34-38 */
typedef enum {
    DISP_IF_FORMAT_RGB565 = 0,
    DISP_IF_FORMAT_RGB666,
    DISP_IF_FORMAT_RGB888
} DISP_IF_FORMAT;

/* disp_session.h:40-43 */
typedef enum { DISP_IF_MODE_VIDEO = 0, DISP_IF_MODE_COMMAND } DISP_IF_MODE;

/* disp_session.h:46-51 */
typedef enum {
    DISP_ORIENTATION_0 = 0,
    DISP_ORIENTATION_90 = 1,
    DISP_ORIENTATION_180 = 2,
    DISP_ORIENTATION_270 = 3
} DISP_ORIENTATION;

/* disp_session.h:53-72 */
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
    DISP_FORMAT_BPP_MASK = 0xFF
} DISP_FORMAT;

/* disp_session.h:74-84 */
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

/* disp_session.h:86-94 */
typedef enum {
    DISP_NORMAL_BUFFER = 0,
    DISP_PROTECT_BUFFER = 1,
    DISP_SECURE_BUFFER = 2,
    DISP_SECURE_BUFFER_SHIFT = 0x10002
} DISP_BUFFER_TYPE;

/* disp_session.h:96-103 */
typedef enum { DISP_BUFFER_ION = 0, DISP_BUFFER_ALPHA = 1, DISP_BUFFER_MVA = 2 } DISP_BUFFER_SOURCE;

/* disp_session.h:105-110 */
typedef enum {
    DISP_ALPHA_ONE = 0,
    DISP_ALPHA_SRC = 1,
    DISP_ALPHA_SRC_INVERT = 2,
    DISP_ALPHA_INVALID = 3
} DISP_ALPHA_TYPE;

/* disp_session.h:112-116 */
typedef enum {
    DISP_SESSION_PRIMARY = 1,
    DISP_SESSION_EXTERNAL = 2,
    DISP_SESSION_MEMORY = 3
} DISP_SESSION_TYPE_T;

/* disp_session.h:118-122 */
typedef enum {
    DISP_YUV_BT601_FULL = 0,
    DISP_YUV_BT601 = 1,
    DISP_YUV_BT709 = 2
} DISP_YUV_RANGE_ENUM;

/* disp_session.h:124-137 */
typedef enum {
    DISP_INVALID_SESSION_MODE = 0,
    DISP_SESSION_DIRECT_LINK_MODE = 1,
    DISP_SESSION_DECOUPLE_MODE = 2,
    DISP_SESSION_DIRECT_LINK_MIRROR_MODE = 3,
    DISP_SESSION_DECOUPLE_MIRROR_MODE = 4,
    DISP_SESSION_RDMA_MODE,
    DISP_SESSION_MODE_NUM
} DISP_MODE;

/* disp_session.h:139-146 */
typedef enum {
    SESSION_USER_INVALID = -1,
    SESSION_USER_HWC = 0,
    SESSION_USER_GUIEXT = 1,
    SESSION_USER_AEE = 2,
    SESSION_USER_PANDISP = 3,
    SESSION_USER_CNT
} DISP_SESSION_USER;

/* disp_session.h:148-152 */
typedef enum {
    DISP_OUTPUT_UNKNOWN = 0,
    DISP_OUTPUT_MEMORY = 1,
    DISP_OUTPUT_DECOUPLE = 2
} DISP_DC_TYPE;

/* disp_session.h:154-160 */
typedef enum {
    TRIGGER_NORMAL = 0,
    TRIGGER_SUSPEND = 1,
    TRIGGER_RESUME = 2,
    TRIGGER_MODE_MAX_NUM
} EXTD_TRIGGER_MODE;

/* disp_session.h:162-172 */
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

/* disp_session.h:174-179 */
typedef struct {
    unsigned int session_id;
    unsigned int vsync_cnt;
    unsigned long long vsync_ts;
    int lcm_fps;
} disp_session_vsync_config;

/* disp_session.h:181-214 */
typedef struct disp_input_config_t {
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
} disp_input_config;

/* disp_session.h:216-230 */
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
    unsigned int frm_sequence;
} disp_output_config;

/* disp_session.h:232-237 */
typedef struct disp_session_input_config_t {
    DISP_SESSION_USER setter;
    unsigned int session_id;
    unsigned int config_layer_num;
    disp_input_config config[8];
} disp_session_input_config;

/* disp_session.h:239-242 */
typedef struct disp_session_output_config_t {
    unsigned int session_id;
    disp_output_config config;
} disp_session_output_config;

/* disp_session.h:244-247 */
typedef struct disp_session_layer_num_config_t {
    unsigned int session_id;
    unsigned int max_layer_num;
} disp_session_layer_num_config;

/* disp_session.h:273-294 */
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
    unsigned int isConnected;
    unsigned int isHDCPSupported;
    unsigned int isOVLDisabled;
    unsigned int is3DSupport;
    unsigned int const_layer_num;
    unsigned int updateFPS;
    unsigned int is_updateFPS_stable;
} disp_session_info;

/* disp_session.h:296-309 */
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

/* disp_session.h:311-317 */
typedef struct disp_present_fence_info_t {
    unsigned int session_id;
    unsigned int present_fence_fd;
    unsigned int present_fence_index;
} disp_present_fence;

/* "No present fence" sentinel, typed like the field (unsigned int here,
 * disp_session.h:311-317) so comparisons against it do not trip
 * -Wsign-compare.  The 4.9 header types the field int and its sentinel
 * accordingly; same value, same offset. */
#define DISP_PRESENT_FENCE_FD_NONE ((unsigned int)-1)

/* disp_session.h:328-332 */
typedef enum {
    DISP_OUTPUT_CAP_DIRECT_LINK = 0,
    DISP_OUTPUT_CAP_DECOUPLE,
    DISP_OUTPUT_CAP_SWITCHABLE
} DISP_CAP_OUTPUT_MODE;

/* disp_session.h:334-337 */
typedef enum { DISP_OUTPUT_CAP_SINGLE_PASS = 0, DISP_OUTPUT_CAP_MULTI_PASS } DISP_CAP_OUTPUT_PASS;

/* disp_session.h:339-341 */
typedef enum { DISP_FEATURE_TIME_SHARING = 0x00000001 } DISP_FEATURE;

/* disp_session.h:343-353 (CONFIG_FOR_SOURCE_PQ is not set on this kernel) */
typedef struct disp_caps_t {
    int output_mode;
    int output_pass;
    unsigned int max_layer_num;
    unsigned int disp_feature;
    int is_support_frame_cfg_ioctl;
    int is_output_rotated;
} disp_caps_info;

/* disp_session.h:355-358 */
typedef struct disp_session_buf_t {
    unsigned int session_id;
    unsigned int buf_hnd[3];
} disp_session_buf_info;

/* disp_session.h:361-390 */
#define DISP_IOW(num, dtype) _IOW('O', num, dtype)
#define DISP_IOWR(num, dtype) _IOWR('O', num, dtype)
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
#define DISP_IOCTL_SET_VSYNC_FPS DISP_IOW(215, unsigned int)
#define DISP_IOCTL_GET_PRESENT_FENCE DISP_IOW(216, disp_present_fence)
#define DISP_IOCTL_GET_IS_DRIVER_SUSPEND DISP_IOW(217, unsigned int)
#define DISP_IOCTL_GET_DISPLAY_CAPS DISP_IOW(218, disp_caps_info)
#define DISP_IOCTL_INSERT_SESSION_BUFFERS DISP_IOW(219, disp_session_buf_info)
#define DISP_IOCTL_FRAME_CONFIG DISP_IOW(220, disp_session_output_config)

/* drivers/misc/mediatek/video/mt6735/dispsys/mt6735/ddp_ovl.h:12
 * (OVL_LAYER_NUM); set_primary_buffer rejects
 * config_layer_num 0 or above it at mtk_disp_mgr.c:1362-1366. */
#define HWC_OVL_LAYER_NUM 4

/* drivers/misc/mediatek/video/mt6735/videox/mt6735/disp_drv_platform.h:
 * 127-147: PRIMARY_DISPLAY_SESSION_LAYER_COUNT
 * is 4 and the output/present timelines follow the four layer timelines. */
#define HWC_DISP_SESSION_OUTPUT_TIMELINE_ID 4
#define HWC_DISP_SESSION_PRESENT_TIMELINE_ID 5

/* 32-bit ARM sizes; the ioctl command words encode them through _IOW. */
_Static_assert(sizeof(disp_session_config) == 36, "disp_session_config");
_Static_assert(sizeof(disp_session_vsync_config) == 24, "disp_session_vsync_config");
_Static_assert(sizeof(disp_input_config) == 132, "disp_input_config");
_Static_assert(sizeof(disp_output_config) == 52, "disp_output_config");
_Static_assert(sizeof(disp_session_input_config) == 1068, "disp_session_input_config");
_Static_assert(sizeof(disp_session_output_config) == 56, "disp_session_output_config");
_Static_assert(sizeof(disp_session_layer_num_config) == 8, "disp_session_layer_num_config");
_Static_assert(sizeof(disp_session_info) == 72, "disp_session_info");
_Static_assert(sizeof(disp_buffer_info) == 36, "disp_buffer_info");
_Static_assert(sizeof(disp_present_fence) == 12, "disp_present_fence");
_Static_assert(sizeof(disp_caps_info) == 24, "disp_caps_info");
_Static_assert(sizeof(disp_session_buf_info) == 16, "disp_session_buf_info");
