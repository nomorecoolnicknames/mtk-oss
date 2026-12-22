// SPDX-License-Identifier: Apache-2.0
#ifndef MTK_GRAPHICS_UI_EXT_H
#define MTK_GRAPHICS_UI_EXT_H

/*
 * getBitsPerPixel(format) answers of the stock libui_ext.so, read out of
 * the blob by content: M5c stock .text:0x2190-0x21f8 (the whole .text is
 * byte-identical to the CT07 one)
 * (_ZN7android17GraphicBufferUtil15getBitsPerPixelEi). Formats not in the
 * table log (MTK __xlog_buf_printf) and answer MTK_UI_EXT_BPP_DEFAULT.
 */

#include <stdint.h>

struct mtk_ui_ext_bpp_entry {
    int32_t format;
    int32_t bpp;
};

#define MTK_UI_EXT_BPP_DEFAULT 32

static const struct mtk_ui_ext_bpp_entry mtk_ui_ext_bpp_table[] = {
    {3, 24},
    {4, 16},
    {0x10c, 16},        /* HAL_PIXEL_FORMAT_YUYV */
    {0x32315659, 12},   /* YV12 */
    {0x32315669, 12},   /* iV12 */
    {0x32315679, 12},   /* yV12 */
    {0x7f000001, 12},   /* NV12_BLK */
    {0x7f000002, 12},
};

#define MTK_UI_EXT_BPP_TABLE_LEN \
    (sizeof(mtk_ui_ext_bpp_table) / sizeof(mtk_ui_ext_bpp_table[0]))

#endif /* MTK_GRAPHICS_UI_EXT_H */
