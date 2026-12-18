// SPDX-License-Identifier: Apache-2.0
/*
 * Defaults and fixed kernel answers shared by the MT6735/MT6737 display
 * stack on the 3.18 kernel. A phone can override the runtime keys below in
 * /vendor/etc/mtkoss/hwc.conf; the keys are documented in
 * components/hwc/CONFIG.md. Fixed kernel answers come from the session path
 * named in each comment.
 */
#pragma once

#include "hwc_disp.h"

/* drivers/misc/mediatek/video/mt6735/videox/primary_display.c:7463 reports
 * DISP_IF_FORMAT_RGB888 regardless of the panel's own bus format. */
#define HWC_SESSION_DISPLAY_FORMAT DISP_IF_FORMAT_RGB888

/* primary_display.c:7445-7457: the DSI path reports hardware vsync. */
#define HWC_SESSION_HW_VSYNC 1

/* Defaults for /vendor/etc/mtkoss/hwc.conf (components/hwc/CONFIG.md).
 * Panel defaults describe the reference board (primary_display.c:7465-7466,
 * :7472; mtkfb.c:2497-2499 passes lcm_fps = 6000 centihertz). */
#define HWC_DEFAULT_PANEL_WIDTH 240
#define HWC_DEFAULT_PANEL_HEIGHT 320
#define HWC_DEFAULT_PANEL_FPS 6000 /* hundredths of a hertz */
#define HWC_DEFAULT_PANEL_MM_WIDTH 0
#define HWC_DEFAULT_PANEL_MM_HEIGHT 0
/* DISP_IF_TYPE_DSI0 and DISP_IF_MODE_VIDEO in hwc_disp.h. */
#define HWC_DEFAULT_PANEL_IF_TYPE 2
#define HWC_DEFAULT_PANEL_IF_MODE 0
#define HWC_DEFAULT_CHIP_HW_CODE "6735"

/* Tuning defaults. 300 ms is the bound on an acquire-fence wait; 6000
 * centihertz (60 Hz) is mtkfb's own lcd_fps default when the driver reports
 * none (mtkfb.c:2497-2499). */
#define HWC_DEFAULT_ACQUIRE_TIMEOUT_MS 300
#define HWC_DEFAULT_VSYNC_FPS 6000

/* Private gralloc handle layout of the MTK6735 family (components/graphics/
 * SPEC.md section 2.1; a native_handle_t is twelve bytes before data[]). */
#define HWC_DEFAULT_GRALLOC_FD_OFFSET 12
#define HWC_DEFAULT_GRALLOC_ION_HANDLE_OFFSET 16
#define HWC_DEFAULT_GRALLOC_MAGIC_OFFSET 20
#define HWC_DEFAULT_GRALLOC_FORMAT_OFFSET 24
#define HWC_DEFAULT_GRALLOC_BYTE_STRIDE_OFFSET 40
#define HWC_DEFAULT_GRALLOC_HEAP_FLAGS_OFFSET 44
#define HWC_DEFAULT_GRALLOC_USAGE_OFFSET 48
#define HWC_DEFAULT_GRALLOC_SIZE_OFFSET 52
#define HWC_DEFAULT_GRALLOC_WIDTH_OFFSET 56
#define HWC_DEFAULT_GRALLOC_HEIGHT_OFFSET 60
#define HWC_DEFAULT_GRALLOC_STRIDE_OFFSET 72
#define HWC_DEFAULT_GRALLOC_VSTRIDE_OFFSET 120
#define HWC_DEFAULT_GRALLOC_SECURE_HANDLE_OFFSET 128
#define HWC_DEFAULT_GRALLOC_MAGIC_VALUE 0x03141592
#define HWC_DEFAULT_GRALLOC_HANDLE_VERSION 12
#define HWC_DEFAULT_GRALLOC_HANDLE_NUM_INTS 34
