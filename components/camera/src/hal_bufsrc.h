// SPDX-License-Identifier: Apache-2.0
/*
 * Internal interface of the open camera HAL (hal.c): the DMA buffer source the pipe writes into.
 *
 * The pipe does not allocate memory (pipe.h): the caller hands in buffers with a CPU mapping
 * (vaddr) and the address the ISP's DMA engine writes to (mva). Where those come from is the
 * buffer source's business. There is exactly one source, cam_hal_bufsrc_ion (hal_bufsrc_ion.c):
 * ION multimedia-heap buffers with an MVA from the kernel's M4U, the way the stock libcamdrv.so
 * does it (SPEC.md §14). An earlier malloc source with placeholder MVAs existed for bring-up and
 * was removed once the emulated kernel could model /dev/ion and /proc/m4u: on the phone the ISP
 * would DMA to addresses nothing maps, so a placeholder source must never be reachable from a
 * ROM build.
 *
 * Cache maintenance is the source's job too, because only it knows which buffers are cached and
 * how the kernel wants them synced (by ION handle, never the _USE_VA forms — SPEC.md §14.2):
 * `flush` before hardware reads a buffer the CPU wrote, `invalidate` before the CPU reads a
 * buffer hardware wrote.
 *
 * Serialization: alloc/release are called with the HAL's lock held; flush/invalidate run on the
 * preview thread, which stop_preview joins before any release. A source may rely on that.
 */
#ifndef MTKOSS_CAMERA_HAL_BUFSRC_H
#define MTKOSS_CAMERA_HAL_BUFSRC_H

#include <stdint.h>

#include "pipe.h"

#ifdef __cplusplus
extern "C" {
#endif

struct cam_hal_bufsrc {
    void *ctx;
    /* Fills out[0..count-1] with buffers of size bytes each. Returns 0 or -1 with errno set. */
    int (*alloc)(struct cam_hal_bufsrc *s, uint32_t size, int count, struct cam_pipe_buffer *out);
    /* Releases buffers allocated by alloc. */
    void (*release)(struct cam_hal_bufsrc *s, struct cam_pipe_buffer *bufs, int count);
    /* Cleans the CPU copy of buf before hardware reads it. Returns 0 or -1 with errno set. */
    int (*flush)(struct cam_hal_bufsrc *s, const struct cam_pipe_buffer *buf);
    /* Discards the CPU copy of buf before the CPU reads what hardware wrote. 0 or -1 with errno. */
    int (*invalidate)(struct cam_hal_bufsrc *s, const struct cam_pipe_buffer *buf);
    /* Tears the source down: releases anything still allocated, closes what it opened, frees
     * the source itself. Called from hal_close_dev after the pipe is stopped. */
    void (*destroy)(struct cam_hal_bufsrc *s);
};

/* The device source: ION + M4U (SPEC.md §14). The fds are opened lazily on the first alloc;
 * creation itself only fails on out-of-memory. */
struct cam_hal_bufsrc *cam_hal_bufsrc_ion(void);

#ifdef __cplusplus
}
#endif

#endif /* MTKOSS_CAMERA_HAL_BUFSRC_H */
