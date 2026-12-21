// SPDX-License-Identifier: Apache-2.0
#define LOG_TAG "MtkossStore"
#include <log/log.h>

#include <media/stagefright/foundation/MediaDefs.h>

#include <C2Config.h>
#include <C2PlatformSupport.h>

#include "C2MtkossAvcDec.h"
#include "C2MtkossAvcEnc.h"
#include "MtkossStore.h"

namespace android {

namespace {
constexpr char kStoreName[] = "mtkoss";
constexpr char kAvcDecoderName[] = "c2.mtkoss.avc.decoder";
constexpr char kAvcEncoderName[] = "c2.mtkoss.avc.encoder";
}  // namespace

class MtkossStore::Interface : public C2InterfaceHelper {
  public:
    explicit Interface(const std::shared_ptr<C2ReflectorHelper> &helper)
        : C2InterfaceHelper(helper) {
        setDerivedInstance(this);

        addParameter(DefineParam(mIonUsageInfo, "ion-usage")
                             .withDefault(new C2StoreIonUsageInfo())
                             .withFields({C2F(mIonUsageInfo, usage)
                                                  .flags({C2MemoryUsage::CPU_READ,
                                                          C2MemoryUsage::CPU_WRITE}),
                                          C2F(mIonUsageInfo, capacity)
                                                  .inRange(0, UINT32_MAX, 1024),
                                          C2F(mIonUsageInfo, heapMask).any(),
                                          C2F(mIonUsageInfo, allocFlags).flags({}),
                                          C2F(mIonUsageInfo, minAlignment).equalTo(0)})
                             .withSetter(SetIonUsage)
                             .build());
    }

    virtual ~Interface() = default;

  private:
    static C2R SetIonUsage(bool /* mayBlock */, C2P<C2StoreIonUsageInfo> &me) {
        // The pool the framework allocates from must be the one ION serves on
        // this device; the heap mask is not restricted (components/graphics
        // gralloc takes the same default).
        me.set().heapMask = ~0;
        me.set().allocFlags = 0;
        me.set().minAlignment = 0;
        return C2R::Ok();
    }

    std::shared_ptr<C2StoreIonUsageInfo> mIonUsageInfo;
};

MtkossStore::MtkossStore()
    : mReflectorHelper(std::make_shared<C2ReflectorHelper>()),
      mInterface(new Interface(mReflectorHelper)),
      mNextId(1) {
    C2Component::Traits decTraits;
    decTraits.name = kAvcDecoderName;
    decTraits.domain = C2Component::DOMAIN_VIDEO;
    decTraits.kind = C2Component::KIND_DECODER;
    /* Ranks are plain numbers in this release (C2Component.h:397); 0 is the
     * highest.  A hardware codec outranks the software one the platform
     * store offers for the same type, so it is the one the framework picks. */
    decTraits.rank = 0;
    decTraits.mediaType = MEDIA_MIMETYPE_VIDEO_AVC;
    decTraits.owner = kStoreName;
    decTraits.aliases.push_back("video/avc");
    mAvcDecTraits = std::make_shared<const C2Component::Traits>(decTraits);

    C2Component::Traits encTraits;
    encTraits.name = kAvcEncoderName;
    encTraits.domain = C2Component::DOMAIN_VIDEO;
    encTraits.kind = C2Component::KIND_ENCODER;
    encTraits.rank = 0;
    encTraits.mediaType = MEDIA_MIMETYPE_VIDEO_AVC;
    encTraits.owner = kStoreName;
    encTraits.aliases.push_back("video/avc");
    mAvcEncTraits = std::make_shared<const C2Component::Traits>(encTraits);
}

MtkossStore::~MtkossStore() {}

C2String MtkossStore::getName() const {
    return kStoreName;
}

c2_status_t MtkossStore::createComponent(C2String name,
                                         std::shared_ptr<C2Component> *const component) {
    if (name == kAvcDecoderName) {
        *component = C2MtkossAvcDec::Create(mReflectorHelper, name, mNextId++);
        return C2_OK;
    }
    if (name == kAvcEncoderName) {
        *component = C2MtkossAvcEnc::Create(mReflectorHelper, name, mNextId++);
        return C2_OK;
    }
    return C2_NOT_FOUND;
}

c2_status_t MtkossStore::createInterface(C2String name,
                                        std::shared_ptr<C2ComponentInterface> *const interface) {
    if (name == kAvcDecoderName) {
        return C2MtkossAvcDec::CreateInterface(mReflectorHelper, name, mNextId++, interface);
    }
    if (name == kAvcEncoderName) {
        return C2MtkossAvcEnc::CreateInterface(mReflectorHelper, name, mNextId++, interface);
    }
    return C2_NOT_FOUND;
}

std::vector<std::shared_ptr<const C2Component::Traits> > MtkossStore::listComponents() {
    return {mAvcDecTraits, mAvcEncTraits};
}

c2_status_t MtkossStore::copyBuffer(std::shared_ptr<C2GraphicBuffer> /* src */,
                                    std::shared_ptr<C2GraphicBuffer> /* dst */) {
    // Not needed: the components write the output blocks themselves.
    return C2_OMITTED;
}

c2_status_t MtkossStore::query_sm(const std::vector<C2Param *> &stackParams,
                                  const std::vector<C2Param::Index> &heapParamIndices,
                                  std::vector<std::unique_ptr<C2Param> > *const heapParams) const {
    return mInterface->query(stackParams, heapParamIndices, C2_MAY_BLOCK, heapParams);
}

c2_status_t MtkossStore::config_sm(const std::vector<C2Param *> &params,
                                  std::vector<std::unique_ptr<C2SettingResult> > *const failures) {
    return mInterface->config(params, C2_MAY_BLOCK, failures);
}

std::shared_ptr<C2ParamReflector> MtkossStore::getParamReflector() const {
    return mReflectorHelper;
}

c2_status_t MtkossStore::querySupportedParams_nb(
        std::vector<std::shared_ptr<C2ParamDescriptor> > *const params) const {
    return mInterface->querySupportedParams(params);
}

c2_status_t MtkossStore::querySupportedValues_sm(
        std::vector<C2FieldSupportedValuesQuery> &fields) const {
    return mInterface->querySupportedValues(fields, C2_MAY_BLOCK);
}

}  // namespace android
