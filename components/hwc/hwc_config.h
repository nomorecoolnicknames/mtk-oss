// SPDX-License-Identifier: Apache-2.0
/*
 * Run-time configuration of the hwc component. Values that differ between
 * phones come from /vendor/etc/mtkoss/hwc.conf through common/config; a
 * missing key keeps the platform default in platform/.../hwc_defaults.h.
 * CONFIG.md lists every key.
 */
#pragma once

#include <stdint.h>
#include <string.h>

#include "hwc.h"

struct hwc_gralloc_layout {
    int off_fd;
    int off_ion_handle;
    int off_magic;
    int off_format;
    int off_byte_stride;
    int off_heap_flags;
    int off_usage;
    int off_size;
    int off_width;
    int off_height;
    int off_stride;
    int off_vstride;
    int off_secure_handle;
    int magic_value;
    int handle_version;
    int handle_num_ints;
};

struct hwc_config {
    struct hwc_gralloc_layout gralloc;
    int acquire_timeout_ms;
    int vsync_fallback_fps;
    int panel_width;
    int panel_height;
    int panel_fps;
    int panel_mm_width;
    int panel_mm_height;
    int panel_if_type;
    int panel_if_mode;
    char chip_hw_code[16];
};

void hwc_config_load(struct hwc_config* cfg);

static inline int32_t hwc_gfx_int(const void* h, int off) {
    int32_t v;

    memcpy(&v, (const char*)h + off, sizeof(v));
    return v;
}

static inline int hwc_gralloc_format(const struct hwc_gralloc_layout* l, const void* h) {
    return (int)hwc_gfx_int(h, l->off_format);
}

static inline int hwc_gralloc_stride(const struct hwc_gralloc_layout* l, const void* h) {
    return (int)hwc_gfx_int(h, l->off_stride);
}

static inline int hwc_gralloc_width(const struct hwc_gralloc_layout* l, const void* h) {
    return (int)hwc_gfx_int(h, l->off_width);
}

static inline int hwc_gralloc_height(const struct hwc_gralloc_layout* l, const void* h) {
    return (int)hwc_gfx_int(h, l->off_height);
}

static inline int hwc_gralloc_ion_fd(const struct hwc_gralloc_layout* l, const void* h) {
    return (int)hwc_gfx_int(h, l->off_fd);
}
