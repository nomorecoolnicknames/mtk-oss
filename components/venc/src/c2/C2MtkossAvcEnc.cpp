// SPDX-License-Identifier: Apache-2.0
#define LOG_TAG "C2MtkossAvcEnc"
#include <log/log.h>

#include <string.h>

#include <system/graphics.h>

#include <media/stagefright/foundation/MediaDefs.h>

#include <C2Config.h>
#include <SimpleC2Interface.h>

#include "C2MtkossAvcEnc.h"

namespace android {

namespace {

/* The driver's proven parameter grid (SPEC.md 8, src/venc_drv.c
 * params_supported); the interface refuses everything outside it rather
 * than letting the first frame fail. */
constexpr uint32_t kMinWidth = 128;
constexpr uint32_t kMaxWidth = 1600;
constexpr uint32_t kMinHeight = 100;
constexpr uint32_t kMaxHeight = 480;
constexpr uint32_t kMinBitrate = 64000;    /* bps, SPEC.md 8.6 */
constexpr uint32_t kMaxBitrate = 2000000;
constexpr uint32_t kMinIntra = 1;         /* frames */
constexpr uint32_t kMaxIntra = 60;

/* The driver's profile enum values (venc_drv_if_public.h): bitmask, not
 * the C2Config profile numbers. */
constexpr uint32_t kProfileBaseline = 1;
constexpr uint32_t kProfileMain = 4;
constexpr uint32_t kProfileHigh = 16;

}  // namespace

class C2MtkossAvcEnc::IntfImpl : public SimpleInterface<void>::BaseParams {
  public:
    explicit IntfImpl(const std::shared_ptr<C2ReflectorHelper> &helper, const C2String &name)
        : SimpleInterface<void>::BaseParams(
                  helper, name, C2Component::KIND_ENCODER, C2Component::DOMAIN_VIDEO,
                  MEDIA_MIMETYPE_VIDEO_AVC) {
        noPrivateBuffers();
        noInputReferences();
        noOutputReferences();
        noTimeStretch();
        setDerivedInstance(this);

        addParameter(DefineParam(mUsage, C2_PARAMKEY_INPUT_STREAM_USAGE)
                             .withConstValue(new C2StreamUsageTuning::input(
                                     0u, (uint64_t)C2MemoryUsage::CPU_READ))
                             .build());

        addParameter(DefineParam(mAttrib, C2_PARAMKEY_COMPONENT_ATTRIBUTES)
                             .withConstValue(new C2ComponentAttributesSetting(
                                     C2Component::ATTRIB_IS_TEMPORAL))
                             .build());

        addParameter(DefineParam(mSize, C2_PARAMKEY_PICTURE_SIZE)
                             .withDefault(new C2StreamPictureSizeInfo::input(0u, 320, 240))
                             .withFields({
                                     C2F(mSize, width).inRange(kMinWidth, kMaxWidth, 2),
                                     C2F(mSize, height).inRange(kMinHeight, kMaxHeight, 2),
                             })
                             .withSetter(SizeSetter)
                             .build());

        addParameter(DefineParam(mMaxSize, C2_PARAMKEY_MAX_PICTURE_SIZE)
                             .withDefault(new C2StreamMaxPictureSizeTuning::input(
                                     0u, kMaxWidth, kMaxHeight))
                             .withFields({
                                     C2F(mMaxSize, width).inRange(kMinWidth, kMaxWidth, 2),
                                     C2F(mMaxSize, height).inRange(kMinHeight, kMaxHeight, 2),
                             })
                             .withSetter(MaxPictureSizeSetter, mSize)
                             .build());

        addParameter(DefineParam(mMaxInputSize, C2_PARAMKEY_INPUT_MAX_BUFFER_SIZE)
                             .withDefault(new C2StreamMaxBufferSizeInfo::input(
                                     0u, kMaxWidth * kMaxHeight * 3 / 2))
                             .withFields({C2F(mMaxInputSize, value).any()})
                             .calculatedAs(MaxInputSizeSetter, mMaxSize)
                             .build());

        /* Only 15 and 30 fps are proven (SPEC.md 8.2, the 0x4c word); the
         * stock driver's enum lists more rates, but no register evidence
         * exists for them. */
        addParameter(DefineParam(mFrameRate, C2_PARAMKEY_FRAME_RATE)
                             .withDefault(new C2StreamFrameRateInfo::output(0u, 30.0))
                             .withFields({C2F(mFrameRate, value).oneOf({15.0, 30.0})})
                             .withSetter(Setter<decltype(*mFrameRate)>::StrictValueWithNoDeps)
                             .build());

        addParameter(DefineParam(mBitrate, C2_PARAMKEY_BITRATE)
                             .withDefault(new C2StreamBitrateInfo::output(0u, 384000))
                             .withFields({C2F(mBitrate, value).inRange(kMinBitrate, kMaxBitrate)})
                             .withSetter(Setter<decltype(*mBitrate)>::StrictValueWithNoDeps)
                             .build());

        /* The intra period as a time, the way apps configure it; the driver
         * takes a frame count, mapped with the configured frame rate. */
        addParameter(DefineParam(mSyncFramePeriod, C2_PARAMKEY_SYNC_FRAME_INTERVAL)
                             .withDefault(new C2StreamSyncFrameIntervalTuning::output(0u, 1000000))
                             .withFields({C2F(mSyncFramePeriod, value).any()})
                             .withSetter(SyncFramePeriodSetter, mFrameRate)
                             .build());

        addParameter(DefineParam(mProfileLevel, C2_PARAMKEY_PROFILE_LEVEL)
                             .withDefault(new C2StreamProfileLevelInfo::output(
                                     0u, C2Config::PROFILE_AVC_BASELINE, C2Config::LEVEL_AVC_3_1))
                             .withFields({
                                     C2F(mProfileLevel, profile)
                                             .oneOf({C2Config::PROFILE_AVC_BASELINE,
                                                     C2Config::PROFILE_AVC_MAIN,
                                                     C2Config::PROFILE_AVC_HIGH}),
                                     /* The SPS the driver writes always
                                      * carries level_idc 31 (SPEC.md 9,
                                      * open question 7), whatever u4Level
                                      * says — so 3.1 is the only level this
                                      * component can honestly advertise. */
                                     C2F(mProfileLevel, level)
                                             .equalTo(C2Config::LEVEL_AVC_3_1),
                             })
                             .withSetter(ProfileLevelSetter)
                             .build());

        /* YV12 and YCBCR_420_888 are what the framework's mapper produces
         * for every app-level YUV420 color format (Codec2Mapper.cpp:960-967);
         * the copy in copyFrame() reads the mapped layout, so planar and
         * semi-planar buffers both work (SPEC.md 8.5, 11.2). */
        addParameter(DefineParam(mPixelFormat, C2_PARAMKEY_PIXEL_FORMAT)
                             .withDefault(new C2StreamPixelFormatInfo::input(
                                     0u, HAL_PIXEL_FORMAT_YV12))
                             .withFields({
                                     C2F(mPixelFormat, value)
                                             .oneOf({HAL_PIXEL_FORMAT_YV12,
                                                     HAL_PIXEL_FORMAT_YCBCR_420_888}),
                             })
                             .withSetter(Setter<decltype(*mPixelFormat)>::StrictValueWithNoDeps)
                             .build());

        /* No B frames and no reordering: the input delay is zero. */
        addParameter(DefineParam(mInputDelay, C2_PARAMKEY_INPUT_DELAY)
                             .withConstValue(new C2PortActualDelayTuning::input(0u))
                             .build());
    }

    virtual ~IntfImpl() = default;

    bool getSize(uint32_t *width, uint32_t *height) const {
        *width = mSize->width;
        *height = mSize->height;
        return true;
    }
    uint32_t getFps() const { return (uint32_t)(mFrameRate->value + 0.5); }
    uint32_t getBitrate() const { return mBitrate->value; }
    uint32_t getIntraFrames() const {
        /* The setter checked the range against the frame rate; recompute
         * the same mapping here. */
        double frames = (double)mSyncFramePeriod->value * mFrameRate->value / 1000000.0;
        return (uint32_t)(frames + 0.5);
    }
    uint32_t getProfileEnum() const {
        switch (mProfileLevel->profile) {
            case C2Config::PROFILE_AVC_MAIN:
                return kProfileMain;
            case C2Config::PROFILE_AVC_HIGH:
                return kProfileHigh;
            default:
                return kProfileBaseline;
        }
    }

  private:
    static C2R SizeSetter(bool /* mayBlock */, const C2P<C2StreamPictureSizeInfo::input> &oldMe,
                          C2P<C2StreamPictureSizeInfo::input> &me) {
        C2R res = C2R::Ok();
        if (!me.F(me.v.width).supportsAtAll(me.v.width)) {
            res = res.plus(C2SettingResultBuilder::BadValue(me.F(me.v.width)));
            me.set().width = oldMe.v.width;
        }
        if (!me.F(me.v.height).supportsAtAll(me.v.height)) {
            res = res.plus(C2SettingResultBuilder::BadValue(me.F(me.v.height)));
            me.set().height = oldMe.v.height;
        }
        return res;
    }

    static C2R MaxPictureSizeSetter(bool /* mayBlock */,
                                    C2P<C2StreamMaxPictureSizeTuning::input> &me,
                                    const C2P<C2StreamPictureSizeInfo::input> &size) {
        me.set().width = c2_max(me.v.width, size.v.width);
        me.set().height = c2_max(me.v.height, size.v.height);
        return C2R::Ok();
    }

    static C2R MaxInputSizeSetter(bool /* mayBlock */,
                                  C2P<C2StreamMaxBufferSizeInfo::input> &me,
                                  const C2P<C2StreamMaxPictureSizeTuning::input> &maxSize) {
        /* One and a half bytes per luma sample is the size a flexible
         * YUV420 input buffer has; the component's own frame buffer is
         * allocated by the driver wrapper, not from this number. */
        me.set().value = maxSize.v.width * maxSize.v.height * 3 / 2;
        return C2R::Ok();
    }

    static C2R SyncFramePeriodSetter(bool /* mayBlock */,
                                     const C2P<C2StreamSyncFrameIntervalTuning::output> &oldMe,
                                     C2P<C2StreamSyncFrameIntervalTuning::output> &me,
                                     const C2P<C2StreamFrameRateInfo::output> &fps) {
        double frames = (double)me.v.value * fps.v.value / 1000000.0;
        uint32_t count = (uint32_t)(frames + 0.5);
        if (count < kMinIntra || count > kMaxIntra) {
            /* The driver's proven intra range is 1..60 frames (SPEC.md 8). */
            me.set().value = oldMe.v.value;
            return C2R::Ok().plus(C2SettingResultBuilder::BadValue(me.F(me.v.value)));
        }
        return C2R::Ok();
    }

    static C2R ProfileLevelSetter(bool /* mayBlock */,
                                  C2P<C2StreamProfileLevelInfo::output> &me) {
        C2R res = C2R::Ok();
        if (!me.F(me.v.profile).supportsAtAll(me.v.profile)) {
            res = res.plus(C2SettingResultBuilder::BadValue(me.F(me.v.profile)));
            me.set().profile = C2Config::PROFILE_AVC_BASELINE;
        }
        if (!me.F(me.v.level).supportsAtAll(me.v.level)) {
            res = res.plus(C2SettingResultBuilder::BadValue(me.F(me.v.level)));
            me.set().level = C2Config::LEVEL_AVC_3_1;
        }
        return res;
    }

    std::shared_ptr<C2StreamUsageTuning::input> mUsage;
    std::shared_ptr<C2ComponentAttributesSetting> mAttrib;
    std::shared_ptr<C2StreamPictureSizeInfo::input> mSize;
    std::shared_ptr<C2StreamMaxPictureSizeTuning::input> mMaxSize;
    std::shared_ptr<C2StreamMaxBufferSizeInfo::input> mMaxInputSize;
    std::shared_ptr<C2StreamFrameRateInfo::output> mFrameRate;
    std::shared_ptr<C2StreamBitrateInfo::output> mBitrate;
    std::shared_ptr<C2StreamSyncFrameIntervalTuning::output> mSyncFramePeriod;
    std::shared_ptr<C2StreamProfileLevelInfo::output> mProfileLevel;
    std::shared_ptr<C2StreamPixelFormatInfo::input> mPixelFormat;
    std::shared_ptr<C2PortActualDelayTuning::input> mInputDelay;
};

std::shared_ptr<C2Component> C2MtkossAvcEnc::Create(
        const std::shared_ptr<C2ReflectorHelper> &helper, const C2String &name,
        c2_node_id_t id) {
    std::shared_ptr<IntfImpl> intfImpl = std::make_shared<IntfImpl>(helper, name);
    return std::shared_ptr<C2Component>(new C2MtkossAvcEnc(name.c_str(), id, intfImpl));
}

c2_status_t C2MtkossAvcEnc::CreateInterface(
        const std::shared_ptr<C2ReflectorHelper> &helper, const C2String &name, c2_node_id_t id,
        std::shared_ptr<C2ComponentInterface> *const interface) {
    *interface = std::make_shared<SimpleInterface<IntfImpl> >(
            name.c_str(), id, std::make_shared<IntfImpl>(helper, name));
    return C2_OK;
}

C2MtkossAvcEnc::C2MtkossAvcEnc(const char *name, c2_node_id_t id,
                               const std::shared_ptr<IntfImpl> &intfImpl)
    : SimpleC2Component(std::make_shared<SimpleInterface<IntfImpl> >(name, id, intfImpl)),
      mIntf(intfImpl),
      mRunning(false),
      mError(false),
      mHeaderPending(false) {}

C2MtkossAvcEnc::~C2MtkossAvcEnc() {
    onRelease();
}

c2_status_t C2MtkossAvcEnc::onInit() {
    mError = false;
    mRunning = true;
    return C2_OK;
}

c2_status_t C2MtkossAvcEnc::onStop() {
    mCore.release();
    mRunning = false;
    mHeaderPending = false;
    return C2_OK;
}

void C2MtkossAvcEnc::onReset() {
    mCore.release();
    mHeaderPending = false;
    mError = false;
}

void C2MtkossAvcEnc::onRelease() {
    mCore.release();
    mRunning = false;
    mHeaderPending = false;
}

c2_status_t C2MtkossAvcEnc::onFlush_sm() {
    /* Encoding is synchronous inside process(); nothing is in flight. */
    mError = false;
    return C2_OK;
}

bool C2MtkossAvcEnc::configure() {
    IntfImpl::Lock lock = mIntf->lock();
    uint32_t width = 0, height = 0;
    mIntf->getSize(&width, &height);
    uint32_t fps = mIntf->getFps();
    uint32_t bitrate = mIntf->getBitrate();
    uint32_t intra = mIntf->getIntraFrames();
    uint32_t profile = mIntf->getProfileEnum();
    lock.unlock();

    if (!mCore.init(width, height, fps, bitrate, intra, profile)) {
        ALOGE("cannot start the driver for %ux%u %u fps %u bps intra %u profile %u",
              width, height, fps, bitrate, intra, profile);
        return false;
    }
    mHeaderPending = true;
    return true;
}

bool C2MtkossAvcEnc::copyFrame(const C2GraphicView &view) {
    const C2PlanarLayout &layout = view.layout();
    uint32_t w = mCore.width();
    uint32_t h = mCore.height();

    if (layout.type != C2PlanarLayout::TYPE_YUV) {
        ALOGE("input layout type %d is not YUV", (int)layout.type);
        return false;
    }
    if (view.width() < w || view.height() < h) {
        ALOGE("input view %ux%u smaller than the configured %ux%u", view.width(), view.height(),
              w, h);
        return false;
    }
    /* w and h are even (the interface steps by 2), so the chroma planes
     * have exactly w/2 samples and h/2 rows. */
    const C2PlaneInfo &yInfo = layout.planes[C2PlanarLayout::PLANE_Y];
    const C2PlaneInfo &uInfo = layout.planes[C2PlanarLayout::PLANE_U];
    const C2PlaneInfo &vInfo = layout.planes[C2PlanarLayout::PLANE_V];
    if (yInfo.colInc != 1 || yInfo.rowInc < (int32_t)w ||
        (uInfo.colInc != 1 && uInfo.colInc != 2) ||
        (vInfo.colInc != 1 && vInfo.colInc != 2) ||
        uInfo.rowInc < (int32_t)(w / 2) * uInfo.colInc ||
        vInfo.rowInc < (int32_t)(w / 2) * vInfo.colInc) {
        ALOGE("unexpected input plane geometry");
        return false;
    }
    const uint8_t *srcY = view.data()[C2PlanarLayout::PLANE_Y];
    const uint8_t *srcU = view.data()[C2PlanarLayout::PLANE_U];
    const uint8_t *srcV = view.data()[C2PlanarLayout::PLANE_V];
    if (!srcY || !srcU || !srcV) {
        ALOGE("input view has no plane data");
        return false;
    }

    uint8_t *dstY = mCore.frameY();
    for (uint32_t row = 0; row < h; row++) {
        memcpy(dstY + row * mCore.lumaStride(), srcY + row * yInfo.rowInc, w);
    }
    /* Chroma: the layout's column increment is 1 for planar and 2 for
     * semi-planar input, and the U/V data pointers already sit on their
     * own samples (NV12 and NV21 alike), so one loop covers both
     * (SPEC.md 8.5, 11.2). */
    uint8_t *dstV = mCore.frameV();
    uint8_t *dstU = mCore.frameU();
    size_t cStride = mCore.chromaStride();
    for (uint32_t row = 0; row < h / 2; row++) {
        const uint8_t *uRow = srcU + row * uInfo.rowInc;
        const uint8_t *vRow = srcV + row * vInfo.rowInc;
        uint8_t *du = dstU + row * cStride;
        uint8_t *dv = dstV + row * cStride;
        for (uint32_t col = 0; col < w / 2; col++) {
            du[col] = uRow[col * uInfo.colInc];
            dv[col] = vRow[col * vInfo.colInc];
        }
    }
    return true;
}

void C2MtkossAvcEnc::finishError(const std::unique_ptr<C2Work> &work, c2_status_t result) {
    work->result = result;
    work->workletsProcessed = work->worklets.size();
}

void C2MtkossAvcEnc::process(const std::unique_ptr<C2Work> &work,
                             const std::shared_ptr<C2BlockPool> &pool) {
    work->result = C2_OK;
    work->workletsProcessed = 0u;

    if (mError) {
        finishError(work, C2_BAD_VALUE);
        return;
    }
    if (!mRunning) {
        finishError(work, C2_NO_INIT);
        return;
    }
    if (!mCore.initialized() && !configure()) {
        mError = true;
        finishError(work, C2_NO_INIT);
        return;
    }

    /* The SPS/PPS ride on the first work as a config update, the way
     * C2SoftAvcEnc emits its header (SPEC.md 9). */
    if (mHeaderPending) {
        size_t n = mCore.writeHeader();
        if (n == 0) {
            mError = true;
            finishError(work, C2_CORRUPTED);
            return;
        }
        std::unique_ptr<C2StreamInitDataInfo::output> csd =
                C2StreamInitDataInfo::output::AllocUnique(n, 0u);
        if (!csd) {
            mError = true;
            finishError(work, C2_NO_MEMORY);
            return;
        }
        memcpy(csd->m.value, mCore.bitstream(), n);
        work->worklets.front()->output.configUpdate.push_back(std::move(csd));
        mHeaderPending = false;
    }

    bool eos = (work->input.flags & C2FrameData::FLAG_END_OF_STREAM) != 0;
    if (work->input.buffers.empty()) {
        /* A header-only work, or the end of stream after the last frame;
         * there is nothing left in the component either way. */
        work->worklets.front()->output.flags =
                eos ? C2FrameData::FLAG_END_OF_STREAM : (C2FrameData::flags_t)0;
        work->worklets.front()->output.ordinal = work->input.ordinal;
        work->workletsProcessed = 1u;
        return;
    }

    C2GraphicView view = work->input.buffers[0]->data().graphicBlocks().front().map().get();
    if (view.error() != C2_OK) {
        ALOGE("input map failed: %d", view.error());
        finishError(work, (c2_status_t)view.error());
        return;
    }
    if (!copyFrame(view)) {
        mError = true;
        finishError(work, C2_CORRUPTED);
        return;
    }

    bool isKey = false;
    if (!mCore.encodeFrame(&isKey)) {
        mError = true;
        finishError(work, C2_CORRUPTED);
        return;
    }

    C2MemoryUsage usage = {C2MemoryUsage::CPU_READ, C2MemoryUsage::CPU_WRITE};
    std::shared_ptr<C2LinearBlock> block;
    c2_status_t err = pool->fetchLinearBlock(mCore.bitstreamSize(), usage, &block);
    if (err != C2_OK) {
        ALOGE("no output block for %zu bytes: %d", mCore.bitstreamSize(), err);
        finishError(work, err);
        return;
    }
    C2WriteView wView = block->map().get();
    if (wView.error() != C2_OK || wView.capacity() < mCore.bitstreamSize()) {
        finishError(work, C2_NO_MEMORY);
        return;
    }
    memcpy(wView.base(), mCore.bitstream(), mCore.bitstreamSize());

    std::shared_ptr<C2Buffer> buffer = createLinearBuffer(block, 0, mCore.bitstreamSize());
    if (isKey) {
        buffer->setInfo(std::make_shared<C2StreamPictureTypeMaskInfo::output>(
                0u /* stream id */, C2Config::SYNC_FRAME));
    }
    work->worklets.front()->output.flags =
            eos ? C2FrameData::FLAG_END_OF_STREAM : (C2FrameData::flags_t)0;
    work->worklets.front()->output.buffers.clear();
    work->worklets.front()->output.buffers.push_back(buffer);
    work->worklets.front()->output.ordinal = work->input.ordinal;
    work->workletsProcessed = 1u;
}

c2_status_t C2MtkossAvcEnc::drain(uint32_t drainMode,
                                  const std::shared_ptr<C2BlockPool> &pool) {
    (void)pool;
    if (drainMode == NO_DRAIN) {
        return C2_OK;
    }
    if (drainMode != DRAIN_COMPONENT_WITH_EOS) {
        return C2_OMITTED;
    }
    /* Everything is encoded synchronously in process(); the end of stream
     * rides on the last work itself. */
    return C2_OK;
}

}  // namespace android
