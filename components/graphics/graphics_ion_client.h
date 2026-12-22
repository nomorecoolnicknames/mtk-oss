// SPDX-License-Identifier: Apache-2.0
#ifndef MTK_GRAPHICS_ION_CLIENT_H
#define MTK_GRAPHICS_ION_CLIENT_H

/* Userspace ION client ABI exported by libion_mtk (SPEC.md §6). */

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

/* Platform export set beyond the common core (graphics_ion_exports.h). */
#include "graphics_ion_exports.h"

typedef int32_t ion_user_handle_t;

int ion_open(void);
int ion_close(int fd);
int ion_is_legacy(void);
int ion_alloc(int fd, size_t len, size_t align, unsigned int heap_mask, unsigned int flags,
              ion_user_handle_t* handle);
int ion_free(int fd, ion_user_handle_t handle);
int ion_share(int fd, ion_user_handle_t handle, int* share_fd);
int ion_map(int fd, ion_user_handle_t handle, size_t length, int prot, int flags, off_t offset,
            unsigned char** ptr);
int ion_import(int fd, int share_fd, ion_user_handle_t* handle);
int ion_sync_fd(int fd, int handle_fd);
int mt_ion_open(const char* name);
int ion_alloc_mm(int fd, size_t len, size_t align, unsigned int flags, ion_user_handle_t* handle);
int ion_alloc_syscontig(int fd, size_t len, size_t align, unsigned int flags,
                        ion_user_handle_t* handle);
void* ion_mmap(int fd, unsigned char* addr, size_t length, int prot, int flags, int share_fd,
               off_t offset);
int ion_munmap(int fd, void* addr, size_t length);
int ion_share_close(int fd, int share_fd);
int ion_custom_ioctl(int fd, unsigned int cmd, void* arg);
int ion_cache_sync_flush_all(int fd);
#if MTK_ION_HAS_FLUSH_RANGE
int ion_cache_sync_flush_range(int fd);
int ion_cache_sync_flush_range_va(int fd, void* start, size_t size);
#endif
#if MTK_ION_HAS_ALLOC_CAMERA
int ion_alloc_camera(int fd, size_t len, size_t align, unsigned int flags,
                     ion_user_handle_t* handle);
#endif
int ion_dma_map_area(int fd, ion_user_handle_t handle, int dir);
int ion_dma_unmap_area(int fd, ion_user_handle_t handle, int dir);
int ion_dma_map_area_va(int fd, void* start, size_t size, int dir);
int ion_dma_unmap_area_va(int fd, void* start, size_t size, int dir);

#endif /* MTK_GRAPHICS_ION_CLIENT_H */
