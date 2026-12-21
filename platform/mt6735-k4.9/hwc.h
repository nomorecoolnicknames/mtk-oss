// SPDX-License-Identifier: Apache-2.0
/*
 * Kernel ABI for the MTK MT6735/MT6737 display stack on the 4.9 kernel.
 * The display session, sync and framebuffer interfaces live in separate
 * headers; every value cites the kernel source it comes from.
 *
 * Kernel line: Linux 4.9 (m5c_defconfig, CONFIG_MACH_MT6735M=y, so the
 * mt6735m variant of the display driver is built:
 * drivers/misc/mediatek/video/mt6735/videox/Makefile:59-62).
 * Driver files cited throughout: drivers/misc/mediatek/video/include/
 * disp_session.h, drivers/misc/mediatek/video/mt6735/videox/
 * mtk_disp_mgr.c, primary_display.c, mtkfb.c, mtkfb_fence.c,
 * drivers/misc/mediatek/video/mt6735/videox/mt6735m/disp_drv_platform.h,
 * drivers/misc/mediatek/video/mt6735/dispsys/mt6735m/ddp_ovl.h,
 * drivers/dma-buf/sync_file.c, drivers/dma-buf/sw_sync.c,
 * include/uapi/linux/sync_file.h, include/uapi/linux/fb.h,
 * drivers/video/fbdev/core/fbmem.c.
 */
#pragma once

#include "hwc_chip.h"
#include "hwc_disp.h"
#include "hwc_defaults.h"
#include "hwc_fb.h"
#include "hwc_misc.h"
#include "hwc_sync.h"
