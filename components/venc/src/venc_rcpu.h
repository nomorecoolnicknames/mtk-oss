// SPDX-License-Identifier: Apache-2.0
/*
 * The RCPU image, loaded at run time from the phone's own stock library.
 *
 * The MT6737 H.264 hardware encoder executes a 16448-byte image on its
 * embedded RCPU (SPEC.md 4b).  The image exists only inside the closed
 * libvcodecdrv.so, as the dynamic symbol ucH264RCPUCode_K2 on this phone.
 * Like components/gnss's engine image, the open driver reads it at run time
 * from the phone's own copy of that library — file, offset, size and
 * SHA-256 come from the device configuration (devices/<phone>/venc/venc.conf,
 * key prefix rcpu.) — and refuses to start if the hash differs, so a
 * different library version is never loaded by mistake.  The bytes are never
 * committed anywhere: they stay on the phone, in the file the owner already
 * has.
 */
#ifndef MTKOSS_VENC_RCPU_H
#define MTKOSS_VENC_RCPU_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Reads the RCPU image described by the "venc" configuration and returns it
 * in a malloc'd buffer (*image, *image_len), or NULL on any failure: missing
 * configuration, unreadable file, short read, hash mismatch.  conf_path
 * NULL loads the installed configuration (mtkoss_config_load("venc"));
 * a non-NULL conf_path reads that file instead (tests, tools). */
uint8_t *venc_rcpu_load(const char *conf_path, uint8_t **image, size_t *image_len);

/* Reads the chip.name configuration key into *name (0 on success, -1 when
 * the configuration or the key is missing).  See SPEC.md 8.6. */
int venc_conf_chip_name(const char *conf_path, uint32_t *name);

#ifdef __cplusplus
}
#endif

#endif /* MTKOSS_VENC_RCPU_H */
