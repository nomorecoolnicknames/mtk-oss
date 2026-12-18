// SPDX-License-Identifier: Apache-2.0
#ifndef MTK_GRAPHICS_MEMTRACK_H
#define MTK_GRAPHICS_MEMTRACK_H

/*
 * Debugfs names, node paths and line formats of the kernel memory sources.
 * Line references are to the kernel tree of the reference phone.
 */

/* Kernel debugfs is conventionally mounted at /sys/kernel/debug on Android;
 * the older /d path is a userspace alias to the same mount, so it is a
 * per-device configuration value (CONFIG.md), not a kernel ABI path. */
#define MTK_GRAPHICS_DEBUGFS_ROOT "/sys/kernel/debug"

/* Mali r7p0 kbase debugfs directory and file:
 * drivers/misc/mediatek/gpu/gpu_mali/mali_midgard/mali-r7p0/drivers/gpu/arm/midgard/
 * mali_kbase_core_linux.c:122 (KBASE_DRV_NAME), :3419-3420 (devname mali%d),
 * :3241 (debugfs dir), :3557-3563 (misc device /dev/mali%d);
 * mali_kbase_gpu_memory_debugfs.c:113 (gpu_memory file). */
#define MTK_MALI_DEVICE_NAME_PREFIX "mali"
#define MTK_MALI_DEVICE_PATH "/dev/" MTK_MALI_DEVICE_NAME_PREFIX "0"
#define MTK_MALI_GPU_MEMORY_FILE "gpu_memory"
#define MTK_MALI_DEBUGFS_DIR MTK_GRAPHICS_DEBUGFS_ROOT "/" MTK_MALI_DEVICE_NAME_PREFIX "0"
#define MTK_MALI_GPU_MEMORY_PATH MTK_MALI_DEBUGFS_DIR "/" MTK_MALI_GPU_MEMORY_FILE

/* GPU memory lines: mali_kbase_gpu_memory_debugfs.c:59,75. */
#define MTK_MALI_GPU_MEMORY_DEVICE_FMT "%-16s  %10u\n"
#define MTK_MALI_GPU_MEMORY_CTX_FMT "  %s-0x%p %10u %10u\n"
#define MTK_MALI_GPU_MEMORY_SCAN_FMT "  %*s %u %u"

/* ION debugfs tree and client lines:
 * drivers/staging/android/ion/ion.c:1888 (debugfs ion dir), :1898-1899
 * (clients dir), :950-951 (client display name), :969 (debugfs file),
 * :841,855,862,866 (line formats). */
#define MTK_ION_DEBUGFS_ROOT "ion"
#define MTK_ION_DEBUGFS_CLIENTS "clients"
#define MTK_ION_CLIENTS_DIR \
    MTK_GRAPHICS_DEBUGFS_ROOT "/" MTK_ION_DEBUGFS_ROOT "/" MTK_ION_DEBUGFS_CLIENTS "/"
#define MTK_ION_CLIENTS_DIR_NOSLASH \
    MTK_GRAPHICS_DEBUGFS_ROOT "/" MTK_ION_DEBUGFS_ROOT "/" MTK_ION_DEBUGFS_CLIENTS
#define MTK_ION_CLIENTS_LOG_PATH MTK_ION_CLIENTS_DIR_NOSLASH
#define MTK_ION_CLIENT_NAME_FMT "%s-%d"
#define MTK_ION_CLIENT_HEADER_FMT "%16.s %8.s %8.s %8.s %8.s %8.s\n"
#define MTK_ION_CLIENT_HANDLE_FMT "%16.s %3d %8zu %3d %p %p.\n"
#define MTK_ION_CLIENT_SCAN_FMT "%s %d %8zu %d\n"
#define MTK_ION_MM_HEAP_NAME "ion_mm_heap" /* ion_drv.c:630, ion.c:855 */
#define MTK_ION_CLIENT_TOTAL_HEADER_FMT "%16.16s: %16.16s\n"
#define MTK_ION_CLIENT_TOTAL_FMT "%16.16s: %16zu\n"

#endif /* MTK_GRAPHICS_MEMTRACK_H */
