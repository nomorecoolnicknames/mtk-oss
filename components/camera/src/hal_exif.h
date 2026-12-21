// SPDX-License-Identifier: Apache-2.0
/*
 * Minimal EXIF for the open camera HAL's still captures (hal_exif.c).
 *
 * The JPEG encoders (components/jpeg) produce the image data; what they put in the header is
 * not under this component's control (the hardware encoder's EXIF mode content is unknown, see
 * components/jpeg/NOTES.md). The HAL therefore inserts its own minimal APP1 segment when the
 * encoded JPEG does not already carry one:
 *
 *   - TIFF little-endian header, IFD0 with a single entry: the ExifIFD pointer (tag 0x8769);
 *   - the ExifIFD with exactly two entries: PixelXDimension (0xA002) and PixelYDimension
 *     (0xA003), both LONG;
 *   - no Orientation: the orientation this phone needs is an open unknown (NOTES.md), and
 *     writing a guessed value into metadata would launder the guess into every picture;
 *   - no GPS, no timestamps, no make/model.
 *
 * The segment is inserted after the SOI and any leading APP0 (JFIF) segments, which is where
 * decoders expect EXIF. If an "Exif\0\0" APP1 is already present the buffer is left untouched.
 */
#ifndef MTKOSS_CAMERA_HAL_EXIF_H
#define MTKOSS_CAMERA_HAL_EXIF_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Bytes cam_hal_exif_insert needs free in the buffer when it inserts the segment (marker,
 * length, "Exif\0\0", TIFF payload). Callers that want the insert to succeed size their
 * destination with this much slack. */
#define CAM_HAL_EXIF_APP1_BYTES 66

/* Ensures the JPEG in jpg[0..len) carries a minimal EXIF APP1 (see above), inserting it in
 * place when missing. cap is the size of the buffer behind jpg. On success *out_len is the
 * resulting length (== len when nothing was inserted) and 0 is returned; on failure -1 with
 * errno set (EINVAL: not a JPEG; ENOSPC: no room for the segment). */
int cam_hal_exif_insert(uint8_t *jpg, size_t len, size_t cap, uint32_t width, uint32_t height,
                        size_t *out_len);

#ifdef __cplusplus
}
#endif

#endif /* MTKOSS_CAMERA_HAL_EXIF_H */
