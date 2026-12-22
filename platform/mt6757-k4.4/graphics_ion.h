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

/* Custom command selector: mtk/ion_drv.h:24-28. MT6757 adds
 * ION_CMD_MULTIMEDIA_SEC (2); the 32-bit compat translation
 * (compat_ion.c, compat_get_ion_custom_data) converts only SYSTEM and
 * MULTIMEDIA, any other cmd reaches _ion_ioctl (mtk/ion_drv.c:536-552)
 * untranslated and falls through its switch, answering 0. */
#define ION_CMD_SYSTEM 0
#define ION_CMD_MULTIMEDIA 1
#define ION_CMD_MULTIMEDIA_SEC 2

/* Multimedia sub-commands: mtk/ion_drv.h:30-37. MT6757 adds
 * ION_MM_CONFIG_BUFFER_EXT (5). */
#define ION_MM_CONFIG_BUFFER 0
#define ION_MM_SET_DEBUG_INFO 1
#define ION_MM_GET_DEBUG_INFO 2
#define ION_MM_SET_SF_BUF_INFO 3
#define ION_MM_GET_SF_BUF_INFO 4
#define ION_MM_CONFIG_BUFFER_EXT 5

/* System sub-commands: mtk/ion_drv.h:39-46; same numbers as MT6735. */
#define ION_SYS_CACHE_SYNC 0
#define ION_SYS_GET_PHYS 1
#define ION_SYS_GET_CLIENT 2
#define ION_SYS_SET_HANDLE_BACKTRACE 3
#define ION_SYS_SET_CLIENT_NAME 4
#define ION_SYS_DMA_OP 5

/* Cache sync types: mtk/ion_drv.h:48-58; same as MT6735. */
#define ION_CACHE_CLEAN_BY_RANGE 0
#define ION_CACHE_INVALID_BY_RANGE 1
#define ION_CACHE_FLUSH_BY_RANGE 2
#define ION_CACHE_CLEAN_BY_RANGE_USE_VA 3
#define ION_CACHE_INVALID_BY_RANGE_USE_VA 4
#define ION_CACHE_FLUSH_BY_RANGE_USE_VA 5
#define ION_CACHE_CLEAN_ALL 6
#define ION_CACHE_INVALID_ALL 7
#define ION_CACHE_FLUSH_ALL 8

/* DMA operation types: mtk/ion_drv.h:80-88. MT6757 inserts
 * ION_DMA_FLUSH_BY_RANGE (4) and ION_DMA_FLUSH_BY_RANGE_USE_VA (5), so
 * ION_DMA_CACHE_FLUSH_ALL is 6 here, not 4 as on MT6735. The Pro 7s stock
 * libion_mtk.so agrees: ion_cache_sync_flush_all stores sys_cmd=5 at
 * offset 0 and dma_type=6 at offset 16 (.text:0xdc2-0xdc8). */
#define ION_DMA_MAP_AREA 0
#define ION_DMA_UNMAP_AREA 1
#define ION_DMA_MAP_AREA_VA 2
#define ION_DMA_UNMAP_AREA_VA 3
#define ION_DMA_FLUSH_BY_RANGE 4
#define ION_DMA_FLUSH_BY_RANGE_USE_VA 5
#define ION_DMA_CACHE_FLUSH_ALL 6

/* DMA directions: mtk/ion_drv.h:90-94; same as MT6735. */
#define ION_DMA_FROM_DEVICE 0
#define ION_DMA_TO_DEVICE 1
#define ION_DMA_BIDIRECTIONAL 2

#define ION_MM_DBG_NAME_LEN 16     // mtk/ion_drv.h:116
#define ION_MM_SF_BUF_INFO_LEN 16  // mtk/ion_drv.h:117

/* 32-bit parameter layouts: compat_ion.c:44-131. Field names match the
 * MT6735 header so the shared sources compile unchanged; the kernel names
 * are noted where they differ. */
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
        uint32_t get_client_param;                    // compat_ion.c:87 (struct with one uint)
        ion_sys_client_name_t client_name_param;      // compat_ion.c:88
        ion_sys_dma_param_t dma_param;                // compat_ion.c:89
    };
} ion_sys_data_t;

typedef struct ion_mm_buf_debug_info {
    ion_user_handle_t handle;            // compat_ion.c:107
    char dbg_name[ION_MM_DBG_NAME_LEN];  // compat_ion.c:110
    uint32_t value1;                     // compat_ion.c:111
    uint32_t value2;                     // compat_ion.c:112
    uint32_t value3;                     // compat_ion.c:113
    uint32_t value4;                     // compat_ion.c:114
} ion_mm_buf_debug_info_t;

typedef struct ion_mm_sf_buf_info {
    ion_user_handle_t handle;               // compat_ion.c:119
    uint32_t info[ION_MM_SF_BUF_INFO_LEN];  // compat_ion.c:122
} ion_mm_sf_buf_info_t;

typedef struct ion_mm_data {
    uint32_t mm_cmd;  // compat_ion.c:126
    union {
        struct {
            ion_user_handle_t handle;    // compat_ion.c:95
            int32_t eModuleID;           // compat_ion.c:98 (kernel: module_id)
            uint32_t security;           // compat_ion.c:99
            uint32_t coherent;           // compat_ion.c:100
            /* MT6757 extends the parameter with the reserved IOVA range
             * (compat_ion.c:101-102); MT6735's layout stops at coherent. */
            uint32_t reserve_iova_start;  // compat_ion.c:101
            uint32_t reserve_iova_end;    // compat_ion.c:102
        } config_buffer_param;
        ion_mm_buf_debug_info_t buf_debug_info_param;  // compat_ion.c:129
        ion_mm_sf_buf_info_t sf_buf_info_param;        // compat_ion.c:130
    };
} ion_mm_data_t;

/* Error code returned by CONFIG_BUFFER after the MVA exists:
 * mtk/ion_drv.h:60-62. */
#define ION_ERROR_CONFIG_LOCKED 0x10000

/* The Pro 7s stock libion.so (system/lib/libion.so) predates the
 * legacy-ABI probe: unlike the MT6735 pairing it exports no
 * ion_is_legacy, and the differential run shows it never sends
 * ION_IOC_FREE(handle 0) on its own. */
#define ION_CLIENT_PROBES_LEGACY_ABI 0

/* The dma_type the Pro 7s stock libion_mtk sends for
 * ion_cache_sync_flush_all: the kernel's own value (kept a literal so the
 * test scripts can read it with awk). */
#define ION_DMA_CACHE_FLUSH_ALL_STOCK 6

/* ---- Emulator citations and policies ------------------------------------
 * The test emulator (components/graphics/tests/emu.c) prints these citation
 * strings in its log lines; they are lines of the Pro 7s 4.4 kernel
 * (drivers/staging/android/ion/, mtk/ for ion_drv.c and ion_mm_heap.c). */
#define ION_CITE_CACHE_SYNC_EINVAL  "ion_drv.c:134-137"   /* handle lookup fails in ion_sys_cache_sync */
#define ION_CITE_GET_PHYS_EINVAL    "ion_drv.c:473-476"   /* handle lookup fails in ION_SYS_GET_PHYS */
#define ION_CITE_GET_PHYS_EFAULT    "ion_mm_heap.c:403-405" /* module_id == -1: buffer not configured */
#define ION_CITE_DMA_OP_DROP        "ion_drv.c:497"       /* ION_SYS_DMA_OP case drops the return */
#define ION_CITE_SYS_CMD_EFAULT     "ion_drv.c:523-526"   /* unknown sys_cmd in ion_sys_ioctl */
#define ION_CITE_CUSTOM_NOCASE      "ion_drv.c:541"       /* switch (cmd) in _ion_ioctl, no default */
#define ION_CITE_CONFIG_EFAULT      "ion_mm_heap.c:947-949" /* CONFIG_BUFFER with handle 0 */
#define ION_CITE_CONFIG_EINVAL      "ion_mm_heap.c:864-867" /* CONFIG_BUFFER, handle lookup fails */
#define ION_CITE_CONFIG_NOTMM       "ion_mm_heap.c:941-944" /* CONFIG_BUFFER, not an mm/fb/sec heap: ret 0 */
#define ION_CITE_CONFIG_LOCKED      "ion_mm_heap.c:889-899" /* MVA set + sec/coherent change */
#define ION_CITE_SFINFO_EFAULT      "ion_mm_heap.c:1079, 1122" /* SF_BUF_INFO with handle 0 (SET, GET) */
#define ION_CITE_SFINFO_EINVAL      "ion_mm_heap.c:1050, 1094" /* SF_BUF_INFO, handle lookup fails (SET, GET) */
#define ION_CITE_MM_CMD_EFAULT      "ion_mm_heap.c:1126-1128" /* unknown mm_cmd in ion_mm_ioctl */
#define ION_CITE_ALLOC_LEN0         "ion.c:513-516"       /* ion_alloc: len == 0 */
#define ION_CITE_ALLOC_1G           "ion.c:519-522"       /* ion_alloc: len > 1 GiB */
#define ION_CITE_ALLOC_ENODEV       "ion.c:539-542"       /* ion_alloc: no heap matched */
#define ION_CITE_REQ_NOTTY          "compat_ion.c:827-829" /* unknown ioctl number: -ENOIOCTLCMD, ENOTTY via vfs_ioctl */

/* ION_MM_CONFIG_BUFFER, as on 3.18: once the MVA exists a security/coherent
 * change answers -ION_ERROR_CONFIG_LOCKED (ion_mm_heap.c:888-900 mm heap,
 * :914-926 fb heap). */
#define ION_MM_CONFIG_LOCKED_ON_RECONFIG 1
/* A negative module_id is only logged (ion_mm_heap.c:877-879). */
#define ION_MM_CONFIG_NEG_MODULE_EFAULT 0

#endif /* MTK_GRAPHICS_ION_H */
