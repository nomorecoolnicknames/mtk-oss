// SPDX-License-Identifier: Apache-2.0
/* Prints the ABI constants the replacement is built against; tests/run.sh compares the output
 * with the values the platform header and the kernel source give (AUDIT.md). */
#include <stdio.h>
#include <stddef.h>

#include <jpeg.h>
#include "../src/mtkoss_jpeg.h"

int main(void)
{
    printf("abi node=%s\n", JPEG_NODE);
    printf("abi enc=0x%08x,0x%08x,0x%08x,0x%08x,0x%08x\n", JPEG_ENC_IOCTL_INIT,
           JPEG_ENC_IOCTL_CONFIG, JPEG_ENC_IOCTL_WAIT, JPEG_ENC_IOCTL_DEINIT,
           JPEG_ENC_IOCTL_START);
    printf("abi sizes drv_in=%zu wait32=%zu hal_in=%zu\n", sizeof(struct jpeg_enc_drv_in),
           sizeof(struct jpeg_enc_wait32), sizeof(struct jpeg_enc_hal_in));
    printf("abi hal_off dst=%zu size=%zu w=%zu h=%zu restart=%zu mem=%zu luma=%zu chroma=%zu "
           "exif=%zu quality=%zu format=%zu\n",
           offsetof(struct jpeg_enc_hal_in, dst_addr), offsetof(struct jpeg_enc_hal_in, dst_size),
           offsetof(struct jpeg_enc_hal_in, width), offsetof(struct jpeg_enc_hal_in, height),
           offsetof(struct jpeg_enc_hal_in, restart), offsetof(struct jpeg_enc_hal_in, mem_stride),
           offsetof(struct jpeg_enc_hal_in, src_luma), offsetof(struct jpeg_enc_hal_in, src_chroma),
           offsetof(struct jpeg_enc_hal_in, exif), offsetof(struct jpeg_enc_hal_in, quality),
           offsetof(struct jpeg_enc_hal_in, format));
    printf("abi drv_off dst=%zu size=%zu w=%zu h=%zu exif=%zu quality=%zu format=%zu restart=%zu "
           "luma=%zu chroma=%zu imgstride=%zu memstride=%zu du=%zu ofs=%zu mask=%zu\n",
           offsetof(struct jpeg_enc_drv_in, dstBufferAddr),
           offsetof(struct jpeg_enc_drv_in, dstBufferSize),
           offsetof(struct jpeg_enc_drv_in, encWidth), offsetof(struct jpeg_enc_drv_in, encHeight),
           offsetof(struct jpeg_enc_drv_in, enableEXIF),
           offsetof(struct jpeg_enc_drv_in, encQuality), offsetof(struct jpeg_enc_drv_in, encFormat),
           offsetof(struct jpeg_enc_drv_in, restartInterval),
           offsetof(struct jpeg_enc_drv_in, srcBufferAddr),
           offsetof(struct jpeg_enc_drv_in, srcChromaAddr),
           offsetof(struct jpeg_enc_drv_in, imgStride), offsetof(struct jpeg_enc_drv_in, memStride),
           offsetof(struct jpeg_enc_drv_in, totalEncDU),
           offsetof(struct jpeg_enc_drv_in, dstBufAddrOffset),
           offsetof(struct jpeg_enc_drv_in, dstBufAddrOffsetMask));
    return 0;
}
