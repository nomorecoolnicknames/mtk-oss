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

#define GED_LOG_BUF_NAME_LENGTH 64     // ged_log.h:25
#define GED_BRIDGE_IN_LOGBUF_SIZE 320  // ged_bridge.h:94

/* Largest info value the stock libged accepts in ged_query_info: 19
 * (0x13). Evidence: Pro 7s stock libged.so ged_query_info .text:0x2870
 * compares r1 against #19 (movle/movgt) and rejects above it with
 * GED_ERROR_INVALID_PARAMS; the live probe confirms 0x13 is answered with
 * the ioctl result. For context, the 4.4 kernel enum ends at GED_FPS
 * (0x12) with GED_UNDEFINED = 0x13 (ged_type.h:29-52), and the kernel
 * answers any info value (default 0, ged_dvfs.c ged_query_info). */
#define MTK_GED_QUERY_INFO_MAX 0x13

/* Bridge input/output shapes: ged_bridge.h:77-244. Field names match the
 * MT6735 header so the shared sources compile unchanged; the kernel member
 * names are noted where they differ. GED_LOG_BUF_HANDLE is unsigned int
 * (ged_type.h:21), GED_ERROR an enum (ged_error.h:17-28). */
struct ged_bridge_in_logbufget {
    char name[GED_LOG_BUF_NAME_LENGTH];  // acName, ged_bridge.h:79
};
struct ged_bridge_out_logbufget {
    int32_t error;    // eError, ged_bridge.h:86
    uint32_t handle;  // hLogBuf, ged_bridge.h:87
};
struct ged_bridge_in_logbufwrite {
    uint32_t handle;                    // hLogBuf, ged_bridge.h:99
    int32_t attrs;                      // attrs, ged_bridge.h:100
    char text[GED_BRIDGE_IN_LOGBUF_SIZE];  // acLogBuf, ged_bridge.h:101
};
struct ged_bridge_out_error {
    int32_t error;    // eError, ged_bridge.h:107
};
struct ged_bridge_in_logbufreset {
    uint32_t handle;  // hLogBuf, ged_bridge.h:117
};
struct ged_bridge_in_query_info {
    int32_t type;     // eType, ged_bridge.h:170
};
struct ged_bridge_out_query_info {
    uint32_t retrieve;  // unsigned long in the kernel, ged_bridge.h:177; a 32-bit caller passes 4 bytes
};
struct ged_bridge_in_dvfs_probe {
    int32_t pid;      // pid, ged_bridge.h:203
};

/* MT6757 only: EVENT_NOTIFY shapes (ged_bridge.h:234-244). */
struct ged_bridge_in_event_notify {
    int32_t event;  // GED_DVFS_VSYNC_OFFSET_SWITCH_CMD eEvent, ged_bridge.h:236
    uint8_t sw;     // bool bSwitch, ged_bridge.h:237
};

#endif /* MTK_GRAPHICS_GED_H */
