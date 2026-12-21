// SPDX-License-Identifier: Apache-2.0
#ifndef MTK_GRAPHICS_ION_H
#define MTK_GRAPHICS_ION_H

/*
 * ION ABI for a 32-bit process on the MediaTek 4.4 arm64 kernel (MT6757).
 * Line references are to the pristine kernel drop (pro7s-kernel-4.4-base):
 *   drivers/staging/android/uapi/ion.h
 *   drivers/staging/android/ion/compat_ion.c
 *   drivers/staging/android/ion/mtk/mtk_ion.h
 *
 * Differences from the MT6735 3.18 ABI (platform/mt6735-k3.18/graphics_ion.h):
 *  - The ioctl numbers, magic, device path and 32-bit struct layouts are
 *    unchanged.
 *  - The MT6757 kernel adds heap types 12 (MULTIMEDIA_FOR_CAMERA), 13
 *    (MULTIMEDIA_SEC) and 14 (MULTIMEDIA_MAP_MVA) at mtk_ion.h:22-24; the
 *    MT6735 header stops at 11 (FB).
 */

#include <linux/ioctl.h>
#include <stdint.h>

typedef int32_t ion_user_handle_t;  // uapi/ion.h:23

#define ION_DEVICE_PATH "/dev/ion"  // uapi/ion.h:70

#define ION_IOC_MAGIC 'I'  // uapi/ion.h:137

/* 32-bit layouts: compat_ion.c and uapi/ion.h:86-128. Same as MT6735. */
struct ion_allocation_data {
    uint32_t len;
    uint32_t align;
    uint32_t heap_id_mask;
    uint32_t flags;
    int32_t handle;
};
struct ion_fd_data {
    int32_t handle;  // uapi/ion.h:105
    int32_t fd;      // uapi/ion.h:106
};
struct ion_handle_data {
    int32_t handle;
};
struct ion_custom_data {
    uint32_t cmd;
    uint32_t arg;
};

/* uapi/ion.h:145-201; same numbers as MT6735. */
#define ION_IOC_ALLOC _IOWR(ION_IOC_MAGIC, 0, struct ion_allocation_data)
#define ION_IOC_FREE _IOWR(ION_IOC_MAGIC, 1, struct ion_handle_data)
#define ION_IOC_MAP _IOWR(ION_IOC_MAGIC, 2, struct ion_fd_data)
#define ION_IOC_SHARE _IOWR(ION_IOC_MAGIC, 4, struct ion_fd_data)
#define ION_IOC_IMPORT _IOWR(ION_IOC_MAGIC, 5, struct ion_fd_data)
#define ION_IOC_CUSTOM _IOWR(ION_IOC_MAGIC, 6, struct ion_custom_data)
#define ION_IOC_SYNC _IOWR(ION_IOC_MAGIC, 7, struct ion_fd_data)

/* Heap ids and masks: uapi/ion.h:37-51, mtk/mtk_ion.h:19-32.
 * MT6757 adds types 12-14 (CAMERA, SEC, MAP_MVA) at mtk_ion.h:22-24. */
#define ION_HEAP_ID_SYSTEM_CONTIG 1
#define ION_HEAP_ID_MULTIMEDIA 10
#define ION_HEAP_ID_FB 11
#define ION_HEAP_ID_MULTIMEDIA_FOR_CAMERA 12  /* mtk_ion.h:22 */
#define ION_HEAP_ID_MULTIMEDIA_SEC 13         /* mtk_ion.h:23 */
#define ION_HEAP_ID_MULTIMEDIA_MAP_MVA 14     /* mtk_ion.h:24 */
#define ION_HEAP_SYSTEM_CONTIG_MASK (1u << 1)
#define ION_HEAP_MULTIMEDIA_MASK (1u << 10)
#define ION_HEAP_FB_MASK (1u << 11)
#define ION_HEAP_CAMERA_MASK (1u << 12)       /* mtk_ion.h:30 */
#define ION_HEAP_MULTIMEDIA_SEC_MASK (1u << 13) /* mtk_ion.h:31 */
#define ION_HEAP_MULTIMEDIA_MAP_MVA_MASK (1u << 14) /* mtk_ion.h:32 */

/* Allocation flags: uapi/ion.h:59-65. */
#define ION_FLAG_CACHED 1u
#define ION_FLAG_CACHED_NEEDS_SYNC 2u

#endif /* MTK_GRAPHICS_ION_H */
