// SPDX-License-Identifier: Apache-2.0
/*
 * Android sync and sw_sync ioctls used by the display composer.
 *
 * 4.9 kernel line: the sync framework moved out of drivers/staging/android
 * (3.18) into drivers/dma-buf/ with its uapi in include/uapi/linux/
 * sync_file.h (CONFIG_SYNC_FILE=y, CONFIG_SW_SYNC=y,
 * arch/arm64/configs/m5c_defconfig:3298-3299). CONFIG_MTK_SYNC=y
 * (m5c_defconfig:1369) additionally builds drivers/misc/mediatek/sync/
 * mtk_sync.c, but that driver is a kernel-internal timeline/fence API
 * (struct fence_data at drivers/misc/mediatek/sync/mtk_sync.h:37-41 and
 * fence_create() at :90, used by the display driver at
 * drivers/misc/mediatek/video/mt6735/videox/mtk_disp_mgr.c:635); it
 * registers no userspace node, so the userspace fence ABI below is the
 * dma-buf sync_file one.
 *
 * Two ABI generations are served on a fence fd by this tree:
 *  - the native 4.9 ABI: SYNC_IOC_MERGE (nr 3) and SYNC_IOC_FILE_INFO
 *    (nr 4), include/uapi/linux/sync_file.h:85 and :95, dispatched at
 *    drivers/dma-buf/sync_file.c:627-631;
 *  - a vendor "legacy" re-serve of the 3.18 staging numbers nr 0/1/2
 *    (drivers/dma-buf/sync_file.c:468-472, cases at :634-641). Upstream
 *    4.9 burned opcodes 0-2 (include/uapi/linux/sync_file.h:72-74) and
 *    waits on a fence with poll(2) instead of a WAIT ioctl
 *    (sync_file.c:650, .poll = sync_file_poll). The legacy MERGE struct
 *    (sync_merge_data_legacy, sync_file.c:474-478) puts name[] first,
 *    which matches NEITHER the native 4.9 struct nor the real 3.18
 *    staging layout (fd2 first, see the k3.18 header); treat the legacy
 *    numbers as vendor-specific and prefer the native ones.
 */
#pragma once

#include <stdint.h>
#include <sys/ioctl.h>

/* include/uapi/linux/sync_file.h:25-31 (native 4.9 layout).
 * 3.18 (drivers/staging/android/uapi/sync.h) had the same name with the
 * fields in a different order and no flags/pad: { int32_t fd2;
 * char name[32]; int32_t fence; }. All three 3.18 field names still
 * exist here, so existing users compile unchanged. */
struct sync_merge_data {
    char name[32];
    int32_t fd2;
    int32_t fence;
    uint32_t flags;
    uint32_t pad;
};

/* include/uapi/linux/sync_file.h:41-48 (new in 4.9; per-fence record
 * returned inside struct sync_file_info). */
struct sync_fence_info {
    char obj_name[32];
    char driver_name[32];
    int32_t status;
    uint32_t flags;
    uint64_t timestamp_ns;
};

/* include/uapi/linux/sync_file.h:59-67 (new in 4.9; replaces the 3.18
 * sync_fence_info_data/sync_pt_info pair, see below). */
struct sync_file_info {
    char name[32];
    int32_t status;
    uint32_t flags;
    uint32_t num_fences;
    uint32_t pad;
    uint64_t sync_fence_info; /* userspace pointer to struct sync_fence_info[] */
};

/* 3.18 names kept for source compatibility. Upstream 4.9 has no
 * sync_fence_info_data/sync_pt_info: FENCE_INFO (nr 2) was replaced by
 * SYNC_IOC_FILE_INFO (nr 4) with the structs above
 * (include/uapi/linux/sync_file.h:72-74, :95). This tree's vendor patch
 * re-serves nr 2 with exactly these 3.18 layouts as
 * sync_fence_info_data_legacy / sync_pt_info_legacy
 * (drivers/dma-buf/sync_file.c:480-492, handler :568-619), so the
 * definitions below remain usable on this kernel. */
struct sync_fence_info_data {
    uint32_t len;
    char name[32];
    int32_t status;
    uint8_t pt_info[0];
};

struct sync_pt_info {
    uint32_t len;
    char obj_name[32];
    char driver_name[32];
    int32_t status;
    uint64_t timestamp_ns;
    uint8_t driver_data[0];
};

#define SYNC_IOC_MAGIC '>'

/* Native 4.9 number: include/uapi/linux/sync_file.h:85.
 * 3.18: _IOWR('>', 1, struct sync_merge_data) with the fd2-first layout;
 * this tree also re-serves nr 1 as a vendor legacy call with a
 * name-first, no-flags struct (drivers/dma-buf/sync_file.c:469-470,
 * :474-478) that matches neither layout - do not use nr 1. */
#define SYNC_IOC_MERGE _IOWR(SYNC_IOC_MAGIC, 3, struct sync_merge_data)

/* New in 4.9: include/uapi/linux/sync_file.h:95; dispatched at
 * drivers/dma-buf/sync_file.c:630. Replaces 3.18 SYNC_IOC_FENCE_INFO. */
#define SYNC_IOC_FILE_INFO _IOWR(SYNC_IOC_MAGIC, 4, struct sync_file_info)

/* 3.18 names kept for source compatibility. Upstream 4.9 burned opcodes
 * 0-2 (include/uapi/linux/sync_file.h:72-74): there is no WAIT ioctl
 * (wait with poll(2) on the fence fd) and no FENCE_INFO. This tree's
 * vendor patch re-serves both numbers with the 3.18 semantics
 * (drivers/dma-buf/sync_file.c:468-472, cases :634-641), so the words
 * below are the ones this kernel actually answers; on a stock 4.9 they
 * would return -ENOTTY. */
#define SYNC_IOC_WAIT _IOW(SYNC_IOC_MAGIC, 0, int32_t)
#define SYNC_IOC_FENCE_INFO _IOWR(SYNC_IOC_MAGIC, 2, struct sync_fence_info_data)

/* drivers/dma-buf/sw_sync.c:58-62; layout unchanged from 3.18. */
struct sw_sync_create_fence_data {
    uint32_t value;
    char name[32];
    int32_t fence;
};

/* drivers/dma-buf/sw_sync.c:64-69; numbers unchanged from 3.18. */
#define SW_SYNC_IOC_MAGIC 'W'
#define SW_SYNC_IOC_CREATE_FENCE _IOWR(SW_SYNC_IOC_MAGIC, 0, struct sw_sync_create_fence_data)
#define SW_SYNC_IOC_INC _IOW(SW_SYNC_IOC_MAGIC, 1, uint32_t)

/* 3.18: "/dev/sw_sync", a misc device registered by
 * drivers/staging/android/sw_sync.c:248-250. On 4.9 sw_sync moved to
 * drivers/dma-buf/sw_sync.c and registers NO misc device: it is a
 * debugfs file only, "<debugfs>/sync/sw_sync" (sw_sync.c:37), created by
 * drivers/dma-buf/sync_debug.c:193 (debugfs_create_dir("sync")) and
 * :202-203 (debugfs_create_file_unsafe("sw_sync", ...)). With
 * CONFIG_DEBUG_FS=y (m5c_defconfig:3722) and debugfs mounted that is
 * /sys/kernel/debug/sync/sw_sync. */
#define HWC_SW_SYNC_DEVICE "/sys/kernel/debug/sync/sw_sync"
