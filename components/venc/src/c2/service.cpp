// SPDX-License-Identifier: Apache-2.0
/*
 * android.hardware.media.c2@1.1-service.mtkoss: the Codec2 service that carries
 * c2.mtkoss.avc.decoder and c2.mtkoss.avc.encoder.
 *
 * It is the same shape as the reference service of the Android 11 tree
 * (frameworks/av/media/codec2/hidl/services/vendor.cpp) with the store
 * replaced: a minijail sandbox from a seccomp policy, /dev/vndbinder for
 * vendor-to-vendor calls, an 8-thread hwbinder pool, and one
 * IComponentStore service.  The framework's client enumerates every registered
 * store, so the instance name only has to be unique on the device, and has to
 * be the one configs/manifest_media_c2_mtkoss.xml declares.
 *
 * The binary is defined by components/venc/Android.mk when the venc component
 * is built (it links the decoder component of components/vdec too, so one
 * store instance carries both directions); components/vdec/Android.mk leaves
 * its own service modules out in that case.  When only vdec is built, its own
 * Android.mk defines the same binary with the decoder alone.
 */
#define LOG_TAG "c2-mtkoss-service"

#include <signal.h>

#include <android-base/logging.h>
#include <binder/ProcessState.h>
#include <codec2/hidl/1.1/ComponentStore.h>
#include <hidl/HidlTransportSupport.h>
#include <minijail.h>

#include "MtkossStore.h"

namespace {

constexpr char kServiceName[] = "mtkoss";

// The on-device path of the prebuilt module
// "android.hardware.media.c2@1.1-mtkoss-seccomp-policy" (Android.mk).
constexpr char kBaseSeccompPolicyPath[] =
        "/system/etc/seccomp_policy/"
        "android.hardware.media.c2@1.1-mtkoss-seccomp-policy";

// Additional seccomp permissions can be added in this file.  It does not exist
// by default.
constexpr char kExtSeccompPolicyPath[] =
        "/system/etc/seccomp_policy/"
        "android.hardware.media.c2@1.1-mtkoss-extended-seccomp-policy";

}  // namespace

int main(int /* argc */, char ** /* argv */) {
    using namespace ::android;

    LOG(INFO) << "android.hardware.media.c2@1.1-service.mtkoss starting";
    signal(SIGPIPE, SIG_IGN);

    // Limit the system calls the process may make; the codec needs ioctls on
    // /dev/Vcodec and /dev/ion and the mappings above them, which the policy
    // allows (configs/android.hardware.media.c2@1.1-mtkoss-seccomp-policy).
    SetUpMinijail(kBaseSeccompPolicyPath, kExtSeccompPolicyPath);

    // Vendor-to-vendor binder traffic goes over /dev/vndbinder, the same driver
    // the reference service uses.
    ProcessState::initWithDriver("/dev/vndbinder");
    ProcessState::self()->startThreadPool();
    hardware::configureRpcThreadpool(8, true /* callerWillJoin */);

    {
        using namespace ::android::hardware::media::c2::V1_1;
        sp<IComponentStore> store = new utils::ComponentStore(std::make_shared<MtkossStore>());
        if (store == nullptr) {
            LOG(ERROR) << "cannot create the mtkoss component store";
            return 1;
        }
        if (store->registerAsService(kServiceName) != OK) {
            LOG(ERROR) << "cannot register the mtkoss component store as \"" << kServiceName
                       << "\"";
            return 1;
        }
        LOG(INFO) << "mtkoss component store registered as \"" << kServiceName << "\"";
    }

    hardware::joinRpcThreadpool();
    return 0;
}
