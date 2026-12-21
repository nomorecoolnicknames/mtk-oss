// SPDX-License-Identifier: Apache-2.0
/* Internal core of libmtkoss_jpeg: the /proc/mtk_jpeg command helpers, shared by the C
 * convenience API (jpeg.c) and the stock-compatible C++ wrapper (stock_api.cpp). Not installed. */
#ifndef MTKOSS_JPEG_INTERNAL_H
#define MTKOSS_JPEG_INTERNAL_H

#include <stdint.h>

#include <jpeg.h>

#include "mtkoss_jpeg.h"

/* The core is C; the stock wrapper is C++ and must link against these unmangled. */
#ifdef __cplusplus
extern "C" {
#endif

/* Opens /proc/mtk_jpeg read-only, as the stock library does. Returns a descriptor or -1. */
int mtkoss_enc_open(void);

/* The five encoder commands; each returns the ioctl's status. */
int mtkoss_enc_init(int fd);
int mtkoss_enc_config(int fd, const struct jpeg_enc_hal_in *in);
int mtkoss_enc_start(int fd);
int mtkoss_enc_wait(int fd, long timeout_ms, uint32_t *file_size, uint32_t *result,
                    uint32_t *cycle_count);
int mtkoss_enc_deinit(int fd);

/* Builds the 64-byte kernel configuration, deriving imgStride and totalEncDU exactly as the
 * stock library does (SPEC.md section 4). Exposed for the ABI test. */
void mtkoss_enc_build_config(const struct jpeg_enc_hal_in *in, struct jpeg_enc_drv_in *cfg);

#ifdef __cplusplus
}
#endif

#endif
