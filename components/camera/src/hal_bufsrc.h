// SPDX-License-Identifier: Apache-2.0
/*
 * Internal interface of the open camera HAL (hal.c): the DMA buffer source the pipe writes into.
 *
 * The pipe does not allocate memory (pipe.h): the caller hands in buffers with a CPU mapping
 * (vaddr) and the address the ISP's DMA engine writes to (mva). Where those come from is the
 * buffer source's business, and it is the one part of the HAL that cannot be exercised without the
 * phone:
 *
 *   - cam_hal_bufsrc_malloc (hal_buf.c) hands out malloc'd memory with placeholder MVAs. It is
 *     what the tests run against the emulated kernel, where the MVA is only logged. It must not
 *     be used on the phone: the ISP would DMA to an address nothing maps.
 *   - the device source still has to be written: allocate with ION (components/graphics,
 *     graphics_ion_client.h) and turn the buffer into an MVA for the camera's IMGO port through
 *     /proc/m4u (platform/mt6735-k3.18/media_m4u.h; the kernel takes a userspace VA range and pins
 *     it, m4u.c:595-617 m4u_alloc_mva, port M4U_PORT_IMGO in m4u_port.h). NOTES.md lists what
 *     would settle it.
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
};

/* The malloc source: test and bring-up only, see the comment at the top. */
struct cam_hal_bufsrc *cam_hal_bufsrc_malloc(void);

#ifdef __cplusplus
}
#endif

#endif /* MTKOSS_CAMERA_HAL_BUFSRC_H */
