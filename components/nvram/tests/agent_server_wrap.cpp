// SPDX-License-Identifier: Apache-2.0
#include "NvRAMAgent.h"

extern "C" void* nvram_agent_new() {
    return new NvRAMAgent();
}

extern "C" int nvram_agent_onTransact(void* self, uint32_t code, const android::Parcel& data,
                                      android::Parcel* reply, uint32_t flags) {
    return ((NvRAMAgent*)self)->onTransact(code, data, reply, flags);
}
