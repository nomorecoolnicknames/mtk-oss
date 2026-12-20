// SPDX-License-Identifier: Apache-2.0
/*
 * c2.mtkoss.avc.decoder: H.264 decoding on the phone's VDEC through the open
 * driver, as a Codec2 component.
 *
 * The component is a thin shell: it turns C2Work into access units and the
 * driver's finished pictures into output buffers, and it owns the picture
 * memory.  Everything that talks to the driver lives in MtkossAvcCore, which
 * the differential tests drive without Codec2 (SPEC.md sections 7 and 8).
 *
 * Output is YV12 (HAL_PIXEL_FORMAT_YV12): the component's gralloc is the one in
 * components/graphics, which accepts YV12 and NV21 but not NV12
 * (gralloc/gralloc.c:83-93, 659-666).
 */
#ifndef MTKOSS_C2_AVC_DEC_H
#define MTKOSS_C2_AVC_DEC_H

#include <functional>
#include <list>
#include <memory>
#include <utility>
#include <vector>

#include <C2Component.h>
#include <SimpleC2Component.h>
#include <util/C2InterfaceHelper.h>

#include "MtkossAvcCore.h"
#include "MtkossIonPool.h"

namespace android {

class C2MtkossAvcDec : public SimpleC2Component {
  public:
    /* Called by the store.  The interface is built here because it carries the
     * component's name, and the node id is the store's. */
    static std::shared_ptr<C2Component> Create(const std::shared_ptr<C2ReflectorHelper> &helper,
                                               const C2String &name, c2_node_id_t id);
    static c2_status_t CreateInterface(const std::shared_ptr<C2ReflectorHelper> &helper,
                                       const C2String &name, c2_node_id_t id,
                                       std::shared_ptr<C2ComponentInterface> *const interface);

    virtual ~C2MtkossAvcDec() override;

  protected:
    c2_status_t onInit() override;
    c2_status_t onStop() override;
    void onReset() override;
    void onRelease() override;
    c2_status_t onFlush_sm() override;
    void process(
            const std::unique_ptr<C2Work> &work,
            const std::shared_ptr<C2BlockPool> &pool) override;
    c2_status_t drain(
            uint32_t drainMode,
            const std::shared_ptr<C2BlockPool> &pool) override;

  private:
    class IntfImpl;

    C2MtkossAvcDec(const char *name, c2_node_id_t id, const std::shared_ptr<IntfImpl> &intfImpl);

    bool configure(const std::unique_ptr<C2Work> &work, const std::shared_ptr<C2BlockPool> &pool);
    void feed(const uint8_t *data, size_t size, uint64_t frameIndex);
    void finishFrame(uint64_t frameIndex,
                     std::function<void(const std::unique_ptr<C2Work> &)> fill);
    void onPicture(const MtkossOutput &picture);
    void onDrop(uint64_t frameIndex);
    void drainInternal();
    void fillOutput(
            const std::unique_ptr<C2Work> &work, const MtkossOutput &picture,
            const std::shared_ptr<C2BlockPool> &pool);
    void finishError(const std::unique_ptr<C2Work> &work, c2_status_t result);

    std::shared_ptr<IntfImpl> mIntf;
    std::unique_ptr<MtkossIonPool> mIONPool;
    MtkossAvcCore mCore;
    std::shared_ptr<C2BlockPool> mPool;

    bool mRunning;
    bool mError;
    uint32_t mWidth;
    uint32_t mHeight;
    std::vector<uint8_t> mCsd;
    /* Frame indices of the work fed to the driver and not finished yet; the
     * driver returns pictures in display order, so any of them may be next. */
    std::list<uint64_t> mPending;
    /* The work process() is handling, filled in place when its own picture
     * or its end of stream comes out during the call. */
    const std::unique_ptr<C2Work> *mCurrentWork;
};

}  // namespace android

#endif  // MTKOSS_C2_AVC_DEC_H
