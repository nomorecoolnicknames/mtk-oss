// SPDX-License-Identifier: Apache-2.0
/*
 * Defaults and fixed kernel answers shared by the MT6735/MT6737 display
 * stack on the 4.9 kernel. A phone can override the runtime keys below in
 * /vendor/etc/mtkoss/hwc.conf; the keys are documented in
 * components/hwc/CONFIG.md. Fixed kernel answers come from the session
 * path named in each comment.
 *
 * Kernel line: Linux 4.9 (m5c_defconfig). Driver files cited:
 * drivers/misc/mediatek/video/mt6735/videox/primary_display.c,
 * mtkfb.c, disp_lcm.c, drivers/misc/mediatek/lcm/ (panel drivers),
 * drivers/misc/mediatek/chip/ (hw code).
 */
#pragma once

#include "hwc_disp.h"

/* primary_display.c:8739 reports DISP_IF_FORMAT_RGB888 in
 * primary_display_get_info() (:8661) regardless of the panel's own bus
 * format. Unchanged from 3.18. */
#define HWC_SESSION_DISPLAY_FORMAT DISP_IF_FORMAT_RGB888

/* primary_display.c:8707-8728: every LCM type (DBI, DPI, DSI in both
 * command and video mode) reports isHwVsyncAvailable = 1.
 * Unchanged from 3.18. */
#define HWC_SESSION_HW_VSYNC 1

/* Defaults for /vendor/etc/mtkoss/hwc.conf (components/hwc/CONFIG.md).
 *
 * Panel geometry: the display stack reports the LCM driver's params
 * (primary_display.c:8741-8742 via primary_display_get_width/height()
 * at :8589/:8603), not CONFIG_LCM_WIDTH/CONFIG_LCM_HEIGHT. Both panel
 * drivers selected by CONFIG_CUSTOM_KERNEL_LCM
 * (arch/arm64/configs/m5c_defconfig:1367) are 720x1280:
 *   - drivers/misc/mediatek/lcm/ili9881c_dsi_vdo_dj_hd720/
 *     ili9881c_dsi_vdo_dj_hd720.c:33-34 (FRAME_WIDTH/FRAME_HEIGHT) and
 *     :361-362 (params->width/height);
 *   - drivers/misc/mediatek/lcm/jd9365_dsi_vdo_holitech_hd720/
 *     jd9365_dsi_vdo_holitech_hd720.c:412-414.
 * WARNING: m5c_defconfig:1374-1375 sets CONFIG_LCM_WIDTH="1080" and
 * CONFIG_LCM_HEIGHT="1920", but those strings feed only the SMI DVFS
 * table (drivers/misc/mediatek/smi/mmdvfs_mgr_util.c:29-33) and the
 * touchscreen driver (drivers/input/touchscreen/mediatek/mtk_tpd.c:543,
 * :592-593) - never the display driver. The panel the composer sees is
 * 720x1280, so the 3.18-era practice of reading the panel size from
 * CONFIG_LCM_WIDTH/HEIGHT does not hold on this kernel line.
 * (3.18 defaults were 240x320, the k3.18 reference board's panel.) */
#define HWC_DEFAULT_PANEL_WIDTH 720
#define HWC_DEFAULT_PANEL_HEIGHT 1280

/* mtkfb.c:200 initialises lcd_fps = 6000 (centihertz); the DT
 * "atag,videolfb-fps" property can override it (mtkfb.c:1853-1858) and
 * the value is passed to primary_display_init() at mtkfb.c:2364 and
 * reported as vsyncFPS at primary_display.c:8760. Unchanged from 3.18
 * (which cited mtkfb.c:2497-2499). */
#define HWC_DEFAULT_PANEL_FPS 6000 /* hundredths of a hertz */

/* Physical panel size in mm. The kernel answers this at runtime through
 * disp_session_info.physicalWidth/physicalHeight (filled from the LCM
 * params at primary_display.c:8744-8745). The two candidate panels
 * disagree: ili9881c_dsi_vdo_dj_hd720 reports 62 x 110 mm
 * (ili9881c_dsi_vdo_dj_hd720.c:380-381) while
 * jd9365_dsi_vdo_holitech_hd720 leaves physical_width/height unset
 * (0). Which panel probes is decided at boot by the LK-passed lcm name
 * (disp_lcm.c:894-985, name match at :969-970; list order at
 * drivers/misc/mediatek/lcm/mt65xx_lcm_list.c:31-37), so no single
 * value can be verified from the kernel source alone; 0 keeps the
 * k3.18 "unspecified" semantics. Would be settled by reading
 * GET_SESSION_INFO on the device. */
#define HWC_DEFAULT_PANEL_MM_WIDTH 0
#define HWC_DEFAULT_PANEL_MM_HEIGHT 0

/* DISP_IF_TYPE_DSI0 (2, hwc_disp.h): both candidate panels declare
 * LCM_TYPE_DSI (drivers/misc/mediatek/lcm/inc/lcm_drv.h:30-32;
 * ili9881c_dsi_vdo_dj_hd720.c:359; jd9365_dsi_vdo_holitech_hd720.c:408
 * sets the literal 2), and primary_display_get_info() maps
 * LCM_TYPE_DSI to DISP_IF_TYPE_DSI0 (primary_display.c:8719-8720).
 * Unchanged from 3.18. */
#define HWC_DEFAULT_PANEL_IF_TYPE 2

/* DISP_IF_MODE_VIDEO (0, hwc_disp.h): both candidate panels are DSI
 * video mode - ili9881c_dsi_vdo_dj_hd720.c:384-387 selects
 * SYNC_PULSE_VDO_MODE and jd9365_dsi_vdo_holitech_hd720.c:416 sets
 * dsi.mode = 1 (SYNC_PULSE_VDO_MODE, lcm_drv.h:186-189) - and
 * primary_display_get_info() maps non-CMD_MODE DSI to
 * DISP_IF_MODE_VIDEO (primary_display.c:8721-8727). Unchanged from
 * 3.18. */
#define HWC_DEFAULT_PANEL_IF_MODE 0

/* New in 4.9: disp_session_info gained a density field
 * (drivers/misc/mediatek/video/include/disp_session.h:345-371). When
 * the LCM driver defines no density, primary_display_get_info() falls
 * back to a width-based table (primary_display.c:8752-8757):
 * width >= 1080 -> 480, >= 720 -> 320, else 240. For the 720-wide
 * panels above that is 320. There is no k3.18 equivalent. */
#define HWC_DEFAULT_PANEL_DENSITY 320

/* unknown on k4.9: the chip hw code is not a compile-time constant on
 * this kernel line - drivers/misc/mediatek/chip/mt6735/mt_chip.c:80-84
 * reads the APHW_CODE register of the "mediatek,chipid" DT node and
 * falls back to C_UNKNOWN_CHIP_ID (0x0000FFFF,
 * drivers/misc/mediatek/chip/mtk_chip_common.h:21) when the node is
 * absent; the node's value is hardware/DT-determined. The k3.18 value
 * "6735" is kept below for source compatibility only. Would be settled
 * by reading /proc/chip/hw_code on the device (node created at
 * drivers/misc/mediatek/chip/mtk_chip_common.c:75,:140,:150). */
#define HWC_DEFAULT_CHIP_HW_CODE "6735" /* 3.18 value; unverified on k4.9 */

/* Tuning defaults, not kernel ABI. 300 ms is the bound on an
 * acquire-fence wait (components/hwc/CONFIG.md); 6000 centihertz
 * (60 Hz) is mtkfb's own lcd_fps default when the driver reports none
 * (mtkfb.c:200; 3.18 cited mtkfb.c:2497-2499). */
#define HWC_DEFAULT_ACQUIRE_TIMEOUT_MS 300
#define HWC_DEFAULT_VSYNC_FPS 6000

/* Private gralloc handle layout of the MTK6735 family. These offsets
 * describe the USERSPACE gralloc HAL's native_handle_t, not a kernel
 * interface: they come from components/graphics/SPEC.md section 2.1
 * (reverse-engineered from the stock gralloc module) and cannot be
 * verified against kernel source. They are carried over unchanged from
 * the k3.18 header; a change would be settled by the graphics
 * component's own survey, not by this kernel tree. */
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
