// SPDX-License-Identifier: Apache-2.0
/*
 * The fake buffer handle shared between the HAL test driver (hal_t.c, which hands the buffers out
 * through its fake preview window) and the fake gralloc module (hal_stub.c, preloaded so the HAL's
 * hw_get_module("gralloc") finds it). The layout mirrors what the open gralloc reports through
 * lock_ycbcr for YV12 (components/graphics/gralloc/gralloc.c:659-665): a Y plane, then V, then U,
 * chroma stride ((ystride / 2) + 15) & ~15.
 */
#ifndef MTKOSS_CAMERA_HAL_FAKE_H
#define MTKOSS_CAMERA_HAL_FAKE_H

#include <stdint.h>

#include <hardware/hardware.h>

#define HAL_FAKE_MAGIC 0x68616c66u /* "half" */

struct hal_fake_buf {
    uint32_t magic;
    uint32_t width, height;   /* the geometry the window was given */
    uint32_t ystride;         /* bytes per Y row */
    uint32_t cstride;         /* bytes per chroma row */
    uint8_t *base;            /* the allocation: Y, then V, then U */
    uint32_t base_size;
    /* preview_stream_ops hands out a buffer_handle_t* (a pointer to a stored handle,
     * CameraDevice.cpp sDequeueBuffer does exactly that), so the handle lives here. */
    buffer_handle_t handle;
};

#endif /* MTKOSS_CAMERA_HAL_FAKE_H */
