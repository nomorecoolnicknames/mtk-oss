// SPDX-License-Identifier: Apache-2.0
#ifndef MTK_GRAPHICS_CONFIG_H
#define MTK_GRAPHICS_CONFIG_H

/*
 * Keys of /vendor/etc/mtkoss/graphics.conf and their platform defaults.
 * CONFIG.md documents each key; mtkoss_config_load() supplies an empty
 * configuration when the file or a key is absent.
 */

#include "graphics_defaults.h"
#include "graphics_fb.h"
#include "graphics_memtrack.h"

#define GRAPHICS_CONFIG_NAME "graphics"

/* memtrack HAL: debugfs paths (optional nodes may differ between phones). */
#define GRAPHICS_CFG_MEMTRACK_GPU_MEMORY "memtrack_gpu_memory"
#define GRAPHICS_CFG_MEMTRACK_ION_CLIENTS_DIR "memtrack_ion_clients_dir"
#define GRAPHICS_CFG_MEMTRACK_ION_CLIENTS_LOG "memtrack_ion_clients_log_path"

/* Differential board model: panel, framebuffer memory and total RAM. */
#define GRAPHICS_CFG_FB_WIDTH "fb_width"
#define GRAPHICS_CFG_FB_HEIGHT "fb_height"
#define GRAPHICS_CFG_FB_VIRTUAL_HEIGHT "fb_virtual_height"
#define GRAPHICS_CFG_FB_BPP "fb_bpp"
#define GRAPHICS_CFG_FB_SMEM_START "fb_smem_start"
#define GRAPHICS_CFG_FB_SMEM_LENGTH "fb_smem_length"
#define GRAPHICS_CFG_FB_MMIO_START "fb_mmio_start"
#define GRAPHICS_CFG_RAM_BYTES "ram_bytes"

#define GRAPHICS_DEFAULT_MEMTRACK_GPU_MEMORY MTK_MALI_GPU_MEMORY_PATH
#define GRAPHICS_DEFAULT_MEMTRACK_ION_CLIENTS_DIR MTK_ION_CLIENTS_DIR
#define GRAPHICS_DEFAULT_MEMTRACK_ION_CLIENTS_LOG MTK_ION_CLIENTS_LOG_PATH

#endif /* MTK_GRAPHICS_CONFIG_H */
