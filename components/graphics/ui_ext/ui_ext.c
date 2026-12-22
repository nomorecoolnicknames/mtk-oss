// SPDX-License-Identifier: Apache-2.0
/*
 * libui_ext stub: debug dumps and line drawing are no-ops, getBitsPerPixel
 * keeps the format answers the stock returns. SPEC.md §9.
 */
#include <stdio.h>
#include <string.h>

#include <system/window.h>

#include "graphics_ui_ext.h"

/* Only the addresses of the singleton symbols are imported by callers. */
struct graphic_buffer_util {
    int unused;
};

struct graphic_buffer_util g_util_instance;
extern int g_util_lock __asm__("_ZN7android9SingletonINS_17GraphicBufferUtilEE5sLockE");
extern void* g_util_s_instance __asm__("_ZN7android9SingletonINS_17GraphicBufferUtilEE9sInstanceE");
int g_util_lock;
void* g_util_s_instance = &g_util_instance;

void util_ctor(struct graphic_buffer_util* self) __asm__("_ZN7android17GraphicBufferUtilC1Ev");
void util_ctor(struct graphic_buffer_util* self) {
    (void)self;
}
void util_ctor2(struct graphic_buffer_util* self) __asm__("_ZN7android17GraphicBufferUtilC2Ev");
void util_ctor2(struct graphic_buffer_util* self) {
    (void)self;
}
void util_dtor(struct graphic_buffer_util* self) __asm__("_ZN7android17GraphicBufferUtilD1Ev");
void util_dtor(struct graphic_buffer_util* self) {
    (void)self;
}
void util_dtor2(struct graphic_buffer_util* self) __asm__("_ZN7android17GraphicBufferUtilD2Ev");
void util_dtor2(struct graphic_buffer_util* self) {
    (void)self;
}

int util_dump_handle(
        struct graphic_buffer_util* self, const native_handle_t* const* handle, const char* prefix,
        const char*
                suffix) __asm__("_ZN7android17GraphicBufferUtil4dumpERKPK13native_handlePKcS7_");
int util_dump_handle(struct graphic_buffer_util* self, const native_handle_t* const* handle,
                     const char* prefix, const char* suffix) {
    (void)self;
    (void)handle;
    (void)prefix;
    (void)suffix;
    return 0;
}

int util_dump_info(
        struct graphic_buffer_util* self, const void* info, const char* prefix,
        const char* suffix) __asm__("_ZN7android17GraphicBufferUtil4dumpERKNS_10BufferInfoEPKcS5_");
int util_dump_info(struct graphic_buffer_util* self, const void* info, const char* prefix,
                   const char* suffix) {
    (void)self;
    (void)info;
    (void)prefix;
    (void)suffix;
    return 0;
}

int util_get_bpp_format(struct graphic_buffer_util* self,
                        int format) __asm__("_ZN7android17GraphicBufferUtil15getBitsPerPixelEi");
int util_get_bpp_format(struct graphic_buffer_util* self, int format) {
    /* Stock pixel-depth answers from the platform table; unknown formats
     * answer the platform default. The stock logs on unknown formats, the
     * replacement does not (SPEC.md §9). */
    (void)self;
    for (size_t i = 0; i < MTK_UI_EXT_BPP_TABLE_LEN; i++)
        if (mtk_ui_ext_bpp_table[i].format == format)
            return mtk_ui_ext_bpp_table[i].bpp;
    return MTK_UI_EXT_BPP_DEFAULT;
}

int util_draw_line(
        struct graphic_buffer_util* self, const native_handle_t* const* handle, unsigned char color,
        int x0, int y0,
        int x1) __asm__("_ZN7android17GraphicBufferUtil8drawLineERKPK13native_handlehiii");
int util_draw_line(struct graphic_buffer_util* self, const native_handle_t* const* handle,
                   unsigned char color, int x0, int y0, int x1) {
    (void)self;
    (void)handle;
    (void)color;
    (void)x0;
    (void)y0;
    (void)x1;
    return 0;
}
