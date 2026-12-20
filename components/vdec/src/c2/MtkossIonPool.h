// SPDX-License-Identifier: Apache-2.0
/*
 * The picture memory of c2.mtkoss.avc.decoder.
 *
 * The decoder writes pictures into physically contiguous memory the display
 * can also read, so the buffers come from ION through the driver's allocator
 * (src/drv/vdec_ion.c): the same flags, the same M4U module and the same ION
 * calls the stock component reaches through eVideoMemAlloc (SPEC.md section 6).
 * The memory is not gralloc memory: the component copies each finished picture
 * into the graphic block Codec2 hands it, which keeps the layout the display
 * expects independent of the layout the hardware produces (SPEC.md section 8).
 */
#ifndef MTKOSS_ION_POOL_H
#define MTKOSS_ION_POOL_H

#include <vector>

#include "vdec_ion.h"

#include "MtkossAvcCore.h"

class MtkossIonPool : public MtkossFramePool {
  public:
    MtkossIonPool() : m_fd(-1) {}
    virtual ~MtkossIonPool() {}

    bool alloc(size_t size, MtkossBuffer *out) override;
    void free(const MtkossBuffer &buf) override;
    void invalidate(const MtkossBuffer &buf, size_t len) override;

  private:
    /* The buffer the caller holds is only a view of it (MtkossBuffer carries
     * no ION handles), so the pool keeps the handles to give them back. */
    struct Entry {
        void *va;
        vdec_ion_buf_t ion;
    };

    int m_fd;
    std::vector<Entry> m_entries;
};

#endif  // MTKOSS_ION_POOL_H
