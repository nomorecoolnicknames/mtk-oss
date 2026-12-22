// SPDX-License-Identifier: Apache-2.0
#ifndef MTK_GRAPHICS_MEMTRACK_H
#define MTK_GRAPHICS_MEMTRACK_H

/*
 * Debugfs names, node paths and line formats of the kernel memory sources.
 * Line references are to the pristine kernel drop (pro7s-kernel-4.4-base):
 *   drivers/misc/mediatek/gpu/gpu_mali/mali_midgard/mali-r12p1/
 *
 * The Pro 7s uses Mali r12p1 (CONFIG_MTK_GPU_VERSION="mali midgard r12p1"
 * in tk6757_66_n1_defconfig); the CT07 uses r7p0. The device name "mali",
 * the /dev/mali0 node, the debugfs directory and the gpu_memory file format
 * are unchanged between the two driver versions.
 */

#define MTK_GRAPHICS_DEBUGFS_ROOT "/sys/kernel/debug"

/* Mali r12p1 kbase: mali_kbase_strings.c:19 (KBASE_DRV_NAME "mali"),
 * mali_kbase_core_linux.c:3920 (devname "%s%d"), :3533 (debugfs dir),
 * mali_kbase_gpu_memory_debugfs.c (gpu_memory file). */
#define MTK_MALI_DEVICE_NAME_PREFIX "mali"
#define MTK_MALI_DEVICE_PATH "/dev/" MTK_MALI_DEVICE_NAME_PREFIX "0"
#define MTK_MALI_GPU_MEMORY_FILE "gpu_memory"
#define MTK_MALI_DEBUGFS_DIR MTK_GRAPHICS_DEBUGFS_ROOT "/" MTK_MALI_DEVICE_NAME_PREFIX "0"
#define MTK_MALI_GPU_MEMORY_PATH MTK_MALI_DEBUGFS_DIR "/" MTK_MALI_GPU_MEMORY_FILE

/* GPU memory lines: mali_kbase_gpu_memory_debugfs.c:58,74 (r12p1). */
#define MTK_MALI_GPU_MEMORY_DEVICE_FMT "%-16s  %10u\n"
#define MTK_MALI_GPU_MEMORY_CTX_FMT "  %s-0x%p %10u %10u\n"
#define MTK_MALI_GPU_MEMORY_SCAN_FMT "  %*s %u %u"

/* ION debugfs tree and client lines, identical formats to MT6735; line
 * references are to the Pro 7s 4.4 kernel (pro7s-kernel-4.4-base,
 * drivers/staging/android/ion/ion.c): :1889 (debugfs "ion" dir), :1899-1900
 * ("clients" dir), :929-930 (display name "%s-%d"), :948-950 (client
 * debugfs file), :818-819 (header line), :832-833 (handle line), :839
 * (total header), :843 (total line). The multimedia heap is named
 * "ion_mm_heap" (mtk/ion_drv.c:752, platform heap table :739-792; debugfs
 * symlink :721). */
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
#define MTK_ION_MM_HEAP_NAME "ion_mm_heap" /* mtk/ion_drv.c:752 */
#define MTK_ION_CLIENT_TOTAL_HEADER_FMT "%16.16s: %16.16s\n"
#define MTK_ION_CLIENT_TOTAL_FMT "%16.16s: %16zu\n"

#endif /* MTK_GRAPHICS_MEMTRACK_H */
