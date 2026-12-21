// SPDX-License-Identifier: Apache-2.0
#ifndef MTK_GRAPHICS_GED_H
#define MTK_GRAPHICS_GED_H

/*
 * GED bridge ABI of the MediaTek 4.4 kernel (MT6757).
 * Line references are to the pristine kernel drop (pro7s-kernel-4.4-base):
 *   drivers/misc/mediatek/gpu/ged/include/ged_bridge.h
 *   drivers/misc/mediatek/gpu/ged/src/ged_main.c
 *
 * Differences from the MT6735 3.18 ABI (platform/mt6735-k3.18/graphics_ged.h):
 *  - The device path (/proc/ged), magic ('g'), struct layout and command
 *    ids 0-8 are unchanged.
 *  - The MT6757 kernel adds GED_BRIDGE_COMMAND_EVENT_NOTIFY (id 9) at
 *    ged_bridge.h:58; the MT6735 header stops at id 8 (DVFS_UM_RETURN).
 */

#include <linux/ioctl.h>
#include <stdint.h>

#define GED_DRIVER_DEVICE_NAME "ged"                          // ged_main.c:41
#define GED_PROC_DEVICE_PATH "/proc/" GED_DRIVER_DEVICE_NAME  // ged_main.c:352
#define GED_PROC_CMDLINE_FMT "/proc/%d/cmdline"
#define GED_MAGIC 'g'                                         // ged_bridge.h:36

/* ged_bridge.h:22-30; 32-bit layout same as MT6735. */
struct ged_bridge_package {
    uint32_t func;
    int32_t size;
    void* in;
    int32_t in_size;
    void* out;
    int32_t out_size;
};

#define GED_IOWR(index) _IOWR(GED_MAGIC, index, struct ged_bridge_package)  // ged_bridge.h:41

/* Command ids: ged_bridge.h:48-59. Ids 0-8 same as MT6735; id 9 is new. */
#define GED_CMD_LOG_BUF_GET 0
#define GED_CMD_LOG_BUF_WRITE 1
#define GED_CMD_LOG_BUF_RESET 2
#define GED_CMD_BOOST_GPU_FREQ 3
#define GED_CMD_MONITOR_3D_FENCE 4
#define GED_CMD_QUERY_INFO 5
#define GED_CMD_NOTIFY_VSYNC 6
#define GED_CMD_DVFS_PROBE 7
#define GED_CMD_DVFS_UM_RETURN 8
#define GED_CMD_EVENT_NOTIFY 9  /* ged_bridge.h:58, MT6757 only */

#define GED_IO_LOG_BUF_GET GED_IOWR(GED_CMD_LOG_BUF_GET)
#define GED_IO_LOG_BUF_WRITE GED_IOWR(GED_CMD_LOG_BUF_WRITE)
#define GED_IO_LOG_BUF_RESET GED_IOWR(GED_CMD_LOG_BUF_RESET)
#define GED_IO_QUERY_INFO GED_IOWR(GED_CMD_QUERY_INFO)
#define GED_IO_DVFS_PROBE GED_IOWR(GED_CMD_DVFS_PROBE)
#define GED_IO_EVENT_NOTIFY GED_IOWR(GED_CMD_EVENT_NOTIFY)  /* MT6757 only */

/* Error values: same as MT6735 (ged/include/ged_error.h). */
#define GED_OK 0
#define GED_ERROR_FAIL 1
#define GED_ERROR_OOM 2
#define GED_ERROR_OUT_OF_FD 3
#define GED_ERROR_FAIL_WITH_LIMIT 4
#define GED_ERROR_TIMEOUT 5
#define GED_ERROR_CMD_NOT_PROCESSED 6
#define GED_ERROR_INVALID_PARAMS 7

#define GED_LOG_BUF_NAME_LENGTH 64
#define GED_BRIDGE_IN_LOGBUF_SIZE 320

#endif /* MTK_GRAPHICS_GED_H */
