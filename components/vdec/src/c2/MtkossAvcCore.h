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
 * codes included, as they come out of the container.  Each call hands the
 * driver a picture buffer; the driver gives finished pictures back in display
 * order through GetParam(DISP_FRAME_BUFFER) and buffers it no longer needs
 * through GetParam(FREE_FRAME_BUFFER), and flush() ends the stream with the
 * NULL ring buffer that makes it show everything it holds.  The stock driver
 * has the same interface (SPEC.md 7.10).
 */
#ifndef MTKOSS_AVC_CORE_H
#define MTKOSS_AVC_CORE_H

#include <stdint.h>
#include <stddef.h>

#include <functional>
#include <memory>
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
    /* Drop the CPU's cached copy of the first `len` bytes before reading what
     * the hardware wrote. */
    virtual void invalidate(const MtkossBuffer &buf, size_t len) {
        (void)buf;
        (void)len;
    }
};

/* What the engine reports for every picture, in display order.  The picture is
 * in the hardware's MM21 block layout (mtkoss_detile.h). */
struct MtkossOutput {
    int buffer_id;
    uint32_t pa;
    void *va;        /* the picture buffer, valid during the callback only */
    uint32_t pitch;  /* coded width: bytes per luma row */
    uint32_t rows;   /* luma rows in the buffer, a multiple of 32 */
    uint64_t tag;    /* what decode() was given with the access unit */
    uint32_t width;  /* display size, from the driver's sequence info */
    uint32_t height;
};

class MtkossAvcCore {
  public:
    MtkossAvcCore();
    ~MtkossAvcCore();

    /* csd: the codec-specific data (SPS/PPS) of the stream; width/height are
     * the container's picture size, used only if the SPS gives none. */
    bool init(MtkossFramePool *pool, const uint8_t *csd, size_t csd_len, uint32_t width,
              uint32_t height);

    /* One access unit, Annex B, and a tag that comes back with its picture.
     * Returns false when the driver refused it. */
    bool decode(const uint8_t *au, size_t len, uint64_t tag);

    /* End of stream: every picture the driver holds comes out, in display
     * order; with emit false they are dropped (a seek). */
    void flush(bool emit = true);

    void release();

    /* Every picture, in display order. */
    std::function<void(const MtkossOutput &)> on_output;

    /* An access unit whose buffer came back without a picture: parameter sets
     * only, or a picture the driver could not decode. */
    std::function<void(uint64_t tag)> on_drop;

    /* Called for every decode call with its result, for the tests. */
    std::function<void(const char *call, int result)> on_call;

    uint32_t width() const { return m_width; }
    uint32_t height() const { return m_height; }
    uint32_t codedWidth() const { return m_seq.u4Width; }
    uint32_t codedHeight() const { return m_seq.u4Height; }
    /* Pictures the driver may hold before the first one comes out: its DPB
     * plus the one it queues; what Codec2 calls the output delay. */
    uint32_t maxHeld() const { return m_dpb + 1; }

  private:
    struct Picture {
        MtkossBuffer buf;
        VDEC_DRV_FRAMEBUF_T fb; /* the driver returns this address */
        bool busy;
        bool shown;
        uint64_t tag;
    };

    bool feed(const uint8_t *au, size_t len, uint64_t tag);
    void drain(bool emit);
    Picture *takePicture();
    Picture *findPicture(const VDEC_DRV_FRAMEBUF_T *fb);
    void report(const char *call, int result);

    VAL_HANDLE_T m_handle;
    VDEC_DRV_SEQINFO_T m_seq;
    MtkossFramePool *m_pool;
    std::vector<std::unique_ptr<Picture> > m_pictures;
    /* Input buffers, reused round robin: the stock driver reads an access
     * unit on the call after the one that brought it. */
    MtkossBuffer m_inputs[3];
    size_t m_next_input;
    uint32_t m_width;
    uint32_t m_height;
    uint32_t m_dpb;
    size_t m_picture_bytes;
    bool m_open;
};

#endif /* MTKOSS_AVC_CORE_H */
