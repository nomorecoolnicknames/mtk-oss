// SPDX-License-Identifier: Apache-2.0
#ifndef MTK_GRAPHICS_FB_H
#define MTK_GRAPHICS_FB_H

#include <stdint.h>

/* Framebuffer ioctl numbers, node paths and structures the kernel exposes to
 * 32-bit callers. Line references: include/uapi/linux/fb.h and
 * drivers/video/fbdev/core/fbmem.c (pro7s-kernel-4.4-base).
 * Same as the MT6735 3.18 header; the fbdev core ABI did not change. */

#define MTK_GRAPHICS_FB_DEVICE "/dev/graphics/fb0"
#define MTK_GRAPHICS_FB_DEVICE_ALT "/dev/fb0"

#define FBIOGET_VSCREENINFO 0x4600  // include/uapi/linux/fb.h:13
#define FBIOPUT_VSCREENINFO 0x4601  // include/uapi/linux/fb.h:14
#define FBIOGET_FSCREENINFO 0x4602  // include/uapi/linux/fb.h:15
#define FBIOBLANK 0x4611            // include/uapi/linux/fb.h:28

struct fb_bitfield_m {
    uint32_t offset;
    uint32_t length;
    uint32_t msb_right;
};

struct fb_var_screeninfo_m {
    uint32_t xres, yres, xres_virtual, yres_virtual;
    uint32_t xoffset, yoffset, bits_per_pixel, grayscale;
    struct fb_bitfield_m red, green, blue, transp;
    uint32_t nonstd, activate, height, width, accel_flags;
    uint32_t pixclock, left_margin, right_margin, upper_margin, lower_margin;
    uint32_t hsync_len, vsync_len, sync, vmode, rotate, colorspace;
    uint32_t reserved[4];
};

struct fb_fix_screeninfo_m {
    char id[16];
    unsigned long smem_start;
    uint32_t smem_len;
    uint32_t type;
    uint32_t type_aux;
    uint32_t visual;
    uint16_t xpanstep, ypanstep, ywrapstep;
    uint32_t line_length;
    unsigned long mmio_start;
    uint32_t mmio_len;
    uint32_t accel;
    uint16_t capabilities;
    uint16_t reserved[2];
};

#endif /* MTK_GRAPHICS_FB_H */
