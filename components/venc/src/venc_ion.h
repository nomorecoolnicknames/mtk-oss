// SPDX-License-Identifier: Apache-2.0
/*
 * ION memory of the open H.264 encoder path.
 *
 * Same shape as components/vdec's vdec_ion.h, with the encoder's M4U module
 * (39 = VENC, SPEC.md 4) instead of the decoder's (7).  The calls are the
 * ones the stock libvcodec_utility.so makes for the same buffer, in the same
 * order, so what a caller sees on /dev/ion is identical to eVideoMemAlloc on
 * a VAL_MEM_TYPE_FOR_HW_CACHEABLE record with VAL_MEM_CODEC_FOR_VENC.
 *
 * Cache maintenance is by handle (ION_CACHE_FLUSH_BY_RANGE / _INVALID_BY_RANGE,
 * kernel ion_drv.h:33-43), never the _USE_VA variants: the _USE_VA forms run
 * cache maintenance on the user address and crashed this phone's kernel in
 * the decoder stream (SPEC.md 11).  The stock driver's flush-all
 * (ION_CACHE_FLUSH_ALL) is deliberately not reproduced; SPEC.md 11 gives the
 * reason.
 */
#ifndef MTKOSS_VENC_ION_H
#define MTKOSS_VENC_ION_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* One ION buffer: the handle, the CPU mapping, and the MVA the hardware is
 * given. */
typedef struct {
    int fd;
    int handle;
    int share_fd;
    uint32_t mva;
    size_t len;
    void *va;
} venc_ion_buf_t;

/* Opens the ION client once per process and returns its fd, or -1.  The name
 * is the one the stock utility opens with, so the ION debugfs file looks the
 * same. */
int venc_ion_open(void);

/* Allocates `len` bytes aligned to `align` and fills `buf`; returns 0 or -1. */
int venc_ion_alloc(int fd, venc_ion_buf_t *buf, size_t len, size_t align);

/* Gives the buffer back; nothing is done for a buffer that was never
 * allocated. */
void venc_ion_free(int fd, venc_ion_buf_t *buf);

/* Clean the CPU copy of buf before the engine reads it
 * (ION_CACHE_FLUSH_BY_RANGE, by handle). */
int venc_ion_flush(int fd, const venc_ion_buf_t *buf, size_t len);

/* Invalidate the CPU copy of buf before reading what the engine wrote
 * (ION_CACHE_INVALID_BY_RANGE, by handle). */
int venc_ion_invalidate(int fd, const venc_ion_buf_t *buf, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* MTKOSS_VENC_ION_H */
