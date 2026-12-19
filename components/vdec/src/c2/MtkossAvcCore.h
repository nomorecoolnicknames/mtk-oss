// SPDX-License-Identifier: Apache-2.0
/*
 * The decode engine of c2.mtkoss.avc.decoder.
 *
 * It owns the driver handle, the pool of picture buffers and the ring buffer an
 * access unit is fed through, and it knows nothing about Codec2: the component
 * (C2MtkossAvcDec) turns C2Work into decode() calls and output buffers into
 * C2Work items, and the tests drive the same engine directly.  The driver
 * interface is the one the phone's libvcodecdrv.so exports (vdec_drv.h).
 *
 * One decode() call carries one access unit: the picture's NAL units, start
 * codes included, as they come out of the container.  The driver queues the
 * picture and finishes it on the next call, so the engine feeds an empty access
 * unit once at the end to push the last picture out; the stock driver behaves
 * the same way (SPEC.md section 7).
 */
#ifndef MTKOSS_AVC_CORE_H
#define MTKOSS_AVC_CORE_H

#include <stdint.h>
#include <stddef.h>

#include <functional>
#include <vector>

#include "vdec_drv.h"

struct MtkossBuffer {
    void *va;
    uint32_t pa;
    size_t size;
    int id;
};

/* The picture memory.  The component passes ION buffers that gralloc can hand
 * to the display; the tests pass ION buffers as well, so both paths see the
 * same physical addresses. */
class MtkossFramePool {
  public:
    virtual ~MtkossFramePool() {}
    virtual bool alloc(size_t size, MtkossBuffer *out) = 0;
    virtual void free(const MtkossBuffer &buf) = 0;
};

/* What the engine reports for every picture the driver finished. */
struct MtkossOutput {
    int buffer_id;
    uint32_t pa;
    void *va;      /* the picture buffer, valid during the callback only */
    uint32_t stride; /* display pitch, from the driver's frame buffer info */
    uint32_t timestamp;
    uint32_t width;  /* display width, from the driver's sequence info */
    uint32_t height;
};

class MtkossAvcCore {
  public:
    MtkossAvcCore();
    ~MtkossAvcCore();

    /* csd: the codec-specific data (SPS/PPS) of the stream; width/height are
     * the container's picture size and are only a hint for the buffer size. */
    bool init(MtkossFramePool *pool, const uint8_t *csd, size_t csd_len, uint32_t width,
              uint32_t height);

    /* One access unit, Annex B.  Returns false when the driver refused it. */
    bool decode(const uint8_t *au, size_t len, uint32_t timestamp);

    /* Push out a queued picture without feeding new data. */
    void flush();

    void release();

    /* Called for every finished picture, in the order the driver finishes
     * them (decode order: the driver does not reorder, NOTES.md). */
    std::function<void(const MtkossOutput &)> on_output;

    /* Called for every driver call with its result, for the tests. */
    std::function<void(const char *call, int result, uint32_t pa)> on_call;

    uint32_t width() const { return m_width; }
    uint32_t height() const { return m_height; }
    uint32_t codedWidth() const { return m_seq.u4Width; }
    uint32_t codedHeight() const { return m_seq.u4Height; }

  private:
    bool feed(const uint8_t *au, size_t len, uint32_t timestamp, bool *produced, bool last);
    MtkossBuffer *nextBuffer();
    void report(const char *call, int result, uint32_t pa);

    VAL_HANDLE_T m_handle;
    VDEC_DRV_SEQINFO_T m_seq;
    MtkossFramePool *m_pool;
    std::vector<MtkossBuffer> m_buffers;
    size_t m_next_buffer;
    uint32_t m_width;
    uint32_t m_height;
    size_t m_picture_bytes;
    bool m_open;
    /* The picture the driver is holding: its buffer and its timestamp. */
    int m_pending;
    uint32_t m_pending_timestamp;
    /* The last access unit, kept so flush() can push the queued picture out:
     * the driver finishes a picture on the call after the one that queued it,
     * and it has no separate "drain" entry point. */
    std::vector<uint8_t> m_last_au;
    uint32_t m_last_timestamp;
};

#endif /* MTKOSS_AVC_CORE_H */
