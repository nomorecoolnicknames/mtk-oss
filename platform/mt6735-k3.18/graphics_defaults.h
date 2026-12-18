// SPDX-License-Identifier: Apache-2.0
#ifndef MTK_GRAPHICS_DEFAULTS_H
#define MTK_GRAPHICS_DEFAULTS_H

/*
 * Defaults for the per-device graphics.conf values (see components/graphics/CONFIG.md)
 * when the file or key is absent. The memtrack path defaults are the kernel-derived
 * paths in graphics_memtrack.h; the framebuffer and memory values are the reference
 * differential board model, overridden by any phone whose panel or RAM differs.
 */

/* Panel model used when no fb_* key is configured; a device only lists what differs. */
#define MTK_GRAPHICS_DEFAULT_FB_WIDTH 240
#define MTK_GRAPHICS_DEFAULT_FB_HEIGHT 320
#define MTK_GRAPHICS_DEFAULT_FB_VIRTUAL_HEIGHT 960
#define MTK_GRAPHICS_DEFAULT_FB_BPP 16
#define MTK_GRAPHICS_DEFAULT_FB_SMEM_LENGTH                              \
    (MTK_GRAPHICS_DEFAULT_FB_WIDTH * MTK_GRAPHICS_DEFAULT_FB_VIRTUAL_HEIGHT * \
     MTK_GRAPHICS_DEFAULT_FB_BPP / 8u)
#define MTK_GRAPHICS_DEFAULT_FB_SMEM_START 0x41000000u
#define MTK_GRAPHICS_DEFAULT_FB_MMIO_START 0x14000000u
#define MTK_GRAPHICS_DEFAULT_RAM_BYTES (512u * 1024u * 1024u)

#endif /* MTK_GRAPHICS_DEFAULTS_H */
