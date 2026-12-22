// SPDX-License-Identifier: Apache-2.0
#ifndef MTK_GRAPHICS_GED_H
#define MTK_GRAPHICS_GED_H

/*
 * GED bridge ABI of the MediaTek 3.18 kernel.
 * Line references are to the kernel tree of the reference phone.
 */

#include <linux/ioctl.h>
#include <stdint.h>

#define GED_DRIVER_DEVICE_NAME "ged"                          // ged/src/ged_main.c:41
#define GED_PROC_DEVICE_PATH "/proc/" GED_DRIVER_DEVICE_NAME  // ged/src/ged_main.c:320
#define GED_PROC_CMDLINE_FMT "/proc/%d/cmdline"               // fs/proc/base.c:2604
#define GED_MAGIC 'g'                                         // ged/include/ged_bridge.h:22

/* ged/include/ged_bridge.h:8-16; 32-bit layout in ged/src/ged_main.c:198-206. */
struct ged_bridge_package {
    uint32_t func;     // ui32FunctionID, ged_bridge.h:10
    int32_t size;      // i32Size, ged_bridge.h:11
    void* in;          // pvParamIn, ged_bridge.h:12
    int32_t in_size;   // i32InBufferSize, ged_bridge.h:13
    void* out;         // pvParamOut, ged_bridge.h:14
    int32_t out_size;  // i32OutBufferSize, ged_bridge.h:15
};

#define GED_IOWR(index) _IOWR(GED_MAGIC, index, struct ged_bridge_package)  // ged_bridge.h:27

/* Command ids: ged/include/ged_bridge.h:33-44. */
#define GED_CMD_LOG_BUF_GET 0
#define GED_CMD_LOG_BUF_WRITE 1
#define GED_CMD_LOG_BUF_RESET 2
#define GED_CMD_BOOST_GPU_FREQ 3
#define GED_CMD_MONITOR_3D_FENCE 4
#define GED_CMD_QUERY_INFO 5
#define GED_CMD_NOTIFY_VSYNC 6
#define GED_CMD_DVFS_PROBE 7
#define GED_CMD_DVFS_UM_RETURN 8

#define GED_IO_LOG_BUF_GET GED_IOWR(GED_CMD_LOG_BUF_GET)      // ged_bridge.h:46
#define GED_IO_LOG_BUF_WRITE GED_IOWR(GED_CMD_LOG_BUF_WRITE)  // ged_bridge.h:47
#define GED_IO_LOG_BUF_RESET GED_IOWR(GED_CMD_LOG_BUF_RESET)  // ged_bridge.h:48
#define GED_IO_QUERY_INFO GED_IOWR(GED_CMD_QUERY_INFO)        // ged_bridge.h:51
#define GED_IO_DVFS_PROBE GED_IOWR(GED_CMD_DVFS_PROBE)        // ged_bridge.h:53

/* Error values: ged/include/ged_error.h:4-14. */
#define GED_OK 0
#define GED_ERROR_FAIL 1
#define GED_ERROR_OOM 2
#define GED_ERROR_OUT_OF_FD 3
#define GED_ERROR_FAIL_WITH_LIMIT 4
#define GED_ERROR_TIMEOUT 5
#define GED_ERROR_CMD_NOT_PROCESSED 6
#define GED_ERROR_INVALID_PARAMS 7

#define GED_LOG_BUF_NAME_LENGTH 64     // ged/include/ged_log.h:12
#define GED_BRIDGE_IN_LOGBUF_SIZE 320  // ged/include/ged_bridge.h:78

/* Largest info value the stock libged accepts in ged_query_info: 17
 * (0x11). Evidence: CT07 stock libged.so ged_query_info .text:0x247c
 * compares r1 against #17 (movle/movgt) and rejects above it with
 * GED_ERROR_INVALID_PARAMS. For context, the 3.18 kernel enum ends at
 * GED_LATEST_START (0x11) with GED_UNDEFINED = 0x12
 * (ged/include/ged_type.h:16-38). */
#define MTK_GED_QUERY_INFO_MAX 0x11

/* Bridge input/output shapes: ged/include/ged_bridge.h:61-102,152-162. */
struct ged_bridge_in_logbufget {
    char name[GED_LOG_BUF_NAME_LENGTH];
};
struct ged_bridge_out_logbufget {
    int32_t error;
    uint32_t handle;
};
struct ged_bridge_in_logbufwrite {
    uint32_t handle;
    int32_t attrs;
    char text[GED_BRIDGE_IN_LOGBUF_SIZE];
};
struct ged_bridge_out_error {
    int32_t error;
};
struct ged_bridge_in_logbufreset {
    uint32_t handle;
};
struct ged_bridge_in_query_info {
    int32_t type;
};
struct ged_bridge_out_query_info {
    uint32_t retrieve;  // unsigned long in the kernel; a 32-bit caller passes 4 bytes
};
struct ged_bridge_in_dvfs_probe {
    int32_t pid;
};

#endif /* MTK_GRAPHICS_GED_H */
