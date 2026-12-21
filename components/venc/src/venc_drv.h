// SPDX-License-Identifier: Apache-2.0
/*
 * The open H.264 encoder driver (venc_drv.c): the eVEncDrv* entry points
 * libvcodecdrv.so exports, implemented on the /dev/Vcodec ABI, plus the
 * eVideoMemAlloc/eVideoMemFree of libvcodec_utility.so that the encoder
 * path uses.  SPEC.md sections 4, 4a, 8-11 are the specification this is
 * written from; NOTES.md says what is compared against the stock driver
 * and what is only read.
 */
#ifndef MTKOSS_VENC_DRV_H
#define MTKOSS_VENC_DRV_H

#ifdef __cplusplus
extern "C" {
#endif

/* Overrides the configuration file the RCPU image is loaded from
 * (venc_rcpu_load).  NULL, the default, loads the installed "venc"
 * configuration.  Used by the tests to point at the device configuration
 * in this repository; not needed in production. */
#pragma GCC visibility push(default)
void venc_drv_set_config_path(const char *path);
#pragma GCC visibility pop

#ifdef __cplusplus
}
#endif

#endif /* MTKOSS_VENC_DRV_H */
