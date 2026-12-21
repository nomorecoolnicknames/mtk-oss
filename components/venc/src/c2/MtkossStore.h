// SPDX-License-Identifier: Apache-2.0
/*
 * The component store of the mtkoss Codec2 service.
 *
 * A store is what the framework talks to before it has a component: it lists
 * the components and creates them.  This one carries both directions of the
 * phone's H.264 hardware — c2.mtkoss.avc.decoder (components/vdec) and
 * c2.mtkoss.avc.encoder (this component) — because a device builds them as
 * one service (components/venc/Android.mk defines the service binary when
 * both components are built; components/vdec/Android.mk then leaves its own
 * service modules out).  The service registers it over hwbinder under a name
 * of its own, so the framework's Codec2 client finds it next to the platform
 * store (frameworks/av/media/codec2/hidl/client/client.cpp:858 enumerates
 * every registered IComponentStore).
 */
#ifndef MTKOSS_STORE_H
#define MTKOSS_STORE_H

#include <memory>
#include <vector>

#include <C2Component.h>
#include <util/C2InterfaceHelper.h>

namespace android {

class MtkossStore : public C2ComponentStore {
  public:
    MtkossStore();
    virtual ~MtkossStore() override;

    virtual C2String getName() const override;
    virtual c2_status_t createComponent(
            C2String name, std::shared_ptr<C2Component> *const component) override;
    virtual c2_status_t createInterface(
            C2String name, std::shared_ptr<C2ComponentInterface> *const interface) override;
    virtual std::vector<std::shared_ptr<const C2Component::Traits> > listComponents() override;
    virtual c2_status_t copyBuffer(std::shared_ptr<C2GraphicBuffer> src,
                                   std::shared_ptr<C2GraphicBuffer> dst) override;
    virtual c2_status_t query_sm(const std::vector<C2Param *> &stackParams,
                                 const std::vector<C2Param::Index> &heapParamIndices,
                                 std::vector<std::unique_ptr<C2Param> > *const heapParams) const
            override;
    virtual c2_status_t config_sm(
            const std::vector<C2Param *> &params,
            std::vector<std::unique_ptr<C2SettingResult> > *const failures) override;
    virtual std::shared_ptr<C2ParamReflector> getParamReflector() const override;
    virtual c2_status_t querySupportedParams_nb(
            std::vector<std::shared_ptr<C2ParamDescriptor> > *const params) const override;
    virtual c2_status_t querySupportedValues_sm(
            std::vector<C2FieldSupportedValuesQuery> &fields) const override;

  private:
    class Interface;

    std::shared_ptr<C2ReflectorHelper> mReflectorHelper;
    std::shared_ptr<Interface> mInterface;
    std::shared_ptr<const C2Component::Traits> mAvcDecTraits;
    std::shared_ptr<const C2Component::Traits> mAvcEncTraits;
    /* Node ids are unique per store; each component's interface carries one. */
    c2_node_id_t mNextId;
};

}  // namespace android

#endif  // MTKOSS_STORE_H
