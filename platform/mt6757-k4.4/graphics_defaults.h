// SPDX-License-Identifier: Apache-2.0
#ifndef MTK_GRAPHICS_DEFAULTS_H
#define MTK_GRAPHICS_DEFAULTS_H

/*
 * Defaults for the per-device graphics.conf values (see components/graphics/CONFIG.md)
 * when the file or key is absent. The memtrack path defaults are the kernel-derived
 * paths in graphics_memtrack.h; the framebuffer and memory values are the reference
 * differential board model, overridden by any phone whose panel or RAM differs.
 *
 * MT6757 defaults: the Pro 7s main panel is 1080x1920 (LCM name
 * "d53g_fhd_dsi_cmd_sec rm67162_hvga_vdo_m1791" in the stock boot DTB);
 * 4 GB RAM. These are platform defaults, not device keys: every MT6757
 * phone with a FHD panel and 4 GB RAM shares them.
 */

#define MTK_GRAPHICS_DEFAULT_FB_WIDTH 1080
#define MTK_GRAPHICS_DEFAULT_FB_HEIGHT 1920
#define MTK_GRAPHICS_DEFAULT_FB_VIRTUAL_HEIGHT 1920
#define MTK_GRAPHICS_DEFAULT_FB_BPP 32
#define MTK_GRAPHICS_DEFAULT_FB_SMEM_LENGTH                              \
    (MTK_GRAPHICS_DEFAULT_FB_WIDTH * MTK_GRAPHICS_DEFAULT_FB_VIRTUAL_HEIGHT * \
     MTK_GRAPHICS_DEFAULT_FB_BPP / 8u)
#define MTK_GRAPHICS_DEFAULT_FB_SMEM_START 0x40000000u
#define MTK_GRAPHICS_DEFAULT_FB_MMIO_START 0x14000000u
/* 64-bit constant: 4 GiB does not fit in a 32-bit unsigned int. */
#define MTK_GRAPHICS_DEFAULT_RAM_BYTES (4ull * 1024u * 1024u * 1024u)

#endif /* MTK_GRAPHICS_DEFAULTS_H */
