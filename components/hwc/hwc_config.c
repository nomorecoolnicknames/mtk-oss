// SPDX-License-Identifier: Apache-2.0

#include "hwc_config.h"

#include <stdio.h>
#include <string.h>

#include "mtkoss_config.h"

static int load_int(const struct mtkoss_config* c, const char* key, int def) {
    long v = mtkoss_config_int(c, key, def);

    return (v < 0 || v > 0x7fffffffL) ? def : (int)v;
}

void hwc_config_load(struct hwc_config* cfg) {
    struct mtkoss_config* c;
    const char* chip;

    if (!cfg) return;
    memset(cfg, 0, sizeof(*cfg));
    c = mtkoss_config_load("hwc");

    cfg->gralloc.off_fd =
            load_int(c, "gralloc_fd_offset", HWC_DEFAULT_GRALLOC_FD_OFFSET);
    cfg->gralloc.off_ion_handle =
            load_int(c, "gralloc_ion_handle_offset", HWC_DEFAULT_GRALLOC_ION_HANDLE_OFFSET);
    cfg->gralloc.off_magic =
            load_int(c, "gralloc_magic_offset", HWC_DEFAULT_GRALLOC_MAGIC_OFFSET);
    cfg->gralloc.off_format =
            load_int(c, "gralloc_format_offset", HWC_DEFAULT_GRALLOC_FORMAT_OFFSET);
    cfg->gralloc.off_byte_stride =
            load_int(c, "gralloc_byte_stride_offset", HWC_DEFAULT_GRALLOC_BYTE_STRIDE_OFFSET);
    cfg->gralloc.off_heap_flags =
            load_int(c, "gralloc_heap_flags_offset", HWC_DEFAULT_GRALLOC_HEAP_FLAGS_OFFSET);
    cfg->gralloc.off_usage =
            load_int(c, "gralloc_usage_offset", HWC_DEFAULT_GRALLOC_USAGE_OFFSET);
    cfg->gralloc.off_size = load_int(c, "gralloc_size_offset", HWC_DEFAULT_GRALLOC_SIZE_OFFSET);
    cfg->gralloc.off_width =
            load_int(c, "gralloc_width_offset", HWC_DEFAULT_GRALLOC_WIDTH_OFFSET);
    cfg->gralloc.off_height =
            load_int(c, "gralloc_height_offset", HWC_DEFAULT_GRALLOC_HEIGHT_OFFSET);
    cfg->gralloc.off_stride =
            load_int(c, "gralloc_stride_offset", HWC_DEFAULT_GRALLOC_STRIDE_OFFSET);
    cfg->gralloc.off_vstride =
            load_int(c, "gralloc_vstride_offset", HWC_DEFAULT_GRALLOC_VSTRIDE_OFFSET);
    cfg->gralloc.off_secure_handle =
            load_int(c, "gralloc_secure_handle_offset", HWC_DEFAULT_GRALLOC_SECURE_HANDLE_OFFSET);
    cfg->gralloc.magic_value =
            load_int(c, "gralloc_magic_value", HWC_DEFAULT_GRALLOC_MAGIC_VALUE);
    cfg->gralloc.handle_version =
            load_int(c, "gralloc_handle_version", HWC_DEFAULT_GRALLOC_HANDLE_VERSION);
    cfg->gralloc.handle_num_ints =
            load_int(c, "gralloc_handle_num_ints", HWC_DEFAULT_GRALLOC_HANDLE_NUM_INTS);

    cfg->acquire_timeout_ms =
            load_int(c, "acquire_timeout_ms", HWC_DEFAULT_ACQUIRE_TIMEOUT_MS);
    cfg->vsync_fallback_fps = load_int(c, "vsync_fallback_fps", HWC_DEFAULT_VSYNC_FPS);
    cfg->panel_width = load_int(c, "panel_width", HWC_DEFAULT_PANEL_WIDTH);
    cfg->panel_height = load_int(c, "panel_height", HWC_DEFAULT_PANEL_HEIGHT);
    cfg->panel_fps = load_int(c, "panel_fps", HWC_DEFAULT_PANEL_FPS);
    cfg->panel_mm_width = load_int(c, "panel_mm_width", HWC_DEFAULT_PANEL_MM_WIDTH);
    cfg->panel_mm_height = load_int(c, "panel_mm_height", HWC_DEFAULT_PANEL_MM_HEIGHT);
    cfg->panel_if_type = load_int(c, "panel_if_type", HWC_DEFAULT_PANEL_IF_TYPE);
    cfg->panel_if_mode = load_int(c, "panel_if_mode", HWC_DEFAULT_PANEL_IF_MODE);

    chip = mtkoss_config_str(c, "chip_hw_code", HWC_DEFAULT_CHIP_HW_CODE);
    snprintf(cfg->chip_hw_code, sizeof(cfg->chip_hw_code), "%s", chip ? chip : "");

    mtkoss_config_free(c);
}
