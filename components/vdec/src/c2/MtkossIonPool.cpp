// SPDX-License-Identifier: Apache-2.0
#define LOG_TAG "MtkossIonPool"
#include <log/log.h>

#include <string.h>

#include <vector>

#include "vdec_ion.h"

#include "MtkossIonPool.h"

/*
 * The pictures come from the same allocator as the driver's working buffers
 * (src/drv/vdec_ion.c): cached ION memory, locked to the decoder's M4U module,
 * with the MVA the registers hold.  On the phone that is the conversation the
 * stock component has with ION through eVideoMemAlloc (SPEC.md 6.1); the log of
 * it is what tests/pool_t.c compares.
 */

bool MtkossIonPool::alloc(size_t size, MtkossBuffer *out) {
    vdec_ion_buf_t ion;

    if (m_fd < 0)
        m_fd = vdec_ion_open();
    /* 64 bytes: VAL_MEM_ALIGN_64, the alignment the stock component asks for. */
    if (vdec_ion_alloc(m_fd, &ion, size, 64) != 0) {
        ALOGE("cannot allocate %zu bytes of picture memory", size);
        return false;
    }
    out->va = ion.va;
    out->pa = ion.mva;
    out->size = ion.len;
    out->id = -1;

    Entry entry;
    entry.va = ion.va;
    entry.ion = ion;
    m_entries.push_back(entry);
    return true;
}

void MtkossIonPool::free(const MtkossBuffer &buf) {
    for (size_t i = 0; i < m_entries.size(); i++) {
        if (m_entries[i].va != buf.va)
            continue;
        vdec_ion_free(m_fd, &m_entries[i].ion);
        m_entries.erase(m_entries.begin() + i);
        return;
    }
}

/* The pictures are cached ION memory the hardware wrote behind the CPU's back:
 * drop any line the CPU holds before the copy reads it. */
void MtkossIonPool::invalidate(const MtkossBuffer &buf, size_t len) {
    for (size_t i = 0; i < m_entries.size(); i++) {
        if (m_entries[i].va != buf.va)
            continue;
        if (vdec_ion_invalidate(m_fd, &m_entries[i].ion, len) != 0)
            ALOGW("cache invalidate failed for %zu bytes", len);
        return;
    }
}
