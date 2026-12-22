// SPDX-License-Identifier: Apache-2.0
#ifndef MTK_GRAPHICS_GED_H
#define MTK_GRAPHICS_GED_H

/*
 * GED bridge ABI of the MediaTek 4.9 kernel.
 * Line references are to the kernel tree:
 *   drivers/misc/mediatek/gpu/ged/src/ged_main.c
 *   drivers/misc/mediatek/gpu/ged/include/ged_bridge_id.h
 *   drivers/misc/mediatek/gpu/ged/include/ged_type.h
 *   fs/proc/base.c
 *
 * Porting note (3.18 -> 4.9): the 3.18 header cited ged/include/ged_bridge.h
 * for everything; on 4.9 that header only declares the bridge functions and
 * the package struct, command ids, ioctl macros and bridge IN/OUT shapes
 * moved to ged/include/ged_bridge_id.h, and the error/info enums to
 * ged/include/ged_type.h. GED is built on this kernel line
 * (drivers/misc/mediatek/Makefile: obj-$(CONFIG_MTK_GPU_SUPPORT) += gpu/,
 * gpu/Makefile: obj-y += ged/; CONFIG_MTK_GPU_SUPPORT=y).
 */

#include <linux/ioctl.h>
#include <stdint.h>

#define GED_DRIVER_DEVICE_NAME "ged"                          // ged_main.c:49 (3.18: ged_main.c:41)
#define GED_PROC_DEVICE_PATH "/proc/" GED_DRIVER_DEVICE_NAME  // proc_create at ged_main.c:364 (mode 0644; 3.18: :320)
#define GED_PROC_CMDLINE_FMT "/proc/%d/cmdline"               // fs/proc/base.c:202 (proc_pid_cmdline_read), :401-402 (ops)
#define GED_MAGIC 'g'                                         // ged_bridge_id.h:32 (3.18: ged_bridge.h:22)

/* ged_bridge_id.h:19-26; 32-bit layout mirrored by GED_BRIDGE_PACKAGE_32 in
 * ged_main.c:247-255 (ged_ioctl_compat, :245-282). Field layout unchanged
 * from 3.18. */
struct ged_bridge_package {
    uint32_t func;     // ui32FunctionID, ged_bridge_id.h:20
    int32_t size;      // i32Size, ged_bridge_id.h:21
    void* in;          // pvParamIn, ged_bridge_id.h:22
    int32_t in_size;   // i32InBufferSize, ged_bridge_id.h:23
    void* out;         // pvParamOut, ged_bridge_id.h:24
    int32_t out_size;  // i32OutBufferSize, ged_bridge_id.h:25
};

#define GED_IOWR(index) _IOWR(GED_MAGIC, index, struct ged_bridge_package)  // ged_bridge_id.h:37 (3.18: ged_bridge.h:27)

/* Command ids: ged_bridge_id.h:43-64. Ids 0-8 are unchanged from 3.18;
 * 9-12 and 100-105 are new on 4.9. Dispatch: ged_dispatch switch at
 * ged_main.c:153-200 -- note that WAIT_HW_VSYNC (10), QUERY_TARGET_FPS (11),
 * VSYNC_WAIT (12) and TARGET_FPS (104) have NO case there and are rejected
 * as "Unknown Bridge ID" (ged_main.c:201). */
#define GED_CMD_LOG_BUF_GET 0
#define GED_CMD_LOG_BUF_WRITE 1
#define GED_CMD_LOG_BUF_RESET 2
#define GED_CMD_BOOST_GPU_FREQ 3
#define GED_CMD_MONITOR_3D_FENCE 4
#define GED_CMD_QUERY_INFO 5
#define GED_CMD_NOTIFY_VSYNC 6
#define GED_CMD_DVFS_PROBE 7
#define GED_CMD_DVFS_UM_RETURN 8
/* New on k4.9 (ged_bridge_id.h:53-63): */
#define GED_CMD_EVENT_NOTIFY 9
#define GED_CMD_WAIT_HW_VSYNC 10      /* not dispatched, see above */
#define GED_CMD_QUERY_TARGET_FPS 11   /* not dispatched, see above */
#define GED_CMD_VSYNC_WAIT 12         /* not dispatched, see above */
#define GED_CMD_GE_ALLOC 100
#define GED_CMD_GE_GET 101
#define GED_CMD_GE_SET 102
#define GED_CMD_GPU_TIMESTAMP 103
#define GED_CMD_TARGET_FPS 104        /* not dispatched, see above */
#define GED_CMD_GE_INFO 105

#define GED_IO_LOG_BUF_GET GED_IOWR(GED_CMD_LOG_BUF_GET)      // ged_bridge_id.h:66
#define GED_IO_LOG_BUF_WRITE GED_IOWR(GED_CMD_LOG_BUF_WRITE)  // ged_bridge_id.h:67
#define GED_IO_LOG_BUF_RESET GED_IOWR(GED_CMD_LOG_BUF_RESET)  // ged_bridge_id.h:68
#define GED_IO_QUERY_INFO GED_IOWR(GED_CMD_QUERY_INFO)        // ged_bridge_id.h:71
#define GED_IO_DVFS_PROBE GED_IOWR(GED_CMD_DVFS_PROBE)        // ged_bridge_id.h:73

/* Error values: ged_type.h:17-27. Values 0-7 unchanged from 3.18;
 * GED_ERROR_INTENTIONAL_BLOCK (8) is new on 4.9. */
#define GED_OK 0
#define GED_ERROR_FAIL 1
#define GED_ERROR_OOM 2
#define GED_ERROR_OUT_OF_FD 3
#define GED_ERROR_FAIL_WITH_LIMIT 4
#define GED_ERROR_TIMEOUT 5
#define GED_ERROR_CMD_NOT_PROCESSED 6
#define GED_ERROR_INVALID_PARAMS 7
#define GED_ERROR_INTENTIONAL_BLOCK 8  // ged_type.h:26; new on k4.9

#define GED_LOG_BUF_NAME_LENGTH 64     // ged_bridge_id.h:90 (3.18: ged_log.h:12)
#define GED_BRIDGE_IN_LOGBUF_SIZE 320  // ged_type.h:103 (3.18: ged_bridge.h:78)

/* Largest info value the stock libged accepts in ged_query_info: 17
 * (0x11), above it GED_ERROR_INVALID_PARAMS. Evidence: M5c stock libged.so
 * ged_query_info .text:0x247c; its .text is byte-identical to the CT07 one. */
#define MTK_GED_QUERY_INFO_MAX 0x11

/* Bridge input/output shapes: ged_bridge_id.h:93-199. The dispatch copies
 * i32InBufferSize/i32OutBufferSize bytes and requires them to be at least
 * sizeof() the kernel struct (SET_FUNC_AND_CHECK, ged_main.c:140-148). */
struct ged_bridge_in_logbufget {
    char name[GED_LOG_BUF_NAME_LENGTH];   // ged_bridge_id.h:93-95
};
struct ged_bridge_out_logbufget {
    int32_t error;                        // GED_ERROR eError, ged_bridge_id.h:99-102
    uint32_t handle;                      // GED_LOG_BUF_HANDLE (unsigned int, ged_type.h:41)
};
struct ged_bridge_in_logbufwrite {
    uint32_t handle;                      // ged_bridge_id.h:109-113
    int32_t attrs;
    char text[GED_BRIDGE_IN_LOGBUF_SIZE];
};
struct ged_bridge_out_error {
    int32_t error;                        // pattern of GED_BRIDGE_OUT_*, e.g. ged_bridge_id.h:116-118
};
struct ged_bridge_in_logbufreset {
    uint32_t handle;                      // ged_bridge_id.h:125-127
};
struct ged_bridge_in_query_info {
    int32_t type;                         // GED_INFO eType, ged_bridge_id.h:167-169
};
/* LAYOUT CHANGED vs 3.18: retrieve is uint64_t on 4.9
 * (ged_bridge_id.h:173-175); the 3.18 header carried uint32_t with a note
 * that a 32-bit caller passed 4 bytes. The 4.9 dispatch requires the out
 * buffer to be at least 8 bytes (SET_FUNC_AND_CHECK, ged_main.c:140-148). */
struct ged_bridge_out_query_info {
    uint64_t retrieve;                    // ged_bridge_id.h:174; 3.18: uint32_t
};
struct ged_bridge_in_dvfs_probe {
    int32_t pid;                          // ged_bridge_id.h:197-199
};

#endif /* MTK_GRAPHICS_GED_H */
