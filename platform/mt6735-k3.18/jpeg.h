// SPDX-License-Identifier: Apache-2.0
/*
 * JPEG encoder/decoder ABI of the MT6735/MT6737 family on the MediaTek 3.18 kernel, for a 32-bit
 * userspace on an arm64 kernel (CONFIG_COMPAT=y). Every value cites the kernel source line it comes
 * from; the kernel tree is drivers/misc/mediatek/jpeg/v2.
 *
 * The driver is a single proc node, /proc/mtk_jpeg (proc_create at jpeg_drv.c:1357, name at :100),
 * shared by the encoder and the decoder. It is not a char device: there is no /dev node, no mmap and
 * no read that returns data (jpeg_read at jpeg_drv.c:1193 returns 0). All work goes through ioctls,
 * and all buffers are physical addresses the caller obtained from ION/M4U.
 */
#ifndef MTKOSS_JPEG_H
#define MTKOSS_JPEG_H

#include <stdint.h>

#define JPEG_NODE "/proc/mtk_jpeg" /* jpeg_drv.c:100, :1357 */
#define JPEG_IOCTL_MAGIC 'x'       /* jpeg_drv.h:594 */

/*
 * Ioctl numbers as a 32-bit caller computes them: (dir << 30) | (size << 16) | ('x' << 8) | nr.
 * JPEG_ENC_DRV_IN carries no pointers, so its size is 64 in both worlds and CONFIG has the same
 * number for a 32-bit and a 64-bit caller (jpeg_drv.h:499-526). WAIT does carry pointers: the
 * 64-bit struct is 32 bytes, the compat one 16, and a 32-bit caller must use the compat number
 * (jpeg_drv.h:529-535, :559-565, :643; the conversion happens in compat_jpeg_ioctl,
 * jpeg_drv.c:1108-1128).
 */
#define JPEG_ENC_IOCTL_INIT 0x0000780bu   /* _IO('x',11),  jpeg_drv.h:629 */
#define JPEG_ENC_IOCTL_CONFIG 0x4040780cu /* _IOW('x',12, JPEG_ENC_DRV_IN), :630 */
#define JPEG_ENC_IOCTL_WAIT 0xc010780du   /* _IOWR('x',13, compat_JPEG_ENC_DRV_OUT), :643 */
#define JPEG_ENC_IOCTL_DEINIT 0x0000780eu /* _IO('x',14), :632 */
#define JPEG_ENC_IOCTL_START 0x0000780fu  /* _IO('x',15), :633 */

/* Encoder commands a 32-bit caller cannot reach: compat_jpeg_ioctl (jpeg_drv.c:1062-1145) has no
 * case for them and answers -ENOIOCTLCMD, so WARM_RESET/DUMP_REG/RW_REG are 64-bit-only. */
#define JPEG_ENC_IOCTL_WARM_RESET 0x00007814u /* _IO('x',20), jpeg_drv.h:635 */
#define JPEG_ENC_IOCTL_DUMP_REG 0x00007815u   /* _IO('x',21), :636 */
#define JPEG_ENC_IOCTL_RW_REG 0x00007816u     /* _IO('x',22), :637 */

/* Decoder commands, for the decode direction (jpeg_drv.h:609-624). The decoder is not implemented
 * by this component yet; the numbers are recorded here so the SPEC can name them. The CONFIG size
 * field is sizeof(JPEG_DEC_DRV_IN) as the *caller's* header computes it and has not been verified
 * for this kernel; do not use these numbers without checking them first. */
#define JPEG_DEC_IOCTL_INIT 0x00007801u         /* _IO('x',1) */
#define JPEG_DEC_IOCTL_START 0x00007804u        /* _IO('x',4) */
#define JPEG_DEC_IOCTL_DEINIT 0x00007806u       /* _IO('x',6) */

/* Per-open state word the driver keeps in file->private_data (jpeg_open, jpeg_drv.c:1176-1197). */
#define JPEG_STATUS_NONE 0u
#define JPEG_STATUS_DEC_PROCESS 1u /* JPEG_DEC_PROCESS, jpeg_drv.c:105 */
#define JPEG_STATUS_ENC_PROCESS 2u /* JPEG_ENC_PROCESS, jpeg_drv.c:106 */

/* JPEG_ENC_DRV_IN, 64 bytes, ARM32 layout (jpeg_drv.h:499-526). All addresses are physical. */
struct jpeg_enc_drv_in {
    uint32_t dstBufferAddr;      /* +0  out buffer; driver masks & ~0xF (jpeg_drv_enc.c:368) */
    uint32_t dstBufferSize;      /* +4  must be >= 624 or CONFIG fails (:354-357) */
    uint32_t encWidth;           /* +8  <= 65535 (:250-253) */
    uint32_t encHeight;         /* +12 */
    uint8_t  enableEXIF;        /* +16  1 = JFIF/EXIF header mode (:377-389) */
    uint8_t  allocBuffer;       /* +17  unused by the driver */
    uint16_t pad0;
    uint32_t encQuality;        /* +20  low 16 bits of the QUALITY register (:231-244) */
    uint32_t encFormat;         /* +24  0=YUYV 1=YVYU 2=NV12 3=NV21 (:202-220); others fail */
    uint32_t disableGMC;        /* +28  not supported by the hardware */
    uint32_t restartInterval;   /* +32  MCU count between restart markers (:323-337) */
    uint32_t srcBufferAddr;     /* +36  luma plane, physical */
    uint32_t srcChromaAddr;     /* +40  chroma plane, physical */
    uint32_t imgStride;         /* +44  bytes per image row; 16-aligned (:309-320) */
    uint32_t memStride;         /* +48  bytes per memory row; 16-aligned (:295-307) */
    uint32_t totalEncDU;        /* +52  DU count - 1 as the stock library sends it; must be >= 4
                                 *   (jpeg_drv_enc.c:262-269) */
    uint32_t dstBufAddrOffset;  /* +56  written to OFFSET_ADDR masked & ~0xF (:364) */
    uint32_t dstBufAddrOffsetMask; /* +60 written to BYTE_OFFSET_MASK masked & 0xF (:366) */
};

/* The compat WAIT block a 32-bit caller passes, 16 bytes (jpeg_drv.h:557-562). The driver copies
 * the three results through the pointers, not into the block (jpeg_drv.c:929-941). */
struct jpeg_enc_wait32 {
    int32_t  timeout_ms;   /* +0  converted to jiffies at jpeg_drv.c:906 */
    uint32_t fileSize;     /* +4  pointer to u32 out */
    uint32_t result;       /* +8  pointer to u32 out */
    uint32_t cycleCount;   /* +12 pointer to u32 out */
};

/* Result codes the driver reports through the WAIT result pointer (jpeg_drv_enc.c:439-455): the
 * interrupt status bits of jpeg_drv_reg.h:74-77. */
#define JPEG_ENC_RESULT_DONE 0u      /* INT_STATUS_DONE (0x01) */
#define JPEG_ENC_RESULT_STALL 1u     /* INT_STATUS_STALL (0x02): out buffer too small */
#define JPEG_ENC_RESULT_VCODEC_IRQ 2u /* INT_STATUS_VCODEC_IRQ (0x10) */
#define JPEG_ENC_RESULT_OTHER 3u     /* no status bit set, e.g. after a timeout */

/* encFormat values (JpegDrvEncYUVFormat, jpeg_drv_common.h:22-27). */
#define JPEG_ENC_FORMAT_YUYV 0u
#define JPEG_ENC_FORMAT_YVYU 1u
#define JPEG_ENC_FORMAT_NV12 2u
#define JPEG_ENC_FORMAT_NV21 3u

/* encQuality values (JpegDrvEncQuality, jpeg_drv_common.h:29-46). These are table indices, not a
 * 0-100 scale; 8 and 0xC are rejected by jpeg_drv_enc_set_quality (jpeg_drv_enc.c:235-237). */
#define JPEG_ENC_QUALITY_Q60 0x0u
#define JPEG_ENC_QUALITY_Q80 0x1u
#define JPEG_ENC_QUALITY_Q90 0x2u
#define JPEG_ENC_QUALITY_Q95 0x3u
#define JPEG_ENC_QUALITY_Q39 0x4u
#define JPEG_ENC_QUALITY_Q68 0x5u
#define JPEG_ENC_QUALITY_Q84 0x6u
#define JPEG_ENC_QUALITY_Q92 0x7u
#define JPEG_ENC_QUALITY_Q48 0x9u
#define JPEG_ENC_QUALITY_Q74 0xau
#define JPEG_ENC_QUALITY_Q87 0xbu
#define JPEG_ENC_QUALITY_Q34 0xdu
#define JPEG_ENC_QUALITY_Q64 0xeu
#define JPEG_ENC_QUALITY_Q82 0xfu

#endif /* MTKOSS_JPEG_H */
