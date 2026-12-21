// SPDX-License-Identifier: Apache-2.0
#ifndef MTK_GRAPHICS_DEFAULTS_H
#define MTK_GRAPHICS_DEFAULTS_H

/*
 * Defaults for the per-device graphics.conf values (see components/graphics/CONFIG.md)
 * when the file or key is absent, for the 4.9 kernel line. The memtrack path
 * defaults are the kernel-derived paths in graphics_memtrack.h; the
 * framebuffer and memory values are derived from this kernel line's display
 * stack where the kernel determines them, and overridden by any phone whose
 * panel or RAM differs.
 *
 * Kernel references (4.9 tree):
 *   drivers/misc/mediatek/lcm/ili9881c_dsi_vdo_dj_hd720/ili9881c_dsi_vdo_dj_hd720.c
 *   drivers/misc/mediatek/lcm/jd9365_dsi_vdo_holitech_hd720/jd9365_dsi_vdo_holitech_hd720.c
 *   drivers/misc/mediatek/video/mt6735/videox/primary_display.c
 *   drivers/misc/mediatek/video/mt6735/videox/mtkfb.c
 *   drivers/misc/mediatek/video/mt6735/videox/mt6735m/disp_drv_platform.h
 *   arch/arm64/boot/dts/mediatek/mt6735m.dts
 *   arch/arm64/configs/m5c_defconfig
 */

/* Panel model used when no fb_* key is configured; a device only lists what
 * differs. Both LCM drivers built for this kernel line
 * (CONFIG_CUSTOM_KERNEL_LCM="ili9881c_dsi_vdo_dj_hd720
 * jd9365_dsi_vdo_holitech_hd720", m5c_defconfig:1367) are 720x1280 panels:
 * ili9881c_dsi_vdo_dj_hd720.c:33-34 (FRAME_WIDTH 720 / FRAME_HEIGHT 1280,
 * fed to params->width/height at :361-362) and
 * jd9365_dsi_vdo_holitech_hd720.c:412-414. 3.18 defaults: 240x320. */
#define MTK_GRAPHICS_DEFAULT_FB_WIDTH 720   /* ili9881c_dsi_vdo_dj_hd720.c:33; 3.18: 240 */
#define MTK_GRAPHICS_DEFAULT_FB_HEIGHT 1280 /* ili9881c_dsi_vdo_dj_hd720.c:34; 3.18: 320 */

/* Virtual height = panel height x page count. primary_display_get_pages()
 * returns 3 (primary_display.c:8785-8788), and mtkfb.c:93 computes
 * MTK_FB_YRESV = MTK_FB_YRES * MTK_FB_PAGES for page flipping.
 * 3.18 default: 960 (320 x 3). */
#define MTK_GRAPHICS_DEFAULT_FB_PAGES 3 /* primary_display.c:8785-8788 */
#define MTK_GRAPHICS_DEFAULT_FB_VIRTUAL_HEIGHT \
    (MTK_GRAPHICS_DEFAULT_FB_HEIGHT * MTK_GRAPHICS_DEFAULT_FB_PAGES)

/* Bits per pixel: primary_display_get_bpp() returns 32
 * (primary_display.c:8646-8649); mtkfb.c:94 derives MTK_FB_BYPP from it.
 * 3.18 default: 16. */
#define MTK_GRAPHICS_DEFAULT_FB_BPP 32 /* primary_display.c:8646-8649; 3.18: 16 */

/* Framebuffer smem length, mirroring the kernel's own computation:
 * mtkfb.c:95-98 -- MTK_FB_LINE = ALIGN_TO(MTK_FB_XRES, MTK_FB_ALIGNMENT) *
 * MTK_FB_BYPP and MTK_FB_SIZEV = MTK_FB_LINE * MTK_FB_YRES * MTK_FB_PAGES,
 * with MTK_FB_ALIGNMENT 32 for this build (mt6735m/disp_drv_platform.h:129-131,
 * the CONFIG_MTK_GPU_SUPPORT=y branch). That is ALIGN(720,32)=736 pixels x
 * 4 bytes x 1280 x 3 = 11304960 (0xac8000) bytes; mtkfb.c:2374 assigns
 * fbdev->fb_size_in_byte = MTK_FB_SIZEV and mtkfb.c:575 reports it as
 * fix.smem_len. The 3.18 header used the unaligned W*VH*BPP/8 formula
 * (240*960*16/8). */
#define MTK_GRAPHICS_DEFAULT_FB_ALIGN 32 /* mt6735m/disp_drv_platform.h:131 */
#define MTK_GRAPHICS_DEFAULT_FB_LINE_BYTES \
    (((MTK_GRAPHICS_DEFAULT_FB_WIDTH + MTK_GRAPHICS_DEFAULT_FB_ALIGN - 1) / \
      MTK_GRAPHICS_DEFAULT_FB_ALIGN * MTK_GRAPHICS_DEFAULT_FB_ALIGN) * \
     (MTK_GRAPHICS_DEFAULT_FB_BPP / 8u))
#define MTK_GRAPHICS_DEFAULT_FB_SMEM_LENGTH \
    (MTK_GRAPHICS_DEFAULT_FB_LINE_BYTES * MTK_GRAPHICS_DEFAULT_FB_VIRTUAL_HEIGHT)

/* Framebuffer physical base.
 * unknown on k4.9: the kernel does not fix this address -- mtkfb_probe takes
 * it from the bootloader video-lfb ATAG ("atag,videolfb-fb_base_h/l",
 * mtkfb.c:1824-1880, __parse_tag_videolfb_extra) and assigns
 * fbdev->fb_pa_base = fb_base (mtkfb.c:2321), reported to userspace as
 * fix.smem_start (mtkfb.c:576). No reserved-memory node for the fb exists in
 * mt6735m.dts. Would be settled by the LK videolfb tag, an on-device
 * FBIOGET_FSCREENINFO readback, or /proc/iomem. The 3.18 board-model value
 * 0x41000000 is retained only for compile compatibility; do not treat it as
 * verified. */
#define MTK_GRAPHICS_DEFAULT_FB_SMEM_START 0x41000000u /* 3.18: 0x41000000; unknown on k4.9 (see above) */

/* Display MMIO base: the mmsys_config / dispsys register block starts at
 * 0x14000000 (mt6735m.dts:1461-1464, mmsys_config@14000000; the MDP/disp
 * engines follow at 0x14001000+, mt6735m.dts:1467-1469). Unchanged from the
 * 3.18 value. */
#define MTK_GRAPHICS_DEFAULT_FB_MMIO_START 0x14000000u /* mt6735m.dts:1463 */

/* RAM size declared by this kernel line's dts: memory@40000000 with
 * reg = <0 0x40000000 0 0x40000000> = 1 GiB (mt6735m.dts:120-123).
 * 3.18 default: 512 MiB. */
#define MTK_GRAPHICS_DEFAULT_RAM_BYTES (1024u * 1024u * 1024u) /* mt6735m.dts:122; 3.18: 512 MiB */

#endif /* MTK_GRAPHICS_DEFAULTS_H */
