// SPDX-License-Identifier: Apache-2.0
#define LOG_TAG "C2MtkossAvcDec"
#include <log/log.h>

#include <string.h>

#include <system/graphics.h>

#include <media/stagefright/foundation/MediaDefs.h>

#include <C2Config.h>
#include <SimpleC2Interface.h>

#include "MtkossIonPool.h"

#include "C2MtkossAvcDec.h"

namespace android {

namespace {

constexpr uint32_t kMinInputBufferSize = 256 * 1024;
constexpr uint32_t kMaxWidth = 1920;
constexpr uint32_t kMaxHeight = 1088;
constexpr uint32_t kDefaultOutputDelay = 1;

// The driver finishes a picture on the call after the one that queued it, so
// the newest picture is always one behind: hence the delay of one, and hence
// the empty access unit the engine feeds at flush time.
constexpr uint32_t kMaxOutputDelay = 4;

}  // namespace

class C2MtkossAvcDec::IntfImpl : public SimpleInterface<void>::BaseParams {
  public:
    IntfImpl(const std::shared_ptr<C2ReflectorHelper> &helper, const C2String &name)
        : SimpleInterface<void>::BaseParams(
                  helper, name, C2Component::KIND_DECODER, C2Component::DOMAIN_VIDEO,
                  MEDIA_MIMETYPE_VIDEO_AVC) {
        noPrivateBuffers();
        noInputReferences();
        noOutputReferences();
        noInputLatency();
        noTimeStretch();

        addParameter(DefineParam(mOutputDelay, C2_PARAMKEY_OUTPUT_DELAY)
                             .withDefault(new C2PortActualDelayTuning::output(kDefaultOutputDelay))
                             .withFields({C2F(mOutputDelay, value).inRange(0, kMaxOutputDelay)})
                             .withSetter(Setter<decltype(*mOutputDelay)>::StrictValueWithNoDeps)
                             .build());

        addParameter(DefineParam(mSize, C2_PARAMKEY_PICTURE_SIZE)
                             .withDefault(new C2StreamPictureSizeInfo::output(0u, 320, 240))
                             .withFields({
                                     C2F(mSize, width).inRange(2, kMaxWidth, 2),
                                     C2F(mSize, height).inRange(2, kMaxHeight, 2),
                             })
                             .withSetter(SizeSetter)
                             .build());

        addParameter(DefineParam(mMaxSize, C2_PARAMKEY_MAX_PICTURE_SIZE)
                             .withDefault(new C2StreamMaxPictureSizeTuning::output(
                                     0u, kMaxWidth, kMaxHeight))
                             .withFields({
                                     C2F(mSize, width).inRange(2, kMaxWidth, 2),
                                     C2F(mSize, height).inRange(2, kMaxHeight, 2),
                             })
                             .withSetter(MaxPictureSizeSetter, mSize)
                             .build());

        addParameter(DefineParam(mProfileLevel, C2_PARAMKEY_PROFILE_LEVEL)
                             .withDefault(new C2StreamProfileLevelInfo::input(
                                     0u, C2Config::PROFILE_AVC_BASELINE, C2Config::LEVEL_AVC_4))
                             .withFields({
                                     C2F(mProfileLevel, profile)
                                             .oneOf({C2Config::PROFILE_AVC_CONSTRAINED_BASELINE,
                                                     C2Config::PROFILE_AVC_BASELINE,
                                                     C2Config::PROFILE_AVC_MAIN,
                                                     C2Config::PROFILE_AVC_HIGH}),
                                     C2F(mProfileLevel, level)
                                             .oneOf({C2Config::LEVEL_AVC_1,
                                                     C2Config::LEVEL_AVC_1B,
                                                     C2Config::LEVEL_AVC_2,
                                                     C2Config::LEVEL_AVC_2_1,
                                                     C2Config::LEVEL_AVC_3,
                                                     C2Config::LEVEL_AVC_3_1,
                                                     C2Config::LEVEL_AVC_3_2,
                                                     C2Config::LEVEL_AVC_4,
                                                     C2Config::LEVEL_AVC_4_1,
                                                     C2Config::LEVEL_AVC_4_2}),
                             })
                             .withSetter(ProfileLevelSetter)
                             .build());

        addParameter(DefineParam(mMaxInputSize, C2_PARAMKEY_INPUT_MAX_BUFFER_SIZE)
                             .withDefault(new C2StreamMaxBufferSizeInfo::input(
                                     0u, kMinInputBufferSize))
                             .withFields({C2F(mMaxInputSize, value).any()})
                             .calculatedAs(MaxInputSizeSetter, mMaxSize)
                             .build());

        addParameter(DefineParam(mPixelFormat, C2_PARAMKEY_PIXEL_FORMAT)
                             .withConstValue(new C2StreamPixelFormatInfo::output(
                                     0u, HAL_PIXEL_FORMAT_YV12))
                             .build());

        addParameter(DefineParam(mColorInfo, C2_PARAMKEY_CODED_COLOR_INFO)
                             .withConstValue(C2StreamColorInfo::output::AllocShared(
                                     {C2ChromaOffsetStruct::ITU_YUV_420_0()}, 0u, 8u,
                                     C2Color::YUV_420))
                             .build());
        helper->addStructDescriptors<C2ChromaOffsetStruct>();
    }

    bool getSize(uint32_t *width, uint32_t *height) {
        *width = mSize->width;
        *height = mSize->height;
        return true;
    }


  private:
    static C2R SizeSetter(bool /* mayBlock */, const C2P<C2StreamPictureSizeInfo::output> &oldMe,
                          C2P<C2StreamPictureSizeInfo::output> &me) {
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

    static C2R ProfileLevelSetter(bool /* mayBlock */,
                                  C2P<C2StreamProfileLevelInfo::input> &me) {
        // Every profile and level the format lists is accepted: the hardware
        // decodes what its registers are programmed with, and the stream's own
        // SPS decides (SPEC.md section 7).
        (void)me;
        return C2R::Ok();
    }

    static C2R MaxPictureSizeSetter(bool /* mayBlock */,
                                    C2P<C2StreamMaxPictureSizeTuning::output> &me,
                                    const C2P<C2StreamPictureSizeInfo::output> &size) {
        me.set().width = c2_max(me.v.width, size.v.width);
        me.set().height = c2_max(me.v.height, size.v.height);
        return C2R::Ok();
    }

    static C2R MaxInputSizeSetter(bool /* mayBlock */,
                                  C2P<C2StreamMaxBufferSizeInfo::input> &me,
                                  const C2P<C2StreamMaxPictureSizeTuning::output> &maxSize) {
        // Two bytes per luma sample is the compression ratio the stock
        // components assume for AVC.
        me.set().value = c2_max((maxSize.v.width * maxSize.v.height) / 2, kMinInputBufferSize);
        return C2R::Ok();
    }

    std::shared_ptr<C2PortActualDelayTuning::output> mOutputDelay;
    std::shared_ptr<C2StreamPictureSizeInfo::output> mSize;
    std::shared_ptr<C2StreamMaxPictureSizeTuning::output> mMaxSize;
    std::shared_ptr<C2StreamProfileLevelInfo::input> mProfileLevel;
    std::shared_ptr<C2StreamMaxBufferSizeInfo::input> mMaxInputSize;
    std::shared_ptr<C2StreamPixelFormatInfo::output> mPixelFormat;
    std::shared_ptr<C2StreamColorInfo::output> mColorInfo;
};

std::shared_ptr<C2Component> C2MtkossAvcDec::Create(
        const std::shared_ptr<C2ReflectorHelper> &helper, const C2String &name,
        c2_node_id_t id) {
    std::shared_ptr<IntfImpl> intfImpl = std::make_shared<IntfImpl>(helper, name);
    return std::shared_ptr<C2Component>(new C2MtkossAvcDec(name.c_str(), id, intfImpl));
}

c2_status_t C2MtkossAvcDec::CreateInterface(
        const std::shared_ptr<C2ReflectorHelper> &helper, const C2String &name, c2_node_id_t id,
        std::shared_ptr<C2ComponentInterface> *const interface) {
    *interface = std::make_shared<SimpleInterface<IntfImpl> >(
            name.c_str(), id, std::make_shared<IntfImpl>(helper, name));
    return C2_OK;
}

C2MtkossAvcDec::C2MtkossAvcDec(const char *name, c2_node_id_t id,
                               const std::shared_ptr<IntfImpl> &intfImpl)
    : SimpleC2Component(std::make_shared<SimpleInterface<IntfImpl> >(name, id, intfImpl)),
      mIntf(intfImpl),
      mIONPool(new MtkossIonPool()),
      mRunning(false),
      mError(false),
      mWidth(0),
      mHeight(0) {
    mCore.on_output = [this](const MtkossOutput &picture) { onPicture(picture); };
}

C2MtkossAvcDec::~C2MtkossAvcDec() {
    onRelease();
}

c2_status_t C2MtkossAvcDec::onInit() {
    mError = false;
    mRunning = true;
    mPending.clear();
    mCsd.clear();
    return C2_OK;
}

c2_status_t C2MtkossAvcDec::onStop() {
    mCore.release();
    mRunning = false;
    mPending.clear();
    return C2_OK;
}

void C2MtkossAvcDec::onReset() {
    mCore.release();
    mPending.clear();
    mCsd.clear();
    mError = false;
}

void C2MtkossAvcDec::onRelease() {
    mCore.release();
    mRunning = false;
    mPending.clear();
}

c2_status_t C2MtkossAvcDec::onFlush_sm() {
    if (mCore.width()) {
        mCore.flush();
    }
    mPending.clear();
    mError = false;
    return C2_OK;
}

bool C2MtkossAvcDec::configure(const std::shared_ptr<C2BlockPool> &pool) {
    uint32_t width = 0, height = 0;

    mPool = pool;
    if (mCore.width()) {
        return true;
    }
    mIntf->getSize(&width, &height);
    if (!mCore.init(mIONPool.get(), mCsd.data(), mCsd.size(), width, height)) {
        ALOGE("cannot start the driver");
        return false;
    }
    mWidth = width;
    mHeight = height;
    return true;
}

void C2MtkossAvcDec::feed(const uint8_t *data, size_t size, uint32_t timestamp,
                          uint64_t frameIndex) {
    if (!mCore.decode(data, size, timestamp)) {
        ALOGE("driver refused the access unit of frame %llu", (unsigned long long)frameIndex);
        mError = true;
        return;
    }
    mPending.push_back(std::make_pair(frameIndex, timestamp));
}

void C2MtkossAvcDec::onPicture(const MtkossOutput &picture) {
    std::list<std::pair<uint64_t, uint32_t> >::iterator it = mPending.begin();

    while (it != mPending.end() && it->second != picture.timestamp) {
        ++it;
    }
    if (it == mPending.end()) {
        // A picture nobody asked for: the driver only reports what was fed, so
        // this is a bookkeeping error, not something to show.
        ALOGE("picture with timestamp %u has no work item", picture.timestamp);
        return;
    }
    uint64_t frameIndex = it->first;
    mPending.erase(it);
    finish(frameIndex, [this, picture](const std::unique_ptr<C2Work> &work) {
        fillOutput(work, picture, mPool);
    });
}

void C2MtkossAvcDec::fillOutput(const std::unique_ptr<C2Work> &work, const MtkossOutput &picture,
                                const std::shared_ptr<C2BlockPool> &pool) {
    uint32_t width = picture.width ? picture.width : mWidth;
    uint32_t height = picture.height ? picture.height : mHeight;
    uint32_t stride = picture.stride ? picture.stride : width;
    C2MemoryUsage usage(C2MemoryUsage::CPU_READ | C2MemoryUsage::CPU_WRITE);
    std::shared_ptr<C2GraphicBlock> block;

    work->worklets.front()->output.flags = (C2FrameData::flags_t)0;
    work->worklets.front()->output.ordinal = work->input.ordinal;
    work->workletsProcessed = 1u;
    if (pool == nullptr) {
        work->result = C2_NO_INIT;
        return;
    }
    c2_status_t err = pool->fetchGraphicBlock(
            width, height, HAL_PIXEL_FORMAT_YV12, usage, &block);
    if (err != C2_OK) {
        ALOGE("no output buffer for a %ux%u picture: %d", width, height, err);
        work->result = err;
        return;
    }
    C2GraphicView view = block->map().get();
    if (view.error() != C2_OK) {
        work->result = C2_NO_MEMORY;
        return;
    }
    /*
     * The layout the hardware leaves in the picture buffer is not part of the
     * driver interface (SPEC.md section 8): what is known is that the luma
     * plane comes first and that its pitch is the one the driver reports.
     * This copy assumes the chroma the rest of this generation of MediaTek
     * VDEC produces, interleaved CbCr at half resolution, and de-interleaves
     * it into the YV12 planes gralloc wants.  If pictures come out with
     * swapped or striped colour on the phone, this is the only place to
     * change (NOTES.md, "what only a phone run can show").
     */
    const uint8_t *src = (const uint8_t *)picture.va;
    for (uint32_t y = 0; y < height; y++) {
        memcpy(view.data()[0] + (size_t)y * view.width(), src + (size_t)y * stride, width);
    }
    const uint8_t *chroma = src + (size_t)stride * height;
    for (uint32_t y = 0; y < height / 2; y++) {
        uint8_t *u = view.data()[1] + (size_t)y * view.width() / 2;
        uint8_t *v = view.data()[2] + (size_t)y * view.width() / 2;
        const uint8_t *line = chroma + (size_t)y * stride;
        for (uint32_t x = 0; x < width / 2; x++) {
            u[x] = line[x * 2];
            v[x] = line[x * 2 + 1];
        }
    }
    work->worklets.front()->output.buffers.clear();
    work->worklets.front()->output.buffers.push_back(createGraphicBuffer(block, C2Rect(width, height)));
}

void C2MtkossAvcDec::finishError(const std::unique_ptr<C2Work> &work, c2_status_t result) {
    work->result = result;
    work->workletsProcessed = work->worklets.size();
}

void C2MtkossAvcDec::process(const std::unique_ptr<C2Work> &work,
                            const std::shared_ptr<C2BlockPool> &pool) {
    work->result = C2_OK;
    work->workletsProcessed = 0u;
    work->worklets.front()->output.flags = work->input.flags;

    if (mError) {
        finishError(work, C2_BAD_VALUE);
        return;
    }
    if (!mRunning) {
        finishError(work, C2_NO_INIT);
        return;
    }

    uint64_t frameIndex = work->input.ordinal.frameIndex.peeku();
    uint32_t timestamp = (uint32_t)work->input.ordinal.timestamp.peeku();
    bool codecConfig = (work->input.flags & C2FrameData::FLAG_CODEC_CONFIG) != 0;
    bool eos = (work->input.flags & C2FrameData::FLAG_END_OF_STREAM) != 0;
    size_t size = 0;
    C2ReadView view = mDummyReadView;

    if (!work->input.buffers.empty()) {
        view = work->input.buffers[0]->data().linearBlocks().front().map().get();
        size = view.capacity();
        if (size && view.error() != C2_OK) {
            ALOGE("input map failed: %d", view.error());
            finishError(work, (c2_status_t)view.error());
            return;
        }
    }
    if (codecConfig) {
        // The framework hands the SPS/PPS in one buffer; the driver takes them
        // at init time only, so keep them until the first picture arrives.
        mCsd.insert(mCsd.end(), view.data(), view.data() + size);
        work->workletsProcessed = 1u;
        return;
    }
    if (!configure(pool)) {
        mError = true;
        finishError(work, C2_NO_INIT);
        return;
    }
    if (size) {
        feed(view.data(), size, timestamp, frameIndex);
        if (mError) {
            finishError(work, C2_BAD_VALUE);
            return;
        }
    }
    if (eos) {
        // Push the picture the driver is holding out before the end of stream.
        mCore.flush();
        if (mPending.empty()) {
            work->workletsProcessed = 1u;
            work->worklets.front()->output.flags = C2FrameData::FLAG_END_OF_STREAM;
        }
        return;
    }
    if (!size) {
        work->workletsProcessed = 1u;
    }
    // Otherwise this work item stays unfinished: the picture it queued is
    // finished by onPicture() on the driver's next call.
}

c2_status_t C2MtkossAvcDec::drain(uint32_t drainMode, const std::shared_ptr<C2BlockPool> &pool) {
    if (drainMode != DRAIN_COMPONENT_WITH_EOS) {
        return C2_OMITTED;
    }
    mPool = pool;
    if (mCore.width()) {
        mCore.flush();
    }
    return C2_OK;
}

}  // namespace android
