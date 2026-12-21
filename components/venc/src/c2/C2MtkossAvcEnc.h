// SPDX-License-Identifier: Apache-2.0
/*
 * c2.mtkoss.avc.encoder: H.264 encoding on the phone's VENC through the open
 * driver, as a Codec2 component.
 *
 * The component is a thin shell: it turns C2Work into frames in the driver's
 * input buffer and the driver's bitstream into output buffers.  Everything
 * that talks to the driver lives in MtkossVenCore.
 *
 * Input is raw YUV420: the pixel-format parameter accepts YV12 and
 * YCBCR_420_888, which is what the framework's mapper produces for every
 * app-level YUV420 color format (Codec2Mapper.cpp:960-967 maps Flexible to
 * YCBCR_420_888 and Planar/SemiPlanar/Packed to YV12).  The copy into the
 * driver's frame buffer reads the mapped layout plane by plane, so planar
 * and semi-planar (NV12/NV21) buffers both work; the stock driver itself
 * accepts only YV12 and refuses NV12 (SPEC.md 8.5), which is why the
 * conversion happens here.  Note the phone's open gralloc only allocates
 * YV12 and NV21 (components/graphics/gralloc/gralloc.c:45-46), so NV12
 * input cannot actually arrive from this device's own pool.
 *
 * The parameter ranges are the driver's proven grid (SPEC.md 8), not the
 * stock OMX component's wider advertised ones: 128..1600 x 100..480, 15 or
 * 30 fps, 64000..2000000 bps, intra period 1..60 frames, baseline/main/high.
 * The SPS always carries level_idc 31 (SPEC.md 9, open question 7), so the
 * level is fixed at 3.1 rather than advertised as configurable.
 */
#ifndef MTKOSS_C2_AVC_ENC_H
#define MTKOSS_C2_AVC_ENC_H

#include <memory>

#include <C2Component.h>
#include <SimpleC2Component.h>
#include <util/C2InterfaceHelper.h>

#include "MtkossVenCore.h"

namespace android {

class C2MtkossAvcEnc : public SimpleC2Component {
  public:
    /* Called by the store.  The interface is built here because it carries
     * the component's name, and the node id is the store's. */
    static std::shared_ptr<C2Component> Create(const std::shared_ptr<C2ReflectorHelper> &helper,
                                               const C2String &name, c2_node_id_t id);
    static c2_status_t CreateInterface(const std::shared_ptr<C2ReflectorHelper> &helper,
                                       const C2String &name, c2_node_id_t id,
                                       std::shared_ptr<C2ComponentInterface> *const interface);

    virtual ~C2MtkossAvcEnc() override;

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

    C2MtkossAvcEnc(const char *name, c2_node_id_t id, const std::shared_ptr<IntfImpl> &intfImpl);

    /* Lazy one-time start: reads the interface parameters and brings the
     * driver up.  Returns false on failure (mError is set by the caller). */
    bool configure();
    /* Copies the mapped input view into the driver's frame buffer, honoring
     * the layout's per-plane strides and column increments (planar and
     * semi-planar alike). */
    bool copyFrame(const C2GraphicView &view);
    void finishError(const std::unique_ptr<C2Work> &work, c2_status_t result);

    std::shared_ptr<IntfImpl> mIntf;
    MtkossVenCore mCore;

    bool mRunning;
    bool mError;
    /* The SPS/PPS go out as a config update on the first work, the way
     * C2SoftAvcEnc emits them. */
    bool mHeaderPending;
};

}  // namespace android

#endif  // MTKOSS_C2_AVC_ENC_H
