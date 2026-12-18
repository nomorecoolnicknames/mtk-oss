// SPDX-License-Identifier: Apache-2.0
/*
 * Android sync and sw_sync ioctls used by the display composer.
 * Transcribed from drivers/staging/android/uapi/sync.h and sw_sync.h.
 */
#pragma once

#include <stdint.h>
#include <sys/ioctl.h>

/* sync.h:23-27 */
struct sync_merge_data {
    int32_t fd2;
    char name[32];
    int32_t fence;
};

/* sync.h:57-63; SYNC_IOC_* at :65-95 */
struct sync_fence_info_data {
    uint32_t len;
    char name[32];
    int32_t status;
    uint8_t pt_info[0];
};

/* sync.h:38-46 */
struct sync_pt_info {
    uint32_t len;
    char obj_name[32];
    char driver_name[32];
    int32_t status;
    uint64_t timestamp_ns;
    uint8_t driver_data[0];
};

#define SYNC_IOC_MAGIC '>'
#define SYNC_IOC_WAIT _IOW(SYNC_IOC_MAGIC, 0, int32_t)
#define SYNC_IOC_MERGE _IOWR(SYNC_IOC_MAGIC, 1, struct sync_merge_data)
#define SYNC_IOC_FENCE_INFO _IOWR(SYNC_IOC_MAGIC, 2, struct sync_fence_info_data)

/* sw_sync.h:20-30 */
struct sw_sync_create_fence_data {
    uint32_t value;
    char name[32];
    int32_t fence;
};

#define SW_SYNC_IOC_MAGIC 'W'
#define SW_SYNC_IOC_CREATE_FENCE _IOWR(SW_SYNC_IOC_MAGIC, 0, struct sw_sync_create_fence_data)
#define SW_SYNC_IOC_INC _IOW(SW_SYNC_IOC_MAGIC, 1, uint32_t)

/* sw_sync.c:248-250 registers misc device "sw_sync" */
#define HWC_SW_SYNC_DEVICE "/dev/sw_sync"
