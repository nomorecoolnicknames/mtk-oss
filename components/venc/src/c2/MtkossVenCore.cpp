// SPDX-License-Identifier: Apache-2.0
#define LOG_TAG "MtkossVenCore"
#include <log/log.h>

#include <string.h>

#include "MtkossVenCore.h"

namespace android {

namespace {

/* The bitstream buffer capacity: one byte per luma sample, at least the
 * 256 KiB the probe harness used (tests/probe/enc2_t.c).  What the engine
 * does when a frame does not fit is unknown — the emulated kernel scripts
 * the produced sizes, so no test can catch an overflow; NOTES.md lists it
 * as a phone-test checkpoint. */
size_t bitstream_capacity(uint32_t w, uint32_t h) {
    size_t bySample = (size_t)w * h;
    return bySample > 256 * 1024 ? bySample : 256 * 1024;
}

}  // namespace

MtkossVenCore::MtkossVenCore()
    : mHandle(0),
      mFrameVa(nullptr),
      mBsVa(nullptr),
      mBsCapacity(0),
      mBsSize(0),
      mWidth(0),
      mHeight(0) {
    memset(&mFrmMem, 0, sizeof mFrmMem);
    memset(&mBsMem, 0, sizeof mBsMem);
    memset(&mFrmBuf, 0, sizeof mFrmBuf);
    memset(&mBsBuf, 0, sizeof mBsBuf);
}

MtkossVenCore::~MtkossVenCore() {
    release();
}

bool MtkossVenCore::allocBuffers() {
    /* Frame buffer: the YV12 layout of SPEC.md 8.4 with bufW = width,
     * bufH = height (the diagonal every probe used, SPEC.md 11.5):
     * Y width*height, then V and U with (height/2) rows of
     * align16(width/2) each. */
    size_t frameBytes = (size_t)mWidth * mHeight +
                        2 * (mHeight / 2) * ((mWidth / 2 + 15) & ~15u);

    memset(&mFrmMem, 0, sizeof mFrmMem);
    mFrmMem.eMemType = VAL_MEM_TYPE_FOR_HW_CACHEABLE;
    mFrmMem.eMemCodec = VAL_MEM_CODEC_FOR_VENC;
    mFrmMem.u4MemSize = frameBytes;
    /* Page alignment, the one the probe harness proved with both drivers
     * (tests/probe/enc2_t.c alloc_buf). */
    mFrmMem.eAlignment = VAL_MEM_ALIGN_4K;
    if (eVideoMemAlloc(&mFrmMem, sizeof mFrmMem) != VAL_RESULT_NO_ERROR) {
        ALOGE("cannot allocate the %zu-byte frame buffer", frameBytes);
        return false;
    }

    memset(&mBsMem, 0, sizeof mBsMem);
    mBsMem.eMemType = VAL_MEM_TYPE_FOR_HW_CACHEABLE;
    mBsMem.eMemCodec = VAL_MEM_CODEC_FOR_VENC;
    mBsMem.u4MemSize = bitstream_capacity(mWidth, mHeight);
    mBsMem.eAlignment = VAL_MEM_ALIGN_4K;
    if (eVideoMemAlloc(&mBsMem, sizeof mBsMem) != VAL_RESULT_NO_ERROR) {
        ALOGE("cannot allocate the bitstream buffer");
        eVideoMemFree(&mFrmMem, sizeof mFrmMem);
        memset(&mFrmMem, 0, sizeof mFrmMem);
        return false;
    }

    mFrameVa = (uint8_t *)mFrmMem.pvMemVa;
    mBsVa = (uint8_t *)mBsMem.pvMemVa;
    mBsCapacity = mBsMem.u4MemSize;

    memset(&mFrmBuf, 0, sizeof mFrmBuf);
    mFrmBuf.rFrmBufAddr.u4VA = (VAL_ULONG_T)mFrameVa;
    mFrmBuf.rFrmBufAddr.u4PA = (VAL_ULONG_T)mFrmMem.pvMemPa;
    mFrmBuf.rFrmBufAddr.u4Size = frameBytes;

    memset(&mBsBuf, 0, sizeof mBsBuf);
    mBsBuf.rBSAddr.u4VA = (VAL_ULONG_T)mBsVa;
    mBsBuf.rBSAddr.u4PA = (VAL_ULONG_T)mBsMem.pvMemPa;
    mBsBuf.rBSAddr.u4Size = mBsCapacity;
    mBsBuf.u4BSStartVA = (VAL_ULONG_T)mBsVa;
    mBsBuf.u4BSSize = mBsCapacity;
    return true;
}

bool MtkossVenCore::init(uint32_t width, uint32_t height, uint32_t fps, uint32_t bitrate,
                         uint32_t intraFrames, uint32_t profileEnum) {
    if (mHandle != 0) {
        ALOGE("already initialized");
        return false;
    }

    VAL_HANDLE_T handle = 0;
    if (eVEncDrvCreate(&handle, VENC_DRV_VIDEO_FORMAT_H264) != VENC_DRV_MRESULT_OK) {
        ALOGE("eVEncDrvCreate failed");
        return false;
    }
    if (eVEncDrvInit(handle) != VENC_DRV_MRESULT_OK) {
        ALOGE("eVEncDrvInit failed");
        eVEncDrvRelease(handle, VENC_DRV_VIDEO_FORMAT_H264);
        return false;
    }

    /* setParam before the buffers exist is fine — the driver allocates its
     * work buffers itself (SPEC.md 4); the frame and bitstream buffers are
     * the caller's, allocated here through eVideoMemAlloc. */
    VENC_DRV_PARAM_ENC_T enc;
    VENC_DRV_PARAM_ENC_EXTRA_T extra;
    memset(&enc, 0, sizeof enc);
    memset(&extra, 0, sizeof extra);
    enc.eVEncFormat = VENC_DRV_YUV_FORMAT_YV12;
    enc.u4Profile = profileEnum;
    enc.u4Level = VENC_DRV_VIDEO_LEVEL_3_1;
    enc.u4Width = width;
    enc.u4Height = height;
    enc.u4BufWidth = width;
    enc.u4BufHeight = height;
    enc.u4NumPFrm = intraFrames > 0 ? intraFrames - 1 : 0;
    enc.u4NumBFrm = 0;
    enc.eFrameRate = fps == 15 ? VENC_DRV_FRAME_RATE_15 : VENC_DRV_FRAME_RATE_30;
    enc.fgInterlace = 0;
    enc.pvExtraEnc = &extra;
    enc.fgUseMCI = 0;
    enc.fgMultiSlice = 0;
    enc.fgMBAFF = 0;
    extra.u4IntraFrameRate = intraFrames;
    extra.u4BitRate = bitrate;              /* bps, SPEC.md 8.6 */
    extra.u4FrameRateQ16 = fps << 16;
    extra.u4UseMBAFF = 0;

    if (eVEncDrvSetParam(handle, VENC_DRV_SET_TYPE_PARAM_ENC, &enc, nullptr) !=
        VENC_DRV_MRESULT_OK) {
        ALOGE("setParam(PARAM_ENC) refused %ux%u %u fps %u bps intra %u profile %u",
              width, height, fps, bitrate, intraFrames, profileEnum);
        eVEncDrvDeInit(handle);
        eVEncDrvRelease(handle, VENC_DRV_VIDEO_FORMAT_H264);
        return false;
    }

    mWidth = width;
    mHeight = height;
    if (!allocBuffers()) {
        eVEncDrvDeInit(handle);
        eVEncDrvRelease(handle, VENC_DRV_VIDEO_FORMAT_H264);
        mWidth = mHeight = 0;
        return false;
    }
    mHandle = handle;
    mBsSize = 0;
    return true;
}

void MtkossVenCore::release() {
    if (mHandle == 0) {
        return;
    }
    eVEncDrvDeInit(mHandle);
    eVEncDrvRelease(mHandle, VENC_DRV_VIDEO_FORMAT_H264);
    mHandle = 0;
    if (mBsMem.pvMemVa) {
        eVideoMemFree(&mBsMem, sizeof mBsMem);
    }
    if (mFrmMem.pvMemVa) {
        eVideoMemFree(&mFrmMem, sizeof mFrmMem);
    }
    memset(&mFrmMem, 0, sizeof mFrmMem);
    memset(&mBsMem, 0, sizeof mBsMem);
    mFrameVa = nullptr;
    mBsVa = nullptr;
    mBsCapacity = mBsSize = 0;
    mWidth = mHeight = 0;
}

size_t MtkossVenCore::writeHeader() {
    if (mHandle == 0) {
        return 0;
    }
    VENC_DRV_DONE_RESULT_T res;
    memset(&res, 0, sizeof res);
    mBsBuf.u4BSSize = mBsCapacity;
    if (eVEncDrvEncode(mHandle, VENC_DRV_START_OPT_ENCODE_SEQUENCE_HEADER, &mFrmBuf, &mBsBuf,
                       &res) != VENC_DRV_MRESULT_OK) {
        ALOGE("sequence header write failed");
        return 0;
    }
    mBsSize = mBsBuf.u4BSSize;
    return mBsSize;
}

bool MtkossVenCore::encodeFrame(bool *isKey) {
    if (mHandle == 0) {
        return false;
    }
    VENC_DRV_DONE_RESULT_T res;
    memset(&res, 0, sizeof res);
    mBsBuf.u4BSSize = mBsCapacity;
    if (eVEncDrvEncode(mHandle, VENC_DRV_START_OPT_ENCODE_FRAME, &mFrmBuf, &mBsBuf, &res) !=
        VENC_DRV_MRESULT_OK) {
        ALOGE("encode failed (msg %d)", (int)res.eMessage);
        return false;
    }
    mBsSize = mBsBuf.u4BSSize;
    if (mBsSize > mBsCapacity) {
        ALOGE("driver reports %zu bytes in a %zu-byte buffer", mBsSize, mBsCapacity);
        return false;
    }
    *isKey = res.fgIsKeyFrm != 0;
    return true;
}

}  // namespace android
