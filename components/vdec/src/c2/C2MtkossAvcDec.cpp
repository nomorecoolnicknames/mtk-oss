// SPDX-License-Identifier: Apache-2.0
#define LOG_TAG "C2MtkossAvcDec"
#include <log/log.h>

#include <string.h>

#include <algorithm>
#include <functional>

#include <system/graphics.h>

#include <media/stagefright/foundation/MediaDefs.h>

#include <C2Config.h>
#include <SimpleC2Interface.h>

#include "MtkossIonPool.h"
#include "mtkoss_detile.h"

#include "C2MtkossAvcDec.h"

namespace android {

namespace {

constexpr uint32_t kMinInputBufferSize = 256 * 1024;
constexpr uint32_t kMaxWidth = 1920;
constexpr uint32_t kMaxHeight = 1088;
// Pictures come out in display order: the driver holds up to its DPB (16
// frames at most) plus the picture it queues before the first one appears.
// The default covers the usual reordering until the stream's own DPB size is
// known (MtkossAvcCore::maxHeld), as C2SoftAvcDec does.
constexpr uint32_t kDefaultOutputDelay = 8;
constexpr uint32_t kMaxOutputDelay = 17;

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

    uint32_t getOutputDelay() const { return mOutputDelay->value; }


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
      mHeight(0),
      mCurrentWork(nullptr) {
    mCore.on_output = [this](const MtkossOutput &picture) { onPicture(picture); };
    mCore.on_drop = [this](uint64_t frameIndex) { onDrop(frameIndex); };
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
    // The pictures the driver holds belong to work that is being flushed.
    mCore.flush(false);
    mPending.clear();
    mError = false;
    return C2_OK;
}

bool C2MtkossAvcDec::configure(const std::unique_ptr<C2Work> &work,
                               const std::shared_ptr<C2BlockPool> &pool) {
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
    mWidth = mCore.width();
    mHeight = mCore.height();
    // Tell the framework how many pictures the driver may hold and the size
    // the SPS gives, as the software decoders do with a config update.
    std::vector<std::unique_ptr<C2SettingResult>> failures;
    C2PortActualDelayTuning::output delay(std::min(mCore.maxHeld(), kMaxOutputDelay));
    if (delay.value != mIntf->getOutputDelay() &&
        mIntf->config({&delay}, C2_MAY_BLOCK, &failures) == C2_OK) {
        work->worklets.front()->output.configUpdate.push_back(C2Param::Copy(delay));
    }
    if (mWidth != width || mHeight != height) {
        C2StreamPictureSizeInfo::output size(0u, mWidth, mHeight);
        failures.clear();
        if (mIntf->config({&size}, C2_MAY_BLOCK, &failures) == C2_OK) {
            work->worklets.front()->output.configUpdate.push_back(C2Param::Copy(size));
        }
    }
    return true;
}

void C2MtkossAvcDec::feed(const uint8_t *data, size_t size, uint64_t frameIndex) {
    // Pending first: the access unit's own buffer can come back in this call.
    mPending.push_back(frameIndex);
    if (!mCore.decode(data, size, frameIndex)) {
        ALOGE("driver refused the access unit of frame %llu", (unsigned long long)frameIndex);
        mPending.remove(frameIndex);
        mError = true;
    }
}

// Finish the work of `frameIndex` with `fill`: the work being processed is
// not in SimpleC2Component's pending queue yet, so it is filled in place.
void C2MtkossAvcDec::finishFrame(uint64_t frameIndex,
                                 std::function<void(const std::unique_ptr<C2Work> &)> fill) {
    mPending.remove(frameIndex);
    if (mCurrentWork && (*mCurrentWork)->input.ordinal.frameIndex.peeku() == frameIndex) {
        fill(*mCurrentWork);
        return;
    }
    finish(frameIndex, fill);
}

void C2MtkossAvcDec::onPicture(const MtkossOutput &picture) {
    if (std::find(mPending.begin(), mPending.end(), picture.tag) == mPending.end()) {
        // The driver only returns buffers it was given with work.
        ALOGE("picture of frame %llu has no work item", (unsigned long long)picture.tag);
        return;
    }
    std::shared_ptr<C2BlockPool> pool = mPool;
    finishFrame(picture.tag, [this, picture, pool](const std::unique_ptr<C2Work> &work) {
        fillOutput(work, picture, pool);
    });
}

void C2MtkossAvcDec::onDrop(uint64_t frameIndex) {
    if (std::find(mPending.begin(), mPending.end(), frameIndex) == mPending.end()) {
        return;
    }
    finishFrame(frameIndex, [](const std::unique_ptr<C2Work> &work) {
        work->worklets.front()->output.flags = (C2FrameData::flags_t)0;
        work->worklets.front()->output.buffers.clear();
        work->worklets.front()->output.ordinal = work->input.ordinal;
        work->workletsProcessed = 1u;
    });
}

void C2MtkossAvcDec::fillOutput(const std::unique_ptr<C2Work> &work, const MtkossOutput &picture,
                                const std::shared_ptr<C2BlockPool> &pool) {
    uint32_t width = picture.width;
    uint32_t height = picture.height;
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
    // The hardware writes MM21 blocks (mtkoss_detile.h, SPEC.md 8.4); the
    // planes and their strides are the ones gralloc reports for this block.
    const C2PlanarLayout &layout = view.layout();
    if (layout.type != C2PlanarLayout::TYPE_YUV || layout.numPlanes < 3 ||
        layout.planes[C2PlanarLayout::PLANE_Y].colInc != 1 ||
        layout.planes[C2PlanarLayout::PLANE_U].colInc !=
                layout.planes[C2PlanarLayout::PLANE_V].colInc ||
        layout.planes[C2PlanarLayout::PLANE_U].rowInc !=
                layout.planes[C2PlanarLayout::PLANE_V].rowInc) {
        ALOGE("unexpected output layout");
        work->result = C2_CORRUPTED;
        return;
    }
    if (mtkoss_mm21_to_planar((const uint8_t *)picture.va, picture.pitch, picture.rows, width,
                              height, view.data()[C2PlanarLayout::PLANE_Y],
                              layout.planes[C2PlanarLayout::PLANE_Y].rowInc,
                              view.data()[C2PlanarLayout::PLANE_U],
                              view.data()[C2PlanarLayout::PLANE_V],
                              layout.planes[C2PlanarLayout::PLANE_U].rowInc,
                              layout.planes[C2PlanarLayout::PLANE_U].colInc) != 0) {
        ALOGE("bad picture geometry %ux%u in %ux%u", width, height, picture.pitch, picture.rows);
        work->result = C2_CORRUPTED;
        return;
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
    if (!size && (!eos || !mCore.width())) {
        // Nothing to decode, or an end of stream before any picture.
        work->worklets.front()->output.ordinal = work->input.ordinal;
        work->workletsProcessed = 1u;
        return;
    }
    if (!configure(work, pool)) {
        mError = true;
        finishError(work, C2_NO_INIT);
        return;
    }
    mCurrentWork = &work;
    if (size) {
        feed(view.data(), size, frameIndex);
    }
    if (eos) {
        drainInternal();
    }
    mCurrentWork = nullptr;
    if (mError) {
        finishError(work, C2_BAD_VALUE);
        return;
    }
    if (eos) {
        // Every picture is out; the end of stream rides on this work.
        work->worklets.front()->output.flags = C2FrameData::FLAG_END_OF_STREAM;
        work->worklets.front()->output.ordinal = work->input.ordinal;
        work->workletsProcessed = 1u;
    }
    // Otherwise the work waits for its picture: onPicture() finishes it when
    // the driver shows it, onDrop() when the driver returns its buffer unused.
}

// Show everything the driver holds; work whose access unit produced no
// picture is finished empty.
void C2MtkossAvcDec::drainInternal() {
    if (mCore.width()) {
        mCore.flush();
    }
    while (!mPending.empty()) {
        onDrop(mPending.front());
    }
}

c2_status_t C2MtkossAvcDec::drain(uint32_t drainMode, const std::shared_ptr<C2BlockPool> &pool) {
    if (drainMode == NO_DRAIN) {
        return C2_OK;
    }
    if (drainMode != DRAIN_COMPONENT_WITH_EOS) {
        return C2_OMITTED;
    }
    mPool = pool;
    drainInternal();
    return C2_OK;
}

}  // namespace android
