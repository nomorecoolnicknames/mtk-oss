// SPDX-License-Identifier: Apache-2.0
#ifndef MTK_GRAPHICS_ION_H
#define MTK_GRAPHICS_ION_H

/*
 * ION ABI for a 32-bit process on the MediaTek 3.18 arm64 kernel.
 * Line references are to the kernel tree of the reference phone.
 */

#include <linux/ioctl.h>
#include <stdint.h>

typedef int32_t ion_user_handle_t;  // drivers/staging/android/uapi/ion.h:23

#define ION_DEVICE_PATH "/dev/ion"  // drivers/staging/android/uapi/ion.h:70

#define ION_IOC_MAGIC 'I'  // drivers/staging/android/uapi/ion.h:130

/* 32-bit layouts: compat_ion.c:26-37 and uapi/ion.h:86-128. */
struct ion_allocation_data {
    uint32_t len;           // compat_ion.c:27
    uint32_t align;         // compat_ion.c:28
    uint32_t heap_id_mask;  // compat_ion.c:29
    uint32_t flags;         // compat_ion.c:30
    int32_t handle;         // compat_ion.c:31
};
struct ion_fd_data {
    int32_t handle;  // uapi/ion.h:105
    int32_t fd;      // uapi/ion.h:106
};
struct ion_handle_data {
    int32_t handle;  // compat_ion.c:40
};
struct ion_custom_data {
    uint32_t cmd;  // compat_ion.c:35
    uint32_t arg;  // compat_ion.c:36
};

/* compat_ion.c:132-137 and uapi/ion.h:138-194; the numbers a 32-bit caller sends. */
#define ION_IOC_ALLOC _IOWR(ION_IOC_MAGIC, 0, struct ion_allocation_data)
#define ION_IOC_FREE _IOWR(ION_IOC_MAGIC, 1, struct ion_handle_data)
#define ION_IOC_MAP _IOWR(ION_IOC_MAGIC, 2, struct ion_fd_data)
#define ION_IOC_SHARE _IOWR(ION_IOC_MAGIC, 4, struct ion_fd_data)
#define ION_IOC_IMPORT _IOWR(ION_IOC_MAGIC, 5, struct ion_fd_data)
#define ION_IOC_CUSTOM _IOWR(ION_IOC_MAGIC, 6, struct ion_custom_data)
#define ION_IOC_SYNC _IOWR(ION_IOC_MAGIC, 7, struct ion_fd_data)

/* Heap ids and masks: uapi/ion.h:37-51, mtk/mtk_ion.h:19-25, ion_drv.c:617-649. */
#define ION_HEAP_ID_SYSTEM_CONTIG 1
#define ION_HEAP_ID_MULTIMEDIA 10
#define ION_HEAP_ID_FB 11
#define ION_HEAP_SYSTEM_CONTIG_MASK (1u << 1)
#define ION_HEAP_MULTIMEDIA_MASK (1u << 10)
#define ION_HEAP_FB_MASK (1u << 11)

/* Allocation flags: uapi/ion.h:59-65. */
#define ION_FLAG_CACHED 1u
#define ION_FLAG_CACHED_NEEDS_SYNC 2u

/* Custom command selector: mtk/ion_drv.h:11-14. */
#define ION_CMD_SYSTEM 0
#define ION_CMD_MULTIMEDIA 1

/* Multimedia sub-commands: mtk/ion_drv.h:16-22. */
#define ION_MM_CONFIG_BUFFER 0
#define ION_MM_SET_DEBUG_INFO 1
#define ION_MM_GET_DEBUG_INFO 2
#define ION_MM_SET_SF_BUF_INFO 3
#define ION_MM_GET_SF_BUF_INFO 4

/* System sub-commands: mtk/ion_drv.h:24-31. */
#define ION_SYS_CACHE_SYNC 0
#define ION_SYS_GET_PHYS 1
#define ION_SYS_GET_CLIENT 2
#define ION_SYS_SET_HANDLE_BACKTRACE 3
#define ION_SYS_SET_CLIENT_NAME 4
#define ION_SYS_DMA_OP 5

/* Cache sync types: mtk/ion_drv.h:33-43. */
#define ION_CACHE_CLEAN_BY_RANGE 0
#define ION_CACHE_INVALID_BY_RANGE 1
#define ION_CACHE_FLUSH_BY_RANGE 2
#define ION_CACHE_CLEAN_BY_RANGE_USE_VA 3
#define ION_CACHE_INVALID_BY_RANGE_USE_VA 4
#define ION_CACHE_FLUSH_BY_RANGE_USE_VA 5
#define ION_CACHE_CLEAN_ALL 6
#define ION_CACHE_INVALID_ALL 7
#define ION_CACHE_FLUSH_ALL 8

/* DMA operation types and directions: mtk/ion_drv.h:59-71. */
#define ION_DMA_MAP_AREA 0
#define ION_DMA_UNMAP_AREA 1
#define ION_DMA_MAP_AREA_VA 2
#define ION_DMA_UNMAP_AREA_VA 3
#define ION_DMA_CACHE_FLUSH_ALL 4
#define ION_DMA_FROM_DEVICE 0
#define ION_DMA_TO_DEVICE 1
#define ION_DMA_BIDIRECTIONAL 2

#define ION_MM_DBG_NAME_LEN 16     // mtk/ion_drv.h:93
#define ION_MM_SF_BUF_INFO_LEN 16  // mtk/ion_drv.h:94

/* 32-bit parameter layouts: compat_ion.c:44-130. */
typedef struct ion_sys_cache_sync_param {
    ion_user_handle_t handle;  // compat_ion.c:46
    void* va;                  // compat_ion.c:49
    uint32_t size;             // compat_ion.c:50
    uint32_t sync_type;        // compat_ion.c:51
} ion_sys_cache_sync_param_t;

typedef struct ion_sys_dma_param {
    ion_user_handle_t handle;  // compat_ion.c:65
    void* va;                  // compat_ion.c:68
    uint32_t size;             // compat_ion.c:69
    uint32_t dma_type;         // compat_ion.c:70
    uint32_t dma_dir;          // compat_ion.c:71
} ion_sys_dma_param_t;

typedef struct ion_sys_get_phys_param {
    ion_user_handle_t handle;  // compat_ion.c:56
    uint32_t phy_addr;         // compat_ion.c:59
    uint32_t len;              // compat_ion.c:60
} ion_sys_get_phys_param_t;

typedef struct ion_sys_client_name {
    char name[ION_MM_DBG_NAME_LEN];  // compat_ion.c:75
} ion_sys_client_name_t;

typedef struct ion_sys_data {
    uint32_t sys_cmd;  // compat_ion.c:83
    union {
        ion_sys_cache_sync_param_t cache_sync_param;  // compat_ion.c:85
        ion_sys_get_phys_param_t get_phys_param;      // compat_ion.c:86
        uint32_t get_client_param;                    // compat_ion.c:87
        ion_sys_client_name_t client_name_param;      // compat_ion.c:88
        ion_sys_dma_param_t dma_param;                // compat_ion.c:89
    };
} ion_sys_data_t;

typedef struct ion_mm_buf_debug_info {
    ion_user_handle_t handle;            // compat_ion.c:105
    char dbg_name[ION_MM_DBG_NAME_LEN];  // compat_ion.c:108
    uint32_t value1;                     // compat_ion.c:109
    uint32_t value2;                     // compat_ion.c:110
    uint32_t value3;                     // compat_ion.c:111
    uint32_t value4;                     // compat_ion.c:112
} ion_mm_buf_debug_info_t;

typedef struct ion_mm_sf_buf_info {
    ion_user_handle_t handle;               // compat_ion.c:117
    uint32_t info[ION_MM_SF_BUF_INFO_LEN];  // compat_ion.c:120
} ion_mm_sf_buf_info_t;

typedef struct ion_mm_data {
    uint32_t mm_cmd;  // compat_ion.c:124
    union {
        struct {
            ion_user_handle_t handle;  // compat_ion.c:95
            int32_t eModuleID;         // compat_ion.c:98
            uint32_t security;         // compat_ion.c:99
            uint32_t coherent;         // compat_ion.c:100
        } config_buffer_param;
        ion_mm_buf_debug_info_t buf_debug_info_param;  // compat_ion.c:127
        ion_mm_sf_buf_info_t sf_buf_info_param;        // compat_ion.c:128
    };
} ion_mm_data_t;

/* Error code returned by CONFIG_BUFFER after the MVA exists: mtk/ion_drv.h:45-47. */
#define ION_ERROR_CONFIG_LOCKED 0x10000

#endif /* MTK_GRAPHICS_ION_H */
