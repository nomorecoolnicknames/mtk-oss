// SPDX-License-Identifier: Apache-2.0
/* Minimal EXIF APP1 insertion for the open camera HAL. See hal_exif.h for what is in the
 * segment and what is deliberately not. */
#include "hal_exif.h"

#include <errno.h>
#include <string.h>

/* Bytes the inserted segment occupies: marker (2) + length (2) + "Exif\0\0" (6) + TIFF (56).
 * Must stay in sync with CAM_HAL_EXIF_APP1_BYTES in hal_exif.h. */
#define EXIF_SEG_BYTES CAM_HAL_EXIF_APP1_BYTES

/* TIFF payload, little-endian, offsets relative to the TIFF header start:
 *   0  "II", 0x2A, IFD0 offset = 8
 *   8  IFD0: 1 entry (ExifIFD pointer 0x8769 -> 26), next IFD = 0
 *   26 ExifIFD: 2 entries (PixelXDimension 0xA002, PixelYDimension 0xA003, both LONG), next = 0
 *   56 end
 */
#define TIFF_BYTES 56
#define IFD0_OFF 8
#define EXIF_IFD_OFF 26

/* marker + length + "Exif\0\0" + TIFF must equal the published segment size. */
typedef char exif_seg_size_check[(EXIF_SEG_BYTES == 2 + 2 + 6 + TIFF_BYTES) ? 1 : -1];

static void put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xff);
    p[1] = (uint8_t)(v >> 8);
}

/* JPEG marker segment lengths are big-endian; the TIFF payload inside APP1 is little-endian. */
static void put16be(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xff);
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xff);
    p[1] = (uint8_t)((v >> 8) & 0xff);
    p[2] = (uint8_t)((v >> 16) & 0xff);
    p[3] = (uint8_t)(v >> 24);
}

static void put_entry(uint8_t *p, uint16_t tag, uint32_t value)
{
    put16(p + 0, tag);
    put16(p + 2, 4); /* type LONG */
    put32(p + 4, 1); /* count */
    put32(p + 8, value);
}

/* Builds the APP1 segment (marker included) at dst; dst must hold EXIF_SEG_BYTES bytes. */
static void build_exif_app1(uint8_t *dst, uint32_t width, uint32_t height)
{
    uint8_t *tiff = dst + 4 + 6; /* marker + length + "Exif\0\0" */

    dst[0] = 0xff;
    dst[1] = 0xe1;
    put16be(dst + 2, (uint16_t)(EXIF_SEG_BYTES - 2)); /* length includes its own 2 bytes */
    memcpy(dst + 4, "Exif\0\0", 6);

    memset(tiff, 0, TIFF_BYTES);
    tiff[0] = 'I';
    tiff[1] = 'I';
    put16(tiff + 2, 0x2a);
    put32(tiff + 4, IFD0_OFF);
    put16(tiff + IFD0_OFF, 1); /* one entry */
    put_entry(tiff + IFD0_OFF + 2, 0x8769, EXIF_IFD_OFF); /* ExifIFD pointer */
    /* next-IFD offset stays 0 */
    put16(tiff + EXIF_IFD_OFF, 2); /* two entries */
    put_entry(tiff + EXIF_IFD_OFF + 2, 0xa002, width);  /* PixelXDimension */
    put_entry(tiff + EXIF_IFD_OFF + 14, 0xa003, height); /* PixelYDimension */
    /* next-IFD offset stays 0 */
}

/* Walks the marker segments before the scan data. Returns the offset of the "Exif\0\0" APP1
 * if present, or -1. Stops at the SOS marker or on a malformed segment. */
static long find_exif_app1(const uint8_t *jpg, size_t len)
{
    size_t off = 2; /* skip SOI */

    while (off + 4 <= len) {
        uint8_t m;
        size_t seglen;

        if (jpg[off] != 0xff)
            break;
        m = jpg[off + 1];
        if (m == 0xd8 || m == 0x01 || (m >= 0xd0 && m <= 0xd7)) {
            off += 2; /* standalone markers carry no length */
            continue;
        }
        if (m == 0xda) /* start of scan: no more header segments */
            break;
        seglen = ((size_t)jpg[off + 2] << 8) | jpg[off + 3];
        if (seglen < 2 || off + 2 + seglen > len)
            break;
        if (m == 0xe1 && seglen >= 8 && memcmp(jpg + off + 4, "Exif\0\0", 6) == 0)
            return (long)off;
        off += 2 + seglen;
    }
    return -1;
}

/* The offset to insert at: after the SOI and any leading APP0 (JFIF) segments. */
static size_t insert_pos(const uint8_t *jpg, size_t len)
{
    size_t off = 2;

    while (off + 4 <= len && jpg[off] == 0xff && jpg[off + 1] == 0xe0) {
        size_t seglen = ((size_t)jpg[off + 2] << 8) | jpg[off + 3];

        if (seglen < 2 || off + 2 + seglen > len)
            break;
        off += 2 + seglen;
    }
    return off;
}

int cam_hal_exif_insert(uint8_t *jpg, size_t len, size_t cap, uint32_t width, uint32_t height,
                        size_t *out_len)
{
    uint8_t seg[EXIF_SEG_BYTES];
    size_t pos;

    if (!jpg || !out_len || len < 2 || jpg[0] != 0xff || jpg[1] != 0xd8) {
        errno = EINVAL;
        return -1;
    }
    if (find_exif_app1(jpg, len) >= 0) {
        *out_len = len; /* already carries EXIF: leave it alone */
        return 0;
    }
    if (cap < len || cap - len < EXIF_SEG_BYTES) {
        errno = ENOSPC;
        return -1;
    }
    pos = insert_pos(jpg, len);
    build_exif_app1(seg, width, height);
    memmove(jpg + pos + EXIF_SEG_BYTES, jpg + pos, len - pos);
    memcpy(jpg + pos, seg, EXIF_SEG_BYTES);
    *out_len = len + EXIF_SEG_BYTES;
    return 0;
}
