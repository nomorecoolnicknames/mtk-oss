// SPDX-License-Identifier: Apache-2.0
#ifndef MTK_GRAPHICS_ION_H
#define MTK_GRAPHICS_ION_H

/*
 * ION ABI for a 32-bit process on the MediaTek 4.9 arm64 kernel.
 *
 * The struct layouts below are the ones the 32-bit stock blobs were built
 * against (the 2016 MTK userspace header), not the kernel's compat_*
 * structs: the two disagree on this kernel line (ION_MM_DBG_NAME_LEN 16 vs
 * 48, record_param present vs absent, 4- vs 6-field config_buffer_param),
 * and the emulator parses the blobs' ioctl buffers, so the userspace view
 * is the one declared here. The kernel compat view is kept in the comments
 * of each struct with its compat_ion.c citations. See
 * components/graphics/M5C-ION-FINDINGS.md for the evidence.
 *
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

/* VALUE CHANGED vs 3.18 in the KERNEL: ION_MM_DBG_NAME_LEN is 48 in the
 * kernel's own header (mtk/ion_drv.h:124) and in its compat structs
 * (compat_ion.c:74-76, :105-115). The 32-bit stock blobs were nevertheless
 * built against the 2016 userspace header, which keeps 16
 * (libion_mtk/include/ion_drv.h:114 in the stock device tree; corroborated by
 * libion_mtk.so!mt_ion_open strncpy'ing 15 bytes at .text:0xc50-0xc58). This
 * header declares the layout the blobs use, because the emulator parses their
 * ioctl buffers and the replacement must talk the same ABI; the kernel compat
 * view is kept in the comments of each struct. ION_MM_SF_BUF_INFO_LEN is
 * unchanged. */
#define ION_MM_DBG_NAME_LEN 16     /* userspace header; kernel compat: 48 (mtk/ion_drv.h:124) */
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
    char name[ION_MM_DBG_NAME_LEN];  /* userspace header; kernel compat name[48] (compat_ion.c:74-76) */
} ion_sys_client_name_t;

/* Userspace record param (stock userspace header ion_drv.h:125-139,
 * BACKTRACE_SIZE 10 at :20). The kernel compat struct has NO record_param
 * member (compat_ion.c:82-91) and ion_sys_ioctl has no case for sys_cmd 3
 * (ion_drv.c:507-511, "Invalid command" -EFAULT), but the blobs were built
 * with this member in the union, so it sets the union size: 88 bytes in
 * 32-bit, the largest member, giving ion_sys_data 4 + 88 = 92 (blob stack
 * canaries in eight functions, e.g. libion_mtk.so!mt_ion_open
 * sub sp,#100 / canary [sp,#92] at .text:0xc2a/0xc36). */
#define ION_BACKTRACE_SIZE 10
typedef struct ion_sys_record_param {
    int32_t group_id;
    int32_t pid;
    uint32_t action;
    uint32_t address_type;
    uint32_t address;
    uint32_t length;
    uint32_t backtrace[ION_BACKTRACE_SIZE];
    uint32_t backtrace_num;
    void* handle;   /* struct ion_handle* in the userspace header */
    void* client;   /* struct ion_client* */
    void* buffer;   /* struct ion_buffer* */
    void* file;     /* struct file* */
    int32_t fd;
} ion_sys_record_t;

typedef struct ion_sys_data {
    uint32_t sys_cmd;  // compat_ion.c:82-91
    union {
        ion_sys_cache_sync_param_t cache_sync_param;  // compat_ion.c:85
        ion_sys_get_phys_param_t get_phys_param;      // compat_ion.c:86
        uint32_t get_client_param;                    /* compat_ion.c:78-80, :87 (struct compat_ion_sys_get_client_param { compat_uint_t client; }) */
        ion_sys_client_name_t client_name_param;      // compat_ion.c:88
        ion_sys_record_t record_param;                /* userspace header only; not in the kernel compat union */
        ion_sys_dma_param_t dma_param;                // compat_ion.c:89
    };
} ion_sys_data_t;

typedef struct ion_mm_buf_debug_info {
    ion_user_handle_t handle;            // compat_ion.c:105-115
    char dbg_name[ION_MM_DBG_NAME_LEN];  /* userspace 16 -> struct 36 bytes; kernel compat dbg_name[48] -> 68 (compat_ion.c:110) */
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
        /* Userspace config_buffer_param is the 3.18-shaped 4-field, 16-byte
         * struct (stock userspace header ion_drv.h:153-161; every blob
         * CONFIG_BUFFER site stores only handle/module_id/security/coherent,
         * e.g. libMtkOmxVenc.so!configIonBuffer .text:0x8dc6-0x8de6). The
         * kernel compat struct adds reserve_iova_start/reserve_iova_end
         * (24 bytes, compat_ion.c:93-103; native mtk/ion_drv.h:163-173);
         * ION_MM_CONFIG_BUFFER reads only the first four fields
         * (ion_mm_heap.c:1252-1267), so the wider kernel view is benign there.
         * The field keeps its 3.18 name eModuleID (kernel name: module_id,
         * compat_ion.c:98). */
        struct {
            ion_user_handle_t handle;  // compat_ion.c:95
            int32_t eModuleID;         // compat_ion.c:98 (kernel: module_id)
            uint32_t security;         // compat_ion.c:99
            uint32_t coherent;         // compat_ion.c:100
        } config_buffer_param;
        ion_mm_buf_debug_info_t buf_debug_info_param;  // compat_ion.c:176
        ion_mm_sf_buf_info_t sf_buf_info_param;        /* compat_ion.c:177; largest userspace member (68), so ion_mm_data is 4 + 68 = 72 with the union at offset 4 (blob canaries, e.g. gralloc.mt6737m.so!gralloc_mtk_private_get_ion_sf_info sub sp,#88 / canary [sp,#84] at .text:0x4884/0x4894) */
        /* Kernel-compat-only union members, NOT in the userspace header and
         * not used by any stock blob: pool_info_param (compat_ion.c:117-123,
         * :178) and get_phys_param (compat_ion.c:158-170, :179, with a
         * uint64_t phy_addr). They are listed here as comments because the
         * kernel compat union carries them; declaring them would change the
         * userspace layout (a uint64_t member forces 8-byte union alignment
         * and 80 bytes total in 32-bit). */
    };
} ion_mm_data_t;

/* Error code returned by CONFIG_BUFFER after the MVA exists:
 * mtk/ion_drv.h:67-69. Unchanged from 3.18. */
#define ION_ERROR_CONFIG_LOCKED 0x10000

/* ---- Emulator citations and policies ------------------------------------
 * The test emulator (components/graphics/tests/emu.c) prints these citation
 * strings in its log lines so a log can be checked against the kernel it
 * models; this header states the lines of the 4.9 kernel tree
 * (drivers/staging/android/ion/). The policies describe how this kernel's
 * ion_mm_heap.c answers, where 3.18 and 4.9 disagree. */

/* Kernel line citations printed in the emulator's log lines. */
#define ION_CITE_CACHE_SYNC_EINVAL  "ion_drv.c:144-147"   /* handle lookup fails in ion_sys_cache_sync */
#define ION_CITE_GET_PHYS_EINVAL    "ion_drv.c:478-483"   /* handle lookup fails in ION_SYS_GET_PHYS */
#define ION_CITE_GET_PHYS_EFAULT    "ion_mm_heap.c:513-517" /* module_id == -1: buffer not configured */
#define ION_CITE_DMA_OP_DROP        "ion_drv.c:507"       /* ION_SYS_DMA_OP case drops the return */
#define ION_CITE_SYS_CMD_EFAULT     "ion_drv.c:509-512"   /* unknown sys_cmd in ion_sys_ioctl */
#define ION_CITE_CUSTOM_NOCASE      "ion_drv.c:531"       /* switch (cmd) in ion_custom_ioctl, no default */
#define ION_CITE_CONFIG_EFAULT      "ion_mm_heap.c:1209-1216" /* CONFIG_BUFFER with handle 0 */
#define ION_CITE_CONFIG_EINVAL      "ion_mm_heap.c:1224-1228" /* CONFIG_BUFFER, handle lookup fails */
#define ION_CITE_CONFIG_NOTMM       "ion_mm_heap.c:1311-1315" /* CONFIG_BUFFER, not an mm/fb/sec heap: ret 0 */
#define ION_CITE_CONFIG_LOCKED      "ion_mm_heap.c:1247-1250" /* 4.9 has no locked error: the MVA gate keeps the old config */
#define ION_CITE_CONFIG_NEG_MODULE  "ion_mm_heap.c:1240-1246" /* negative module_id on the mm heap (4.9 only) */
#define ION_CITE_SFINFO_EFAULT      "ion_mm_heap.c:1427-1431" /* SF_BUF_INFO with handle 0 (SET/GET share the case) */
#define ION_CITE_SFINFO_EINVAL      "ion_mm_heap.c:1438-1442" /* SF_BUF_INFO, handle lookup fails */
#define ION_CITE_MM_CMD_EFAULT      "ion_mm_heap.c:1510-1513" /* unknown mm_cmd in ion_mm_ioctl */
#define ION_CITE_ALLOC_LEN0         "ion.c:481-484"       /* ion_alloc: len == 0 */
#define ION_CITE_ALLOC_1G           "ion.c:487-491"       /* ion_alloc: len > 1 GiB */
#define ION_CITE_ALLOC_ENODEV       "ion.c:508-511"       /* ion_alloc: no heap matched */
#define ION_CITE_REQ_NOTTY          "compat_ion.c:1046-1048" /* unknown ioctl number: -ENOIOCTLCMD, ENOTTY via vfs_ioctl */

/* ION_MM_CONFIG_BUFFER reconfigure policy (ion_mm_heap.c:1207-1318):
 * 4.9 writes the config only while MVA == 0 (mm heap :1247-1250, fb heap
 * :1273); a later call keeps the old values and answers 0, there is no
 * -ION_ERROR_CONFIG_LOCKED anymore. */
#define ION_MM_CONFIG_LOCKED_ON_RECONFIG 0
/* 4.9 answers -EFAULT for a negative module_id on the multimedia heap
 * (ion_mm_heap.c:1240-1246); 3.18 had no such check. */
#define ION_MM_CONFIG_NEG_MODULE_EFAULT 1

/* The stock libion.so of this platform has no legacy-ABI probe: it exports
 * neither ion_is_legacy() nor ion_query_* (AOSP dropped them with the legacy
 * ABI), and no ION_IOC_FREE(handle 0) appears in its traces. The replacement
 * does not probe either; ion_is_legacy() answers "modern" because this
 * header declares the modern ABI (compat_ion.c:986 forwards ION_IOC_FREE to
 * the native handler, which answers -EINVAL for an unknown handle, not
 * -ENOTTY). */
#define ION_CLIENT_PROBES_LEGACY_ABI 0

/* The dma_type this platform's stock libion_mtk sends for
 * ion_cache_sync_flush_all: 4, the CACHE_FLUSH_ALL value of the 2016
 * userspace header the blob was built against. On this 4.9 kernel 4 means
 * ION_DMA_FLUSH_BY_RANGE (ion_drv.h:88-95), so the stock call flushes the
 * range of whatever handle word happens to be on its stack; the replacement
 * sends the kernel's own CACHE_FLUSH_ALL (6). Deliberate difference,
 * SPEC.md "Deliberate differences". */
#define ION_DMA_CACHE_FLUSH_ALL_STOCK 4

/* Known model limits of the emulator on this kernel (no test exercises
 * them; components/graphics/AUDIT.md lists what would settle each):
 * - ION_MM_CONFIG_BUFFER_EXT (mm_cmd 5), ION_MM_ACQ_CACHE_POOL (6) and
 *   ION_MM_QRY_CACHE_POOL (7) exist on 4.9 (ion_drv.h:30-42, ion_mm_heap.c
 *   :1208, :1488-1510); the emulator answers -EFAULT for them.
 * - ION_MM_GET_IOVA/EXT (8/9) are translated by compat_ion.c:537-541 but
 *   not implemented in ion_mm_ioctl, so the answer -EFAULT matches; the
 *   compat copy-back of get_phys_param on error is not modelled.
 * - The multimedia-sec heap (id 13) takes CONFIG_BUFFER and debug info on
 *   4.9; the emulator has no such heap.
 * - ion_alloc skips PAGE_ALIGN for the MAP_MVA heap mask (ion.c:478-479);
 *   the emulator always aligns.
 * - ION_SYS_SET_HANDLE_BACKTRACE is compiled out only for non-eng builds
 *   (mtk/Makefile:28-32, CONFIG_MTK_ENG_BUILD). */

/* The layouts above are the 32-bit userspace ABI; a 64-bit compile sees
 * different pointer sizes, so the sizes are pinned only for 32-bit. */
#if defined(__SIZEOF_POINTER__) && __SIZEOF_POINTER__ == 4
_Static_assert(sizeof(struct ion_allocation_data) == 20,
               "k4.9 32-bit ion_allocation_data is 20 bytes");
_Static_assert(sizeof(struct ion_sys_data) == 92,
               "k4.9 32-bit ion_sys_data: sys_cmd + 88-byte record_param union member");
_Static_assert(sizeof(struct ion_mm_data) == 72,
               "k4.9 32-bit ion_mm_data: mm_cmd + 68-byte sf_buf_info, union at offset 4");
_Static_assert(sizeof(struct ion_mm_sf_buf_info) == 68,
               "k4.9 32-bit sf buf info is 68 bytes");
_Static_assert(sizeof(struct ion_mm_buf_debug_info) == 36,
               "k4.9 32-bit debug info is 36 bytes (dbg_name[16])");
#endif

#endif /* MTK_GRAPHICS_ION_H */
