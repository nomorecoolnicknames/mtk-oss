// SPDX-License-Identifier: Apache-2.0
#ifndef MTK_GRAPHICS_MEMTRACK_H
#define MTK_GRAPHICS_MEMTRACK_H

/*
 * Debugfs names, node paths and line formats of the kernel memory sources,
 * 4.9 kernel line. Line references are to the kernel tree:
 *   drivers/misc/mediatek/gpu/mt6735/mali-r7p0/drivers/gpu/arm/midgard/mali_kbase_core_linux.c
 *   drivers/misc/mediatek/gpu/mt6735/mali-r7p0/drivers/gpu/arm/midgard/mali_kbase_gpu_memory_debugfs.c
 *   drivers/staging/android/ion/ion.c
 *   drivers/staging/android/ion/mtk/ion_drv.c
 *
 * Porting note (3.18 -> 4.9): the Mali r7p0 kbase driver moved from
 * drivers/misc/mediatek/gpu/gpu_mali/mali_midgard/mali-r7p0/... to
 * drivers/misc/mediatek/gpu/mt6735/mali-r7p0/drivers/gpu/arm/midgard/
 * (gpu/mt6735/Makefile builds mali-r7p0/drivers/ when CONFIG_MTK_GPU_R5P0 is
 * not set; CONFIG_MTK_GPU_VERSION="mali midgard r7p0").
 */

/* Kernel debugfs is conventionally mounted at /sys/kernel/debug on Android;
 * the older /d path is a userspace alias to the same mount, so it is a
 * per-device configuration value (CONFIG.md), not a kernel ABI path. */
#define MTK_GRAPHICS_DEBUGFS_ROOT "/sys/kernel/debug"

/* Mali r7p0 kbase debugfs directory and file:
 * mali_kbase_core_linux.c:126 (KBASE_DRV_NAME "mali"), :130 (kbase_dev_nr,
 * zero-initialized so the first device is mali0), :3670-3671 (devname
 * scnprintf "%s%d"), :3495-3496 (debugfs dir named after devname),
 * :3807-3811 (misc device named after devname -> /dev/mali0);
 * mali_kbase_gpu_memory_debugfs.c:85-87 (gpu_memory file under the device
 * debugfs dir). */
#define MTK_MALI_DEVICE_NAME_PREFIX "mali"
#define MTK_MALI_DEVICE_PATH "/dev/" MTK_MALI_DEVICE_NAME_PREFIX "0"
#define MTK_MALI_GPU_MEMORY_FILE "gpu_memory"
#define MTK_MALI_DEBUGFS_DIR MTK_GRAPHICS_DEBUGFS_ROOT "/" MTK_MALI_DEVICE_NAME_PREFIX "0"
#define MTK_MALI_GPU_MEMORY_PATH MTK_MALI_DEBUGFS_DIR "/" MTK_MALI_GPU_MEMORY_FILE

/* GPU memory lines: mali_kbase_gpu_memory_debugfs.c:46-48 (device total),
 * :53-56 (per-kctx line). Formats unchanged from 3.18. */
#define MTK_MALI_GPU_MEMORY_DEVICE_FMT "%-16s  %10u\n"
#define MTK_MALI_GPU_MEMORY_CTX_FMT "  %s-0x%p %10u %10u\n"
#define MTK_MALI_GPU_MEMORY_SCAN_FMT "  %*s %u %u"

/* ION debugfs tree and client lines:
 * drivers/staging/android/ion/ion.c:1703 (debugfs "ion" dir), :1708 ("heaps"
 * dir, new on 4.9), :1713-1714 ("clients" dir), :863-864 (client display
 * name kasprintf "%s-%d"), :882-884 (client debugfs file created directly
 * under the clients dir), :750-752 (header line), :765-767 (handle line),
 * :773 (total header), :777 (total line);
 * drivers/staging/android/ion/mtk/ion_drv.c:812 (heap name "ion_mm_heap" in
 * the platform heap table), :780-781 (debugfs symlink "ion_mm_heap" ->
 * ./heaps/ion_mm_heap), :776-778 (clients_summary file, new on 4.9).
 * All line formats are unchanged from 3.18. */
#define MTK_ION_DEBUGFS_ROOT "ion"
#define MTK_ION_DEBUGFS_CLIENTS "clients"
#define MTK_ION_CLIENTS_DIR \
    MTK_GRAPHICS_DEBUGFS_ROOT "/" MTK_ION_DEBUGFS_ROOT "/" MTK_ION_DEBUGFS_CLIENTS "/"
#define MTK_ION_CLIENTS_DIR_NOSLASH \
    MTK_GRAPHICS_DEBUGFS_ROOT "/" MTK_ION_DEBUGFS_ROOT "/" MTK_ION_DEBUGFS_CLIENTS
#define MTK_ION_CLIENTS_LOG_PATH MTK_ION_CLIENTS_DIR_NOSLASH
#define MTK_ION_CLIENT_NAME_FMT "%s-%d"  /* ion.c:863-864 */
#define MTK_ION_CLIENT_HEADER_FMT "%16.s %8.s %8.s %8.s %8.s %8.s\n"  /* ion.c:750-752 */
#define MTK_ION_CLIENT_HANDLE_FMT "%16.s %3d %8zu %3d %p %p.\n"       /* ion.c:765-767 */
#define MTK_ION_CLIENT_SCAN_FMT "%s %d %8zu %d\n"  /* userspace parse pattern matching the handle line above */
#define MTK_ION_MM_HEAP_NAME "ion_mm_heap" /* ion_drv.c:812; symlink at ion_drv.c:780-781 */
#define MTK_ION_CLIENT_TOTAL_HEADER_FMT "%16.16s: %16.16s\n"  /* ion.c:773 */
#define MTK_ION_CLIENT_TOTAL_FMT "%16.16s: %16zu\n"           /* ion.c:777 */

#endif /* MTK_GRAPHICS_MEMTRACK_H */
