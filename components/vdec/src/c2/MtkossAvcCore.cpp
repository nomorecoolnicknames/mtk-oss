// SPDX-License-Identifier: Apache-2.0
/*
 * The decode engine of c2.mtkoss.avc.decoder; see MtkossAvcCore.h.
 */
#include "MtkossAvcCore.h"

#include <string.h>

#include "mtkoss_detile.h"

/* The DPB holds at most 16 frames; with the picture being queued, the previous
 * one and one for the next call that is 19, and a few more cover the calls in
 * which a shown picture is not returned yet. */
#define MTKOSS_MAX_PICTURES 24
#define MTKOSS_INPUT_ALIGN 64

MtkossAvcCore::MtkossAvcCore()
    : m_handle(0),
      m_pool(nullptr),
      m_next_input(0),
      m_width(0),
      m_height(0),
      m_dpb(16),
      m_picture_bytes(0),
      m_open(false)
{
    memset(&m_seq, 0, sizeof(m_seq));
    memset(m_inputs, 0, sizeof(m_inputs));
}

MtkossAvcCore::~MtkossAvcCore()
{
    release();
}

void MtkossAvcCore::report(const char *call, int result)
{
    if (on_call)
        on_call(call, result);
}

bool MtkossAvcCore::init(MtkossFramePool *pool, const uint8_t *csd, size_t csd_len,
                         uint32_t width, uint32_t height)
{
    VDEC_DRV_RINGBUF_T ring;
    MtkossBuffer in;
    uint32_t dpb = 0;
    int r;

    if (!pool || m_open)
        return false;
    m_pool = pool;
    m_width = width;
    m_height = height;
    r = (int)eVDecDrvCreate(&m_handle, VDEC_DRV_VIDEO_FORMAT_H264);
    report("create", r);
    if (r != VDEC_DRV_MRESULT_OK)
        return false;
    if (!m_pool->alloc(csd_len + MTKOSS_INPUT_ALIGN, &in))
        return false;
    memcpy(in.va, csd, csd_len);
    memset(&ring, 0, sizeof(ring));
    ring.rBase.u4VA = (VAL_ULONG_T)(uintptr_t)in.va;
    ring.rBase.u4PA = in.pa;
    ring.rBase.u4Size = (VAL_ULONG_T)csd_len;
    ring.u4Read = ring.rBase.u4VA;
    ring.u4Write = ring.rBase.u4VA + csd_len;
    memset(&m_seq, 0, sizeof(m_seq));
    r = (int)eVDecDrvInit(m_handle, &ring, &m_seq);
    report("init", r);
    m_pool->free(in);
    if (r != VDEC_DRV_MRESULT_OK)
        return false;
    /* u4Width is the coded width and u4Height the coded height rounded up to
     * 32, the geometry of the MM21 buffer (SPEC.md 8.4). */
    if (!m_seq.u4Width || !m_seq.u4Height || m_seq.u4Width % 16 || m_seq.u4Height % 32)
        return false;
    m_open = true;
    if (m_seq.u4PicWidth)
        m_width = m_seq.u4PicWidth;
    if (m_seq.u4PicHeight)
        m_height = m_seq.u4PicHeight;
    m_picture_bytes = mtkoss_mm21_size(m_seq.u4Width, m_seq.u4Height);
    if (eVDecDrvGetParam(m_handle, VDEC_DRV_GET_TYPE_QUERY_VIDEO_DPB_SIZE, nullptr, &dpb) ==
                VDEC_DRV_MRESULT_OK &&
        dpb >= 1 && dpb <= 16)
        m_dpb = dpb;
    /* The parameter sets once more through Decode, as the stock component
     * does (tests/drv_t.c): the stock driver decodes nothing until it has had
     * them there.  The open driver returns the buffer at once. */
    if (feed(csd, csd_len, UINT64_MAX))
        drain(true);
    return true;
}

MtkossAvcCore::Picture *MtkossAvcCore::takePicture()
{
    for (size_t i = 0; i < m_pictures.size(); i++)
        if (!m_pictures[i]->busy)
            return m_pictures[i].get();
    if (m_pictures.size() >= MTKOSS_MAX_PICTURES)
        return nullptr;
    std::unique_ptr<Picture> pic(new Picture());
    if (!m_pool->alloc(m_picture_bytes, &pic->buf))
        return nullptr;
    pic->buf.id = (int)m_pictures.size();
    pic->busy = false;
    m_pictures.push_back(std::move(pic));
    return m_pictures.back().get();
}

MtkossAvcCore::Picture *MtkossAvcCore::findPicture(const VDEC_DRV_FRAMEBUF_T *fb)
{
    for (size_t i = 0; i < m_pictures.size(); i++)
        if (&m_pictures[i]->fb == fb)
            return m_pictures[i].get();
    return nullptr;
}

/* Collect what the driver finished during the last call: shown pictures in
 * display order, then the buffers it gave back. */
void MtkossAvcCore::drain(bool emit)
{
    VDEC_DRV_FRAMEBUF_T *fb;
    Picture *pic;

    for (;;) {
        fb = nullptr;
        if (eVDecDrvGetParam(m_handle, VDEC_DRV_GET_TYPE_DISP_FRAME_BUFFER, nullptr, &fb) !=
                    VDEC_DRV_MRESULT_OK ||
            !fb)
            break;
        pic = findPicture(fb);
        if (!pic || !pic->busy || pic->shown)
            continue;
        pic->shown = true;
        if (!emit || !on_output)
            continue;
        m_pool->invalidate(pic->buf, m_picture_bytes);
        MtkossOutput out;
        out.buffer_id = pic->buf.id;
        out.pa = pic->buf.pa;
        out.va = pic->buf.va;
        out.pitch = m_seq.u4Width;
        out.rows = m_seq.u4Height;
        out.tag = pic->tag;
        out.width = m_width;
        out.height = m_height;
        on_output(out);
    }
    for (;;) {
        fb = nullptr;
        if (eVDecDrvGetParam(m_handle, VDEC_DRV_GET_TYPE_FREE_FRAME_BUFFER, nullptr, &fb) !=
                    VDEC_DRV_MRESULT_OK ||
            !fb)
            break;
        pic = findPicture(fb);
        if (!pic || !pic->busy)
            continue;
        pic->busy = false;
        if (!pic->shown && emit && on_drop && pic->tag != UINT64_MAX)
            on_drop(pic->tag);
    }
}

bool MtkossAvcCore::feed(const uint8_t *au, size_t len, uint64_t tag)
{
    VDEC_DRV_RINGBUF_T ring;
    MtkossBuffer in;
    Picture *pic;
    int r;

    pic = takePicture();
    if (!pic)
        return false;
    pic->busy = true;
    pic->shown = false;
    pic->tag = tag;
    memset(&pic->fb, 0, sizeof(pic->fb));
    pic->fb.rBaseAddr.u4VA = (VAL_ULONG_T)(uintptr_t)pic->buf.va;
    pic->fb.rBaseAddr.u4PA = pic->buf.pa;
    pic->fb.rBaseAddr.u4Size = (VAL_ULONG_T)pic->buf.size;
    pic->fb.u4BufWidth = m_seq.u4Width;
    pic->fb.u4BufHeight = m_seq.u4Height;
    pic->fb.u4Timestamp = (VAL_UINT32_T)tag;

    if (len) {
        MtkossBuffer &slot = m_inputs[m_next_input];
        m_next_input = (m_next_input + 1) % 3;
        if (slot.va && slot.size < len + MTKOSS_INPUT_ALIGN) {
            m_pool->free(slot);
            memset(&slot, 0, sizeof(slot));
        }
        /* Rounded up so a stream's access units soon fit the same buffers. */
        if (!slot.va && !m_pool->alloc((len + MTKOSS_INPUT_ALIGN + 0xffff) & ~(size_t)0xffff,
                                       &slot)) {
            memset(&slot, 0, sizeof(slot));
            pic->busy = false;
            return false;
        }
        in = slot;
        memcpy(in.va, au, len);
        memset(&ring, 0, sizeof(ring));
        ring.rBase.u4VA = (VAL_ULONG_T)(uintptr_t)in.va;
        ring.rBase.u4PA = in.pa;
        ring.rBase.u4Size = (VAL_ULONG_T)len;
        ring.u4Read = ring.rBase.u4VA;
        ring.u4Write = ring.rBase.u4VA + len;
        ring.u4Timestamp = (VAL_UINT32_T)tag;
        r = (int)eVDecDrvDecode(m_handle, &ring, &pic->fb);
    } else {
        /* The NULL ring buffer is the stock driver's end of stream; an empty
         * one makes it drop the instance. */
        r = (int)eVDecDrvDecode(m_handle, nullptr, &pic->fb);
    }
    report(len ? "decode" : "flush", r);
    return r == VDEC_DRV_MRESULT_OK || r == VDEC_DRV_MRESULT_NEED_MORE_OUTPUT_BUFFER;
}

bool MtkossAvcCore::decode(const uint8_t *au, size_t len, uint64_t tag)
{
    bool ok;

    if (!m_open || !len || tag == UINT64_MAX)
        return false;
    ok = feed(au, len, tag);
    drain(true);
    return ok;
}

void MtkossAvcCore::flush(bool emit)
{
    if (!m_open)
        return;
    (void)feed(nullptr, 0, UINT64_MAX);
    drain(emit);
}

void MtkossAvcCore::release()
{
    int r;

    if (!m_open) {
        if (m_handle) {
            (void)eVDecDrvRelease(m_handle);
            m_handle = 0;
        }
        return;
    }
    m_open = false;
    r = (int)eVDecDrvDeInit(m_handle);
    report("deinit", r);
    r = (int)eVDecDrvRelease(m_handle);
    report("release", r);
    m_handle = 0;
    /* The driver holds pointers to the frame buffer records until Release. */
    for (size_t i = 0; i < m_pictures.size(); i++)
        m_pool->free(m_pictures[i]->buf);
    m_pictures.clear();
    for (size_t i = 0; i < 3; i++)
        if (m_inputs[i].va)
            m_pool->free(m_inputs[i]);
    memset(m_inputs, 0, sizeof(m_inputs));
}
