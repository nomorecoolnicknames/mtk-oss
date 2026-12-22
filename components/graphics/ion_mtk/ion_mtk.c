// SPDX-License-Identifier: Apache-2.0
/*
 * libion_mtk and the plain dma-buf client (libion.so) in one library.
 * The stock ABI and the ION kernel interface are in SPEC.md §6 and
 * platform/mt6735-k3.18/graphics_ion.h.
 */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "graphics_ion.h"
#include "graphics_ion_client.h"

int ion_open(void) {
    int fd = open(ION_DEVICE_PATH, O_RDONLY | O_CLOEXEC);
    return fd < 0 ? -errno : fd;
}

int ion_close(int fd) {
    if (fd < 0) return -EBADF;
    return close(fd);
}

/*
 * The stock libion.so of the 3.18 platform probes the kernel once per process
 * with ION_IOC_FREE(handle 0): -ENOTTY means the legacy ABI, anything else
 * this kernel. 0 = unprobed, 1 = legacy, 2 = this kernel (SPEC.md §6).
 * Whether the stock probes at all is a property of the platform's stock
 * userspace, declared as ION_CLIENT_PROBES_LEGACY_ABI in the platform
 * graphics_ion.h; where it is 0 the whole machinery is compiled out.
 */
#if ION_CLIENT_PROBES_LEGACY_ABI
static int g_ion_legacy;

static void ion_probe_legacy(int fd) {
    struct ion_handle_data data;
    int r;

    data.handle = 0;
    r = ioctl(fd, ION_IOC_FREE, &data);
    g_ion_legacy = (r == -1 && errno == ENOTTY) ? 1 : 2;
}

/* The five entry points share the one probe; whichever runs first sends it. */
static void ion_maybe_probe(int fd) {
    if (!g_ion_legacy) ion_probe_legacy(fd);
}

int ion_is_legacy(void) {
    if (!g_ion_legacy) {
        int fd = ion_open();

        if (fd >= 0) {
            ion_probe_legacy(fd);
            close(fd);
        }
    }
    /* The stock returns 1 for the modern answer, 0 for legacy (SPEC.md §6). */
    return g_ion_legacy == 2 ? 1 : 0;
}
#else
static void ion_maybe_probe(int fd) {
    (void)fd;
}

int ion_is_legacy(void) {
    /* No stock probe on this platform (platform graphics_ion.h). The kernel
     * ABI the platform header declares is the modern one - compat_ion.c
     * forwards ION_IOC_FREE to the native handler, which answers -EINVAL
     * for an unknown handle, not -ENOTTY - so a probe would answer
     * "modern" anyway. */
    return 1;
}
#endif

int ion_alloc(int fd, size_t len, size_t align, unsigned int heap_mask, unsigned int flags,
              ion_user_handle_t* handle) {
    struct ion_allocation_data data;

    if (!handle) return -EINVAL;
    ion_maybe_probe(fd);
#if ION_CLIENT_PROBES_LEGACY_ABI
    if (g_ion_legacy == 1) return -EINVAL; /* legacy ABI */
#endif
    memset(&data, 0, sizeof(data));
    data.len = len;
    data.align = align;
    data.heap_id_mask = heap_mask;
    data.flags = flags;
    if (ioctl(fd, ION_IOC_ALLOC, &data)) return -errno;
    *handle = data.handle;
    return 0;
}

int ion_alloc_mm(int fd, size_t len, size_t align, unsigned int flags, ion_user_handle_t* handle) {
    return ion_alloc(fd, len, align, ION_HEAP_MULTIMEDIA_MASK, flags, handle);
}

/* Contiguous heap id is 1, so the mask is 1 << 1 (SPEC.md §6). */
int ion_alloc_syscontig(int fd, size_t len, size_t align, unsigned int flags,
                        ion_user_handle_t* handle) {
    return ion_alloc(fd, len, align, ION_HEAP_SYSTEM_CONTIG_MASK, flags, handle);
}

int ion_free(int fd, ion_user_handle_t handle) {
    struct ion_handle_data data;

    data.handle = handle;
    if (ioctl(fd, ION_IOC_FREE, &data)) return -errno;
    return 0;
}

int ion_share(int fd, ion_user_handle_t handle, int* share_fd) {
    struct ion_fd_data data;

    ion_maybe_probe(fd);
    memset(&data, 0, sizeof(data));
    data.handle = handle;
    if (ioctl(fd, ION_IOC_SHARE, &data)) return -errno;
    *share_fd = data.fd;
    return 0;
}

int ion_import(int fd, int share_fd, ion_user_handle_t* handle) {
    struct ion_fd_data data;

    ion_maybe_probe(fd);
    memset(&data, 0, sizeof(data));
    data.fd = share_fd;
    if (ioctl(fd, ION_IOC_IMPORT, &data)) return -errno;
    *handle = data.handle;
    return 0;
}

int ion_map(int fd, ion_user_handle_t handle, size_t length, int prot, int flags, off_t offset,
            unsigned char** ptr) {
    struct ion_fd_data data;
    unsigned char* mapped;

    ion_maybe_probe(fd);
    memset(&data, 0, sizeof(data));
    data.handle = handle;
    if (ioctl(fd, ION_IOC_MAP, &data)) return -errno;
    mapped = mmap(NULL, length, prot, flags, data.fd, offset);
    close(data.fd);
    if (mapped == MAP_FAILED) return -errno;
    *ptr = mapped;
    return 0;
}

/* Stock seven-argument signature, address second; maps only share_fd. */
void* ion_mmap(int fd, unsigned char* addr, size_t length, int prot, int flags, int share_fd,
               off_t offset) {
    void* p = mmap(addr, length, prot, flags, share_fd, offset);

    (void)fd;
    return p == MAP_FAILED ? NULL : p;
}

int ion_munmap(int fd, void* addr, size_t length) {
    (void)fd;
    return munmap(addr, length);
}

/* Returns close()'s result, so a negative descriptor gives -1, not -EBADF. */
int ion_share_close(int fd, int share_fd) {
    (void)fd;
    return close(share_fd);
}

int ion_sync_fd(int fd, int handle_fd) {
    struct ion_fd_data data;

    ion_maybe_probe(fd);
    memset(&data, 0, sizeof(data));
    data.fd = handle_fd;
    if (ioctl(fd, ION_IOC_SYNC, &data)) return -errno;
    return 0;
}

int ion_custom_ioctl(int fd, unsigned int cmd, void* arg) {
    struct ion_custom_data data;

    data.cmd = cmd;
    data.arg = (unsigned long)arg;
    if (ioctl(fd, ION_IOC_CUSTOM, &data)) return -errno;
    return 0;
}

/* Opens the ION client and names it for the kernel debugfs listing (SPEC.md §6). */
int mt_ion_open(const char* name) {
    ion_sys_data_t data;
    int fd = ion_open();

    if (fd < 0) return fd;
    if (!name) return fd;
    memset(&data, 0, sizeof(data));
    data.sys_cmd = ION_SYS_SET_CLIENT_NAME;
    strncpy(data.client_name_param.name, name, ION_MM_DBG_NAME_LEN - 1);
    /* Naming failure is not fatal; the stock only logs it. */
    ion_custom_ioctl(fd, ION_CMD_SYSTEM, &data);
    return fd;
}

static int dma_op(int fd, ion_user_handle_t handle, int dir, int type) {
    ion_sys_data_t data;

    memset(&data, 0, sizeof(data));
    data.sys_cmd = ION_SYS_DMA_OP;
    data.dma_param.handle = handle;
    data.dma_param.dma_type = type;
    data.dma_param.dma_dir = dir;
    return ion_custom_ioctl(fd, ION_CMD_SYSTEM, &data);
}

int ion_dma_map_area(int fd, ion_user_handle_t handle, int dir) {
    return dma_op(fd, handle, dir, ION_DMA_MAP_AREA);
}

int ion_dma_unmap_area(int fd, ion_user_handle_t handle, int dir) {
    return dma_op(fd, handle, dir, ION_DMA_UNMAP_AREA);
}

static int dma_op_va(int fd, void* start, size_t size, int dir, int type) {
    ion_sys_data_t data;

    memset(&data, 0, sizeof(data));
    data.sys_cmd = ION_SYS_DMA_OP;
    data.dma_param.va = start;
    data.dma_param.size = size;
    data.dma_param.dma_type = type;
    data.dma_param.dma_dir = dir;
    return ion_custom_ioctl(fd, ION_CMD_SYSTEM, &data);
}

int ion_dma_map_area_va(int fd, void* start, size_t size, int dir) {
    return dma_op_va(fd, start, size, dir, ION_DMA_MAP_AREA_VA);
}

int ion_dma_unmap_area_va(int fd, void* start, size_t size, int dir) {
    return dma_op_va(fd, start, size, dir, ION_DMA_UNMAP_AREA_VA);
}

/* The stock sends ION_SYS_DMA_OP with ION_DMA_CACHE_FLUSH_ALL (SPEC.md §6). */
int ion_cache_sync_flush_all(int fd) {
    ion_sys_data_t data;

    memset(&data, 0, sizeof(data));
    data.sys_cmd = ION_SYS_DMA_OP;
    data.dma_param.dma_type = ION_DMA_CACHE_FLUSH_ALL;
    return ion_custom_ioctl(fd, ION_CMD_SYSTEM, &data);
}

#if MTK_ION_HAS_FLUSH_RANGE
/* The stock exports this under the same code address as
 * ion_cache_sync_flush_all (an alias), so it sends ION_DMA_CACHE_FLUSH_ALL
 * too, not a by-range flush. */
int ion_cache_sync_flush_range(int fd) {
    return ion_cache_sync_flush_all(fd);
}

/* The stock sends ION_SYS_DMA_OP with the argument va and size and
 * dma_type ION_DMA_FLUSH_BY_RANGE_USE_VA (platform graphics_ion.h). */
int ion_cache_sync_flush_range_va(int fd, void* start, size_t size) {
    ion_sys_data_t data;

    memset(&data, 0, sizeof(data));
    data.sys_cmd = ION_SYS_DMA_OP;
    data.dma_param.va = start;
    data.dma_param.size = size;
    data.dma_param.dma_type = ION_DMA_FLUSH_BY_RANGE_USE_VA;
    return ion_custom_ioctl(fd, ION_CMD_SYSTEM, &data);
}
#endif

#if MTK_ION_HAS_ALLOC_CAMERA
/* Camera heap id 12, so the mask is 1 << 12 (platform graphics_ion.h); the
 * stock tail-calls ion_alloc with that mask. */
int ion_alloc_camera(int fd, size_t len, size_t align, unsigned int flags,
                     ion_user_handle_t* handle) {
    return ion_alloc(fd, len, align, ION_HEAP_CAMERA_MASK, flags, handle);
}
#endif
