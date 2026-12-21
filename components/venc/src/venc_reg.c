// SPDX-License-Identifier: Apache-2.0
/*
 * Register access of the open H.264 encoder driver (venc_reg.h).
 * See that header for why these two entry points exist with the stock
 * driver's names and handle layout.
 */
#include "venc_reg.h"

int H264_WriteHW(void *h, uint32_t off, uint32_t val)
{
    venc_reg_handle_t *rh = (venc_reg_handle_t *)h;
    volatile uint32_t *base = (volatile uint32_t *)(uintptr_t)rh->base_va;

    base[off >> 2] = val;
    /* The stock driver barriers after every write (libvcodecdrv.so
     * 0x34a38); the barrier is what makes the GO write reach the engine
     * after the buffer addresses. */
    __sync_synchronize();
    return 0;
}

uint32_t H264_ReadHW(void *h, uint32_t off)
{
    venc_reg_handle_t *rh = (venc_reg_handle_t *)h;
    volatile uint32_t *base = (volatile uint32_t *)(uintptr_t)rh->base_va;

    return base[off >> 2];
}
