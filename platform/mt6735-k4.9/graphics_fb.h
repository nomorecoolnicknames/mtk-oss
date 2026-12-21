// SPDX-License-Identifier: Apache-2.0
#ifndef MTK_GRAPHICS_FB_H
#define MTK_GRAPHICS_FB_H

#include <stdint.h>

/* Framebuffer ioctl numbers, node paths and structures the kernel exposes to
 * 32-bit callers, 4.9 kernel line. Line references: include/uapi/linux/fb.h,
 * drivers/video/fbdev/core/fbmem.c, and the MTK fb driver
 * drivers/misc/mediatek/video/mt6735/videox/mtkfb.c (built under
 * CONFIG_MTK_FB=y via video/mt6735/Makefile and videox/Makefile; it registers
 * the framebuffer at mtkfb.c:2423 with .fb_ioctl = mtkfb_ioctl at :1612 and
 * .fb_compat_ioctl = mtkfb_compat_ioctl at :1614, and reports
 * fix.smem_start/fix.smem_len at :575-576). */

/* drivers/video/fbdev/core/fbmem.c:1650-1651 creates fb%d (fbmem.c:1901
 * creates the class "graphics"), giving /dev/graphics/fb0 and the plain
 * /dev/fb0 node. (3.18 cited fbmem.c:1645-1646 and :1887; the code moved.) */
#define MTK_GRAPHICS_FB_DEVICE "/dev/graphics/fb0"
#define MTK_GRAPHICS_FB_DEVICE_ALT "/dev/fb0"

#define FBIOGET_VSCREENINFO 0x4600  // include/uapi/linux/fb.h:13
#define FBIOPUT_VSCREENINFO 0x4601  // include/uapi/linux/fb.h:14
#define FBIOGET_FSCREENINFO 0x4602  // include/uapi/linux/fb.h:15
#define FBIOBLANK 0x4611            // include/uapi/linux/fb.h:28

struct fb_bitfield_m { /* include/uapi/linux/fb.h:187-192 */
    uint32_t offset;
    uint32_t length;
    uint32_t msb_right;
};

struct fb_var_screeninfo_m { /* include/uapi/linux/fb.h:240-275; layout unchanged from 3.18 */
    uint32_t xres, yres, xres_virtual, yres_virtual;
    uint32_t xoffset, yoffset, bits_per_pixel, grayscale;
    struct fb_bitfield_m red, green, blue, transp;
    uint32_t nonstd, activate, height, width, accel_flags;
    uint32_t pixclock, left_margin, right_margin, upper_margin, lower_margin;
    uint32_t hsync_len, vsync_len, sync, vmode, rotate, colorspace;
    uint32_t reserved[4];
};

/* include/uapi/linux/fb.h:156-175. LAYOUT CHANGED vs 3.18: mainline added
 * the __u16 capabilities field (FB_CAP_*, fb.h:173) and shrank the trailing
 * reserved array from reserved[3] to reserved[2] (fb.h:174). The total size
 * is unchanged (the 3.18 reserved[3] occupied the same 6 bytes), but the
 * first of those bytes-pairs is now capabilities, not reserved. */
struct fb_fix_screeninfo_m {
    char id[16];
    unsigned long smem_start;
    uint32_t smem_len, type, type_aux, visual;
    uint16_t xpanstep, ypanstep, ywrapstep;
    uint32_t line_length;
    unsigned long mmio_start;
    uint32_t mmio_len, accel;
    uint16_t capabilities; /* include/uapi/linux/fb.h:173; new on k4.9 (3.18: part of reserved[3]) */
    uint16_t reserved[2];  /* include/uapi/linux/fb.h:174; 3.18: reserved[3] */
};

#endif /* MTK_GRAPHICS_FB_H */
