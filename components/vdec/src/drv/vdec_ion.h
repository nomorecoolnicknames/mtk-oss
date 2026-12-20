/* SPDX-License-Identifier: Apache-2.0 */
/*
 * ION memory of the open H.264 path.
 *
 * Two kinds of buffer are physically contiguous memory the decoder reaches
 * through M4U: the driver's own working buffers, and the picture buffers the
 * component hands to the hardware and then copies out of.  Both are allocated
 * here so that both are the same buffer in the eyes of the hardware: cached,
 * locked to the decoder's M4U module, with an MVA the registers can hold.
 *
 * The entry points are the phone's libion_mtk.so and libion.so (SPEC.md 6.1):
 *
 *   ion_alloc_mm       MTK's allocator, flags 3 = ION_FLAG_CACHED |
 *                      ION_FLAG_CACHED_NEEDS_SYNC (bionic/kernel ion.h)
 *   ion_share          the share fd the buffer is mapped through
 *   ion_mmap           the CPU mapping
 *   ion_custom_ioctl   ION_CMD_MULTIMEDIA / ION_MM_CONFIG_BUFFER names the M4U
 *                      module, ION_CMD_SYSTEM / ION_SYS_GET_PHYS reads back the
 *                      MVA
 *
 * ION_MODULE_ID_VDEC is 7 (AUDIT.md section 3), the port the decoder reads
 * its input and its references through.
 */
#ifndef MTKOSS_VDEC_ION_H
#define MTKOSS_VDEC_ION_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* One ION buffer: the handle, the CPU mapping, and the MVA the hardware is
 * given.  The driver's own buffers and the component's pictures both use it. */
typedef struct {
    int fd;
    int handle;
    int share_fd;
    uint32_t mva;
    size_t len;
    void *va;
} vdec_ion_buf_t;

/* Opens the ION client once per process and returns its fd, or -1.  The name is
 * the one the stock utility opens with, so the ION debugfs file looks the same. */
int vdec_ion_open(void);

/* Allocates `len` bytes aligned to `align` and fills `buf`; returns 0 or -1. */
int vdec_ion_alloc(int fd, vdec_ion_buf_t *buf, size_t len, size_t align);

/* Gives the buffer back; nothing is done for a buffer that was never
 * allocated. */
void vdec_ion_free(int fd, vdec_ion_buf_t *buf);

/* Clean and invalidate the whole CPU data cache, as the stock driver does
 * before every picture (ION_SYS_CACHE_SYNC with ION_CACHE_FLUSH_ALL). */
int vdec_ion_flush_all(int fd);

/* Invalidate the CPU copy of buf before reading what the hardware wrote
 * (ION_CACHE_INVALID_BY_RANGE, by handle). */
int vdec_ion_invalidate(int fd, const vdec_ion_buf_t *buf, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* MTKOSS_VDEC_ION_H */
