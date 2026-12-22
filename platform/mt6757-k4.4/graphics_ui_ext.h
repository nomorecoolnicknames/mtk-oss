// SPDX-License-Identifier: Apache-2.0
#ifndef MTK_GRAPHICS_UI_EXT_H
#define MTK_GRAPHICS_UI_EXT_H

/*
 * getBitsPerPixel(format) answers of the stock libui_ext.so, read out of
 * the blob by content: Pro 7s stock .text:0x4984-0x4a40
 * (_ZN7android17GraphicBufferUtil15getBitsPerPixelEi). Formats not in the
 * table log (__android_log_print, priority 6) and answer
 * MTK_UI_EXT_BPP_DEFAULT, which is 0 here, not 32 as on MT6735.
 *
 * The Pro 7s table differs from the MT6735 one (platform/mt6735-k3.18/
 * graphics_ui_ext.h): formats 1, 2, 5 and 0x1ff are explicit 32 answers,
 * 0x23 answers 12, 0x32315689 and 0x7f000004-0x7f000007 answer 15, and
 * every other format (0x11, 0x14, 0x22, 0x10d, 0x100, 0, negatives)
 * answers 0.
 */

#include <stdint.h>

struct mtk_ui_ext_bpp_entry {
    int32_t format;
    int32_t bpp;
};

#define MTK_UI_EXT_BPP_DEFAULT 0

static const struct mtk_ui_ext_bpp_entry mtk_ui_ext_bpp_table[] = {
    {1, 32},
    {2, 32},
    {3, 24},
    {4, 16},
    {5, 32},
    {0x23, 12},         /* HAL_PIXEL_FORMAT_YUV420_888 */
    {0x10c, 16},        /* HAL_PIXEL_FORMAT_YUYV */
    {0x1ff, 32},
    {0x32315659, 12},   /* YV12 */
    {0x32315669, 12},   /* iV12 */
    {0x32315679, 12},   /* yV12 */
    {0x32315689, 15},
    {0x7f000001, 12},   /* NV12_BLK */
    {0x7f000002, 12},
    {0x7f000004, 15},
    {0x7f000005, 15},
    {0x7f000006, 15},
    {0x7f000007, 15},
};

#define MTK_UI_EXT_BPP_TABLE_LEN \
    (sizeof(mtk_ui_ext_bpp_table) / sizeof(mtk_ui_ext_bpp_table[0]))

#endif /* MTK_GRAPHICS_UI_EXT_H */
