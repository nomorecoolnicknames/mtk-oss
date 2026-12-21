// SPDX-License-Identifier: Apache-2.0
#ifndef MTK_GRAPHICS_ION_H
#define MTK_GRAPHICS_ION_H

/*
 * ION ABI for a 32-bit process on the MediaTek 4.9 arm64 kernel.
 * Line references are to the kernel tree:
 *   drivers/staging/android/uapi/ion.h
 *   drivers/staging/android/ion/compat_ion.c
 *   drivers/staging/android/ion/ion.c
 *   drivers/staging/android/ion/mtk/ion_drv.h
 *   drivers/staging/android/ion/mtk/ion_drv.c
 *   drivers/staging/android/ion/mtk/mtk_ion.h
 *   drivers/staging/android/ion/mtk/ion_mm_heap.c
 *   drivers/staging/android/ion/mtk/ion_fb_heap.c
 *
 * Porting note (3.18 -> 4.9): the MTK ion extensions moved from
 * drivers/staging/android/ion/mtk/ (same relative path, new citations below);
 * the generic uapi header stayed at drivers/staging/android/uapi/ion.h.
 */

#include <linux/ioctl.h>
#include <stdint.h>

typedef int32_t ion_user_handle_t;  // drivers/staging/android/uapi/ion.h:23

#define ION_DEVICE_PATH "/dev/ion"  /* misc device "ion", drivers/staging/android/ion/ion.c:1693-1698 (misc_register); uapi/ion.h:71 documents /dev/ion */

#define ION_IOC_MAGIC 'I'  // drivers/staging/android/uapi/ion.h:161 (3.18: :130)

/* 32-bit layouts: drivers/staging/android/ion/compat_ion.c:27-42 and
 * uapi/ion.h:87-129. Layouts unchanged from 3.18. */
struct ion_allocation_data {
    uint32_t len;           // compat_ion.c:28 (compat_size_t)
    uint32_t align;         // compat_ion.c:29
    uint32_t heap_id_mask;  // compat_ion.c:30
    uint32_t flags;         // compat_ion.c:31
    int32_t handle;         // compat_ion.c:32
};
struct ion_fd_data {
    int32_t handle;  // uapi/ion.h:105-108 (two ints: identical in 32/64-bit, so compat forwards these ioctls directly, compat_ion.c:1036-1041)
    int32_t fd;
};
struct ion_handle_data {
    int32_t handle;  // compat_ion.c:40-42
};
struct ion_custom_data {
    uint32_t cmd;  // compat_ion.c:36
    uint32_t arg;  // compat_ion.c:37 (compat_ulong_t)
};

/* Ioctl numbers: uapi/ion.h:169-225 and compat_ion.c:183-188, :956-1046
 * (compat dispatch). Numbers unchanged from 3.18. */
#define ION_IOC_ALLOC _IOWR(ION_IOC_MAGIC, 0, struct ion_allocation_data)   /* uapi/ion.h:169-170; compat_ion.c:183-184 */
#define ION_IOC_FREE _IOWR(ION_IOC_MAGIC, 1, struct ion_handle_data)        /* uapi/ion.h:177; compat_ion.c:185-186 */
#define ION_IOC_MAP _IOWR(ION_IOC_MAGIC, 2, struct ion_fd_data)             /* uapi/ion.h:187 */
#define ION_IOC_SHARE _IOWR(ION_IOC_MAGIC, 4, struct ion_fd_data)           /* uapi/ion.h:198 */
#define ION_IOC_IMPORT _IOWR(ION_IOC_MAGIC, 5, struct ion_fd_data)          /* uapi/ion.h:207 */
#define ION_IOC_CUSTOM _IOWR(ION_IOC_MAGIC, 6, struct ion_custom_data)      /* uapi/ion.h:225; compat_ion.c:187-188 */
#define ION_IOC_SYNC _IOWR(ION_IOC_MAGIC, 7, struct ion_fd_data)            /* uapi/ion.h:217 */

/* Heap ids and masks: enum ion_heap_type at uapi/ion.h:37-47
 * (SYSTEM=0, SYSTEM_CONTIG=1, CARVEOUT=2, CHUNK=3, DMA=4, CUSTOM=5) and the
 * MTK extension enum mtk_ion_heap_type at mtk/mtk_ion.h:15-23 with masks at
 * mtk/mtk_ion.h:25-30. Ids 1/10/11 and their masks are unchanged from 3.18;
 * ids 12-15 are new on 4.9. Heap table: mtk/ion_drv.c:799-863. */
#define ION_HEAP_ID_SYSTEM_CONTIG 1
#define ION_HEAP_ID_MULTIMEDIA 10
#define ION_HEAP_ID_FB 11
#define ION_HEAP_SYSTEM_CONTIG_MASK (1u << 1)  /* (1 << ION_HEAP_TYPE_SYSTEM_CONTIG), uapi/ion.h:39 */
#define ION_HEAP_MULTIMEDIA_MASK (1u << 10)    /* ION_HEAP_MULTIMEDIA_MASK, mtk_ion.h:25 */
#define ION_HEAP_FB_MASK (1u << 11)            /* ION_HEAP_FB_MASK, mtk_ion.h:26 */
/* New on k4.9 (mtk_ion.h:18-21, :27-30): */
#define ION_HEAP_ID_MULTIMEDIA_FOR_CAMERA 12
#define ION_HEAP_ID_MULTIMEDIA_SEC 13
#define ION_HEAP_ID_MULTIMEDIA_MAP_MVA 14
#define ION_HEAP_ID_MULTIMEDIA_PA2MVA 15
#define ION_HEAP_CAMERA_MASK (1u << 12)          /* ION_HEAP_CAMERA_MASK, mtk_ion.h:27 */
#define ION_HEAP_MULTIMEDIA_SEC_MASK (1u << 13)  /* mtk_ion.h:28 */
#define ION_HEAP_MULTIMEDIA_MAP_MVA_MASK (1u << 14) /* mtk_ion.h:29 */
#define ION_HEAP_MULTIMEDIA_PA2MVA_MASK (1u << 15)  /* mtk_ion.h:30 */

/* Heap names in the 4.9 platform heap table (mtk/ion_drv.c:799-863):
 * "ion_system_contig_heap" (:803, id 1), "ion_mm_heap" (:812, id 10),
 * "ion_mm_heap_for_camera" (:821, id 12), "ion_sec_heap" (:830, id 13),
 * "ion_mm_heap_for_va2mva" (:839, id 14), "ion_mm_heap_for_pa2mva" (:848,
 * id 15), "ion_carveout_heap" (:857, id 2). NOTE: the FB heap (id 11) is NOT
 * in the static table -- it is created at runtime by the fb driver via
 * ion_drv_create_FB_heap (mtk/ion_fb_heap.c:314), called from
 * video/mt6735/videox/mtkfb.c:2434 after register_framebuffer. */

/* Allocation flags: uapi/ion.h:60-66. Unchanged from 3.18. */
#define ION_FLAG_CACHED 1u
#define ION_FLAG_CACHED_NEEDS_SYNC 2u

/* Custom command selector: mtk/ion_drv.h:24-28. SYSTEM/MULTIMEDIA unchanged;
 * MULTIMEDIA_SEC is new on 4.9 but has no case in _ion_ioctl
 * (mtk/ion_drv.c:526-541), so it is not actually dispatched. */
#define ION_CMD_SYSTEM 0
#define ION_CMD_MULTIMEDIA 1
#define ION_CMD_MULTIMEDIA_SEC 2  /* mtk/ion_drv.h:27; new on k4.9, not dispatched (ion_drv.c:526-541) */

/* Multimedia sub-commands: mtk/ion_drv.h:30-44. Ids 0-4 unchanged from 3.18;
 * 5-9 are new on 4.9. Dispatched by ion_mm_ioctl
 * (mtk/ion_mm_heap.c:1169, cases at :1207-1426): CONFIG_BUFFER,
 * CONFIG_BUFFER_EXT, SET/GET_DEBUG_INFO, SET/GET_SF_BUF_INFO; ACQ/QRY_CACHE_POOL
 * and GET_IOVA/GET_IOVA_EXT have no case (ion_drv.h:39-41 notes the GET_IOVA
 * members exist only for compat_ion.c and are not implemented). */
#define ION_MM_CONFIG_BUFFER 0
#define ION_MM_SET_DEBUG_INFO 1
#define ION_MM_GET_DEBUG_INFO 2
#define ION_MM_SET_SF_BUF_INFO 3
#define ION_MM_GET_SF_BUF_INFO 4
#define ION_MM_CONFIG_BUFFER_EXT 5  /* mtk/ion_drv.h:36; new on k4.9 */
#define ION_MM_ACQ_CACHE_POOL 6     /* mtk/ion_drv.h:37; new on k4.9, not dispatched */
#define ION_MM_QRY_CACHE_POOL 7     /* mtk/ion_drv.h:38; new on k4.9, not dispatched */
#define ION_MM_GET_IOVA 8           /* mtk/ion_drv.h:42; new on k4.9, not implemented */
#define ION_MM_GET_IOVA_EXT 9       /* mtk/ion_drv.h:43; new on k4.9, not implemented */

/* System sub-commands: mtk/ion_drv.h:46-53. Values unchanged from 3.18.
 * Dispatched by ion_sys_ioctl (mtk/ion_drv.c:456-520, cases at :463-506):
 * CACHE_SYNC, GET_PHYS, GET_CLIENT, SET_CLIENT_NAME, DMA_OP; note
 * SET_HANDLE_BACKTRACE (3) has no case and returns -EFAULT (:507-511). */
#define ION_SYS_CACHE_SYNC 0
#define ION_SYS_GET_PHYS 1
#define ION_SYS_GET_CLIENT 2
#define ION_SYS_SET_HANDLE_BACKTRACE 3  /* not dispatched on k4.9 (ion_drv.c:462-511) */
#define ION_SYS_SET_CLIENT_NAME 4
#define ION_SYS_DMA_OP 5

/* Cache sync types: mtk/ion_drv.h:55-65. Unchanged from 3.18. */
#define ION_CACHE_CLEAN_BY_RANGE 0
#define ION_CACHE_INVALID_BY_RANGE 1
#define ION_CACHE_FLUSH_BY_RANGE 2
#define ION_CACHE_CLEAN_BY_RANGE_USE_VA 3
#define ION_CACHE_INVALID_BY_RANGE_USE_VA 4
#define ION_CACHE_FLUSH_BY_RANGE_USE_VA 5
#define ION_CACHE_CLEAN_ALL 6
#define ION_CACHE_INVALID_ALL 7
#define ION_CACHE_FLUSH_ALL 8

/* DMA operation types and directions: mtk/ion_drv.h:88-102.
 * VALUE CHANGED vs 3.18: ION_DMA_CACHE_FLUSH_ALL was 4 on 3.18; on 4.9 the
 * enum inserts ION_DMA_FLUSH_BY_RANGE (4) and ION_DMA_FLUSH_BY_RANGE_USE_VA
 * (5) before it, so CACHE_FLUSH_ALL is now 6 (ion_drv.h:93-95). Directions
 * unchanged. */
#define ION_DMA_MAP_AREA 0
#define ION_DMA_UNMAP_AREA 1
#define ION_DMA_MAP_AREA_VA 2
#define ION_DMA_UNMAP_AREA_VA 3
#define ION_DMA_FLUSH_BY_RANGE 4          /* ion_drv.h:93; new on k4.9 (3.18: this slot was CACHE_FLUSH_ALL) */
#define ION_DMA_FLUSH_BY_RANGE_USE_VA 5   /* ion_drv.h:94; new on k4.9 */
#define ION_DMA_CACHE_FLUSH_ALL 6         /* ion_drv.h:95; 3.18: 4 */
#define ION_DMA_FROM_DEVICE 0
#define ION_DMA_TO_DEVICE 1
#define ION_DMA_BIDIRECTIONAL 2

/* VALUE CHANGED vs 3.18: ION_MM_DBG_NAME_LEN was 16 on 3.18; on 4.9 it is 48
 * (mtk/ion_drv.h:124). This widens ion_sys_client_name_t and
 * ion_mm_buf_debug_info_t below. ION_MM_SF_BUF_INFO_LEN is unchanged. */
#define ION_MM_DBG_NAME_LEN 48     /* mtk/ion_drv.h:124; 3.18: 16 */
#define ION_MM_SF_BUF_INFO_LEN 16  /* mtk/ion_drv.h:125 */

/* 32-bit parameter layouts: drivers/staging/android/ion/compat_ion.c.
 * The handle member is a union with a kernel pointer in the kernel structs
 * (mtk/ion_drv.h:78-226); the 32-bit layouts below mirror the compat_*
 * structs. */
typedef struct ion_sys_cache_sync_param {
    ion_user_handle_t handle;  // compat_ion.c:44-52
    void* va;                  // compat_ion.c:49
    uint32_t size;             // compat_ion.c:50
    uint32_t sync_type;        // compat_ion.c:51
} ion_sys_cache_sync_param_t;

typedef struct ion_sys_dma_param {
    ion_user_handle_t handle;  // compat_ion.c:63-72
    void* va;                  // compat_ion.c:68
    uint32_t size;             // compat_ion.c:69
    uint32_t dma_type;         // compat_ion.c:70
    uint32_t dma_dir;          // compat_ion.c:71
} ion_sys_dma_param_t;

typedef struct ion_sys_get_phys_param {
    ion_user_handle_t handle;  // compat_ion.c:54-61
    uint32_t phy_addr;         // compat_ion.c:59
    uint32_t len;              // compat_ion.c:60
} ion_sys_get_phys_param_t;

typedef struct ion_sys_client_name {
    char name[ION_MM_DBG_NAME_LEN];  // compat_ion.c:74-76; 3.18: name[16]
} ion_sys_client_name_t;

typedef struct ion_sys_data {
    uint32_t sys_cmd;  // compat_ion.c:82-91
    union {
        ion_sys_cache_sync_param_t cache_sync_param;  // compat_ion.c:85
        ion_sys_get_phys_param_t get_phys_param;      // compat_ion.c:86
        uint32_t get_client_param;                    /* compat_ion.c:78-80, :87 (struct compat_ion_sys_get_client_param { compat_uint_t client; }) */
        ion_sys_client_name_t client_name_param;      // compat_ion.c:88
        ion_sys_dma_param_t dma_param;                // compat_ion.c:89
    };
} ion_sys_data_t;

typedef struct ion_mm_buf_debug_info {
    ion_user_handle_t handle;            // compat_ion.c:105-115
    char dbg_name[ION_MM_DBG_NAME_LEN];  // compat_ion.c:110; 3.18: dbg_name[16] (struct was 36 bytes, now 68)
    uint32_t value1;                     // compat_ion.c:111
    uint32_t value2;                     // compat_ion.c:112
    uint32_t value3;                     // compat_ion.c:113
    uint32_t value4;                     // compat_ion.c:114
} ion_mm_buf_debug_info_t;

typedef struct ion_mm_sf_buf_info {
    ion_user_handle_t handle;               // compat_ion.c:125-131
    uint32_t info[ION_MM_SF_BUF_INFO_LEN];  // compat_ion.c:130
} ion_mm_sf_buf_info_t;

typedef struct ion_mm_data {
    uint32_t mm_cmd;  // compat_ion.c:172-181
    union {
        /* LAYOUT CHANGED vs 3.18: the 3.18 config_buffer_param was
         * { handle, eModuleID, security, coherent } (16 bytes); on 4.9 it
         * gains reserve_iova_start/reserve_iova_end (24 bytes,
         * compat_ion.c:93-103; native struct mtk/ion_drv.h:163-173). The
         * field keeps its 3.18 name eModuleID (kernel name: module_id,
         * compat_ion.c:98). */
        struct {
            ion_user_handle_t handle;  // compat_ion.c:95
            int32_t eModuleID;         // compat_ion.c:98 (kernel: module_id)
            uint32_t security;         // compat_ion.c:99
            uint32_t coherent;         // compat_ion.c:100
            uint32_t reserve_iova_start; /* compat_ion.c:101; new on k4.9 */
            uint32_t reserve_iova_end;   /* compat_ion.c:102; new on k4.9 */
        } config_buffer_param;
        ion_mm_buf_debug_info_t buf_debug_info_param;  // compat_ion.c:176
        ion_mm_sf_buf_info_t sf_buf_info_param;        // compat_ion.c:177
        /* New union members on k4.9 (compat_ion.c:178-179): */
        struct {
            uint32_t len;           /* compat_ion.c:117-123 (compat_ion_mm_pool_info) */
            uint32_t align;
            uint32_t heap_id_mask;
            uint32_t flags;
            int32_t ret;
        } pool_info_param;
        struct {
            ion_user_handle_t handle;     /* compat_ion.c:158-170 (compat_ion_mm_get_iova_param, __packed) */
            uint32_t module_id;
            uint32_t security;
            uint32_t coherent;
            uint32_t reserve_iova_start;
            uint32_t reserve_iova_end;
            uint64_t phy_addr;
            uint32_t len;
        } get_phys_param;
    };
} ion_mm_data_t;

/* Error code returned by CONFIG_BUFFER after the MVA exists:
 * mtk/ion_drv.h:67-69. Unchanged from 3.18. */
#define ION_ERROR_CONFIG_LOCKED 0x10000

#endif /* MTK_GRAPHICS_ION_H */
