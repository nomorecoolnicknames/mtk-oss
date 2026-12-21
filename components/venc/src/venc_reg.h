// SPDX-License-Identifier: Apache-2.0
/*
 * Register access of the open H.264 encoder driver.
 *
 * The stock driver reaches the VENC register window through its own
 * H264_WriteHW/H264_ReadHW (libvcodecdrv.so 0x34a38/0x34a80): the handle's
 * word at offset 4 is the mapped window base, and every write is followed by
 * a data synchronization barrier.  The open driver keeps the same two entry
 * points with the same handle layout, for two reasons:
 *
 *   - the differential test (tests/run.sh) interposes them exactly like it
 *     interposes the stock ones, so the register program of the open driver
 *     is traced in the same format and compared line by line;
 *   - any other tool that traced the stock driver keeps working unchanged.
 *
 * They live in their own translation unit so that calls from the driver go
 * through the PLT and can be interposed; inside this file they are plain
 * memory accesses on the mapped window.
 */
#ifndef MTKOSS_VENC_REG_H
#define MTKOSS_VENC_REG_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The handle H264_WriteHW/H264_ReadHW take: word 1 (offset 4) is the
 * mapped VENC window base, as in the stock driver (SPEC.md 4a). */
typedef struct {
    uint32_t pad0;
    uint32_t base_va;
} venc_reg_handle_t;

#pragma GCC visibility push(default)
int H264_WriteHW(void *h, uint32_t off, uint32_t val);
uint32_t H264_ReadHW(void *h, uint32_t off);
#pragma GCC visibility pop

#ifdef __cplusplus
}
#endif

#endif /* MTKOSS_VENC_REG_H */
