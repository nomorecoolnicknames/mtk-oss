// SPDX-License-Identifier: Apache-2.0
/*
 * The open H.264 encoder driver, wrapped for the Codec2 component.
 *
 * Everything that talks to the driver lives here, so the component itself
 * only moves pixels and the differential tests can drive this class without
 * Codec2 (SPEC.md sections 8-10).  The class owns one driver handle, the
 * input frame buffer and the bitstream buffer; both buffers are allocated
 * through the driver's own eVideoMemAlloc so the driver's by-handle cache
 * maintenance finds them (SPEC.md 11.1, src/venc_drv.c alloc_find).
 *
 * The frame buffer layout is the one the driver programs into the engine
 * (SPEC.md 8.4): Y at offset 0 with stride width, V at width*height, U after
 * the V plane, both chroma planes with stride align16(width/2) and height/2
 * rows.  Callers copy into frameY/frameV/frameU with those strides.
 */
#ifndef MTKOSS_VEN_CORE_H
#define MTKOSS_VEN_CORE_H

#include <stddef.h>
#include <stdint.h>

#include "venc_drv_if.h"

namespace android {

class MtkossVenCore {
  public:
    MtkossVenCore();
    ~MtkossVenCore();

    /* Creates, inits and configures the driver and allocates the frame and
     * bitstream buffers.  The parameter ranges are the driver's proven grid
     * (SPEC.md 8, src/venc_drv.c params_supported): width 128..1600, height
     * 100..480, fps 15 or 30, bitrate 64000..2000000 bps (SPEC.md 8.6),
     * intra period 1..60 frames, profile the driver's enum (1 baseline,
     * 4 main, 16 high).  Returns false without changing state on failure. */
    bool init(uint32_t width, uint32_t height, uint32_t fps, uint32_t bitrate,
              uint32_t intraFrames, uint32_t profileEnum);

    /* Deinit and release the driver, free both buffers.  Safe to call on an
     * uninitialized core. */
    void release();

    bool initialized() const { return mHandle != 0; }
    uint32_t width() const { return mWidth; }
    uint32_t height() const { return mHeight; }

    /* The frame buffer planes and their strides (SPEC.md 8.4). */
    uint8_t *frameY() const { return mFrameVa; }
    uint8_t *frameV() const { return mFrameVa + mWidth * mHeight; }
    uint8_t *frameU() const { return frameV() + (mHeight / 2) * chromaStride(); }
    size_t lumaStride() const { return mWidth; }
    size_t chromaStride() const { return (mWidth / 2 + 15) & ~15u; }

    /* Writes SPS+PPS into the bitstream buffer with the CPU (the driver's
     * ENCODE_SEQUENCE_HEADER, SPEC.md 9) and returns the byte count, or 0. */
    size_t writeHeader();

    /* Encodes the frame currently in the frame buffer.  On success the
     * produced bytes are in bitstream()/bitstreamSize() and *isKey tells
     * whether the frame is an IDR. */
    bool encodeFrame(bool *isKey);

    const uint8_t *bitstream() const { return mBsVa; }
    size_t bitstreamSize() const { return mBsSize; }
    size_t bitstreamCapacity() const { return mBsCapacity; }

  private:
    MtkossVenCore(const MtkossVenCore &) = delete;
    MtkossVenCore &operator=(const MtkossVenCore &) = delete;

    bool allocBuffers();

    VAL_HANDLE_T mHandle;
    VAL_MEMORY_T mFrmMem;
    VAL_MEMORY_T mBsMem;
    VENC_DRV_PARAM_FRM_BUF_T mFrmBuf;
    VENC_DRV_PARAM_BS_BUF_T mBsBuf;
    uint8_t *mFrameVa;
    uint8_t *mBsVa;
    size_t mBsCapacity;
    size_t mBsSize;
    uint32_t mWidth;
    uint32_t mHeight;
};

}  // namespace android

#endif  // MTKOSS_VEN_CORE_H
