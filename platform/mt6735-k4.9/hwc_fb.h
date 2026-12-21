// SPDX-License-Identifier: Apache-2.0
/*
 * Framebuffer ioctl ABI used by the display composer's power path.
 * Values from include/uapi/linux/fb.h and drivers/video/fbdev/core/fbmem.c
 * of the 4.9 kernel; the numbers are unchanged from the 3.18 line.
 *
 * The MTK fb driver behind fb0 is drivers/misc/mediatek/video/mt6735/
 * videox/mtkfb.c: mtkfb_blank() (mtkfb.c:1579-1594) maps FB_BLANK_UNBLANK
 * and FB_BLANK_NORMAL to mtkfb_blank_resume() and FB_BLANK_POWERDOWN to
 * mtkfb_blank_suspend(); VSYNC/HSYNC_SUSPEND are no-ops. mtkfb also serves
 * a private MTKFB_* ioctl family on the same node (magic 'O', numbers
 * 0-28 and 101-104, drivers/misc/mediatek/video/include/mtkfb.h:34-87,
 * dispatched by mtkfb_ioctl at mtkfb.c:830 with a 32-bit compat path
 * mtkfb_compat_ioctl at mtkfb.c:1304 and compat structs in
 * drivers/misc/mediatek/video/mt6735/videox/compat_mtkfb.h); that family
 * is outside this header's scope, which the 3.18 original also kept to
 * the standard fb ioctls.
 */
#pragma once

#include <stdint.h>

/* include/uapi/linux/fb.h:13-15, 28 */
#define FBIOGET_VSCREENINFO 0x4600
#define FBIOPUT_VSCREENINFO 0x4601
#define FBIOGET_FSCREENINFO 0x4602
#define FBIOBLANK 0x4611

/* include/uapi/linux/fb.h:295-298 (VESA levels) and :301-316 */
#define FB_BLANK_UNBLANK 0
#define FB_BLANK_NORMAL 1
#define FB_BLANK_VSYNC_SUSPEND 2
#define FB_BLANK_HSYNC_SUSPEND 3
#define FB_BLANK_POWERDOWN 4

/* drivers/video/fbdev/core/fbmem.c:1650-1651 creates fb%d under the class
 * created as "graphics" at fbmem.c:1901, giving /dev/graphics/fb0.
 * (3.18 cited fbmem.c:1645-1646 and :1887 for the same nodes.) */
#define HWC_FB_DEVICE "/dev/graphics/fb0"

/* include/uapi/linux/fb.h:187-192 */
struct hwc_fb_bitfield {
    uint32_t offset;
    uint32_t length;
    uint32_t msb_right;
};

/* include/uapi/linux/fb.h:156-175 */
struct hwc_fb_fix_screeninfo {
    char id[16];
    unsigned long smem_start;
    uint32_t smem_len;
    uint32_t type;
    uint32_t type_aux;
    uint32_t visual;
    uint16_t xpanstep;
    uint16_t ypanstep;
    uint16_t ywrapstep;
    uint32_t line_length;
    unsigned long mmio_start;
    uint32_t mmio_len;
    uint32_t accel;
    uint16_t capabilities;
    uint16_t reserved[2];
};

/* include/uapi/linux/fb.h:240-278 */
struct hwc_fb_var_screeninfo {
    uint32_t xres;
    uint32_t yres;
    uint32_t xres_virtual;
    uint32_t yres_virtual;
    uint32_t xoffset;
    uint32_t yoffset;
    uint32_t bits_per_pixel;
    uint32_t grayscale;
    struct hwc_fb_bitfield red;
    struct hwc_fb_bitfield green;
    struct hwc_fb_bitfield blue;
    struct hwc_fb_bitfield transp;
    uint32_t nonstd;
    uint32_t activate;
    uint32_t height;
    uint32_t width;
    uint32_t accel_flags;
    uint32_t pixclock;
    uint32_t left_margin;
    uint32_t right_margin;
    uint32_t upper_margin;
    uint32_t lower_margin;
    uint32_t hsync_len;
    uint32_t vsync_len;
    uint32_t sync;
    uint32_t vmode;
    uint32_t rotate;
    uint32_t colorspace;
    uint32_t reserved[4];
};
