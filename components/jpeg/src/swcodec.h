// SPDX-License-Identifier: Apache-2.0
/* Software JPEG codec through the platform libjpeg (libjpeg-turbo in the Android 11 tree).
 * Internal to libmtkoss_jpeg; see jpeg.h for the public interface. */
#ifndef MTKOSS_SW_CODEC_H
#define MTKOSS_SW_CODEC_H

#include <stddef.h>
#include <stdint.h>

#include "mtkoss_jpeg.h"

/* Encodes the job's source planes (user pointers) into job->dst_va. quality_scalar is 0-100.
 * Returns 0 and sets *out_len, or -1 with errno set. */
int swjpeg_encode(const struct mtkoss_jpeg_job *job, int quality_scalar, size_t *out_len);

/* Decodes a JPEG buffer to RGB24. Returns 0 or -1 with errno set. */
int swjpeg_decode(const uint8_t *jpg, size_t jpg_len, struct mtkoss_jpeg_image *out);

#endif
