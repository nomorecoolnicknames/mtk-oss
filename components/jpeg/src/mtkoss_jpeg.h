// SPDX-License-Identifier: Apache-2.0
/*
 * Open JPEG encoder for the MT6735/MT6737 camera path.
 *
 * Two interfaces live here:
 *
 *  - the five C functions the stock libJpgEncPipe.so exports (jpegEncLockEncoder and friends).
 *    They are byte-compatible in behaviour - same derived stride/DU values, same single-client
 *    global-fd rule, same return conventions - so the closed camera stack can be switched to this
 *    library one caller at a time, and so the differential test can drive both libraries with the
 *    same program (SPEC.md section 4);
 *
 *  - a convenience API for the open camera HAL (mtkoss_jpeg_encode / mtkoss_jpeg_decode), which
 *    uses the hardware encoder over /proc/mtk_jpeg when the caller can hand in physical addresses
 *    and falls back to the software codec through the platform libjpeg otherwise.
 *
 * See SPEC.md for the evidence behind every behaviour and NOTES.md for what is not implemented.
 */
#ifndef MTKOSS_JPEG_API_H
#define MTKOSS_JPEG_API_H

#include <stddef.h>
#include <stdint.h>

#include <jpeg.h> /* platform/mt6735-k3.18/jpeg.h: ioctl numbers, struct jpeg_enc_drv_in */

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Stock-compatible interface (SPEC.md section 4) ---------------------------------------- */

/* JPEG_ENC_HAL_IN, 44 bytes, layout as reversed from libJpgEncPipe.so+0x3850 (SPEC.md section 4).
 * Addresses are physical: the stock C++ class converts them from ION/M4U handles before calling.
 * The five stock functions themselves are declared in stock_api.cpp, which exports them under
 * the mangled names the closed callers link against; this struct is the layout the core builds
 * the kernel configuration from. */
struct jpeg_enc_hal_in {
    uint32_t dst_addr;     /* +0  destination buffer; low nibble becomes the byte-offset mask */
    uint32_t dst_size;     /* +4  must be >= 624 */
    uint32_t width;        /* +8  */
    uint32_t height;       /* +12 */
    uint32_t restart;      /* +16 restart interval in MCUs, 0 = none */
    uint32_t mem_stride;   /* +20 bytes per memory row */
    uint32_t src_luma;     /* +24 source luma plane, physical */
    uint32_t src_chroma;   /* +28 source chroma plane, physical */
    uint8_t  exif;         /* +32 1 = JFIF/EXIF header mode */
    uint8_t  pad[3];
    uint32_t quality;      /* +36 JPEG_ENC_QUALITY_* index */
    uint32_t format;       /* +40 JPEG_ENC_FORMAT_* */
};

/* ---- Convenience interface for the open HAL ------------------------------------------------- */

/* One encode job. The hardware path needs the physical addresses (src_*_pa, dst_pa) and is tried
 * first when they are non-zero and /proc/mtk_jpeg answers; the software path needs the user
 * pointers (src_*_va, dst_va) and is the fallback. Either way the JPEG lands in dst_va/dst_pa and
 * its length in *out_len. */
struct mtkoss_jpeg_job {
    uint32_t width;
    uint32_t height;
    uint32_t format;      /* JPEG_ENC_FORMAT_* */
    uint32_t quality;     /* JPEG_ENC_QUALITY_* index; mapped to a 0-100 scale for software */
    uint32_t restart;     /* restart interval in MCUs, 0 = none (hardware only) */
    int      exif;        /* 1 = JFIF/EXIF header mode */
    uint32_t mem_stride;  /* bytes per memory row of the source */

    const uint8_t *src_luma_va;
    const uint8_t *src_chroma_va;
    uint32_t src_luma_pa;
    uint32_t src_chroma_pa;

    uint8_t *dst_va;
    size_t   dst_size;
    uint32_t dst_pa;
};

/* Encodes one frame. Returns 0 and sets *out_len, or -1 with errno set. */
int mtkoss_jpeg_encode(const struct mtkoss_jpeg_job *job, size_t *out_len);

/* Maps a quality on the 0-100 scale (the android.hardware.Camera "jpeg-quality" parameter) to the
 * JPEG_ENC_QUALITY_* index whose number is closest, for job.quality. */
int mtkoss_jpeg_quality_index(int quality);

/* Decoded image, filled by mtkoss_jpeg_decode. Pixels are RGB24, row stride width*3. */
struct mtkoss_jpeg_image {
    uint32_t width;
    uint32_t height;
    uint8_t *pixels; /* caller frees */
};

/* Decodes a JPEG memory buffer to RGB24 through the software codec. Returns 0 or -1. */
int mtkoss_jpeg_decode(const uint8_t *jpg, size_t jpg_len, struct mtkoss_jpeg_image *out);

#ifdef __cplusplus
}
#endif

#endif /* MTKOSS_JPEG_API_H */
