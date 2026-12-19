// SPDX-License-Identifier: Apache-2.0
/*
 * The decode engine of c2.mtkoss.avc.decoder; see MtkossAvcCore.h.
 */
#include "MtkossAvcCore.h"

#include <string.h>

/*
 * How many picture buffers the engine keeps.  The decoder holds up to 17
 * reference slots internally (docs/REGISTER-TRACE.md in the re-vcodec stream),
 * but those are its own small buffers; the pictures it writes are ours, and
 * H.264 level 3.1 at 720p needs at most four references plus the picture being
 * decoded, so six is enough for the streams this phone plays.  A stream that
 * asks for more still decodes, with the driver reusing a slot.
 */
#define MTKOSS_PICTURE_BUFFERS 6
/* Bytes per picture buffer: 1920x1088, the largest size the driver accepts,
 * with 32-pixel-aligned strides and one extra chroma plane. */
#define MTKOSS_PICTURE_BYTES (1920 * 1088 * 3 / 2)
#define MTKOSS_INPUT_ALIGN 64

MtkossAvcCore::MtkossAvcCore()
    : m_handle(0),
      m_pool(nullptr),
      m_next_buffer(0),
      m_width(0),
      m_height(0),
      m_picture_bytes(MTKOSS_PICTURE_BYTES),
      m_open(false),
      m_pending(-1),
      m_pending_timestamp(0),
      m_last_timestamp(0)
{
    memset(&m_seq, 0, sizeof(m_seq));
}

MtkossAvcCore::~MtkossAvcCore()
{
    release();
}

void MtkossAvcCore::report(const char *call, int result, uint32_t pa)
{
    if (on_call)
        on_call(call, result, pa);
}

bool MtkossAvcCore::init(MtkossFramePool *pool, const uint8_t *csd, size_t csd_len,
                         uint32_t width, uint32_t height)
{
    VDEC_DRV_RINGBUF_T ring;
    MtkossBuffer in;
    int r;

    if (!pool || m_open)
        return false;
    m_pool = pool;
    m_width = width;
    m_height = height;
    r = (int)eVDecDrvCreate(&m_handle, VDEC_DRV_VIDEO_FORMAT_H264);
    report("create", r, 0);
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
    report("init", r, in.pa);
    m_pool->free(in);
    if (r != VDEC_DRV_MRESULT_OK)
        return false;
    m_open = true;
    if (m_seq.u4PicWidth)
        m_width = m_seq.u4PicWidth;
    if (m_seq.u4PicHeight)
        m_height = m_seq.u4PicHeight;
    return true;
}

MtkossBuffer *MtkossAvcCore::nextBuffer()
{
    size_t i;

    if (m_buffers.size() < MTKOSS_PICTURE_BUFFERS) {
        MtkossBuffer b;
        if (!m_pool->alloc(m_picture_bytes, &b))
            return nullptr;
        b.id = (int)m_buffers.size();
        m_buffers.push_back(b);
        return &m_buffers.back();
    }
    for (i = 0; i < m_buffers.size(); i++) {
        size_t idx = (m_next_buffer + i) % m_buffers.size();
        if ((int)idx == m_pending)
            continue;
        m_next_buffer = (idx + 1) % m_buffers.size();
        return &m_buffers[idx];
    }
    return nullptr;
}

bool MtkossAvcCore::feed(const uint8_t *au, size_t len, uint32_t timestamp, bool *produced,
                         bool last)
{
    VDEC_DRV_RINGBUF_T ring;
    VDEC_DRV_FRAMEBUF_T fb;
    MtkossBuffer in;
    MtkossBuffer *pic;
    int r;

    *produced = false;
    pic = nextBuffer();
    if (!pic)
        return false;
    if (len) {
        if (!m_pool->alloc(len + MTKOSS_INPUT_ALIGN, &in))
            return false;
        memcpy(in.va, au, len);
    } else {
        memset(&in, 0, sizeof(in));
    }
    memset(&ring, 0, sizeof(ring));
    ring.rBase.u4VA = (VAL_ULONG_T)(uintptr_t)in.va;
    ring.rBase.u4PA = in.pa;
    ring.rBase.u4Size = (VAL_ULONG_T)len;
    ring.u4Read = ring.rBase.u4VA;
    ring.u4Write = ring.rBase.u4VA + len;
    ring.u4Timestamp = timestamp;

    memset(&fb, 0, sizeof(fb));
    fb.rBaseAddr.u4VA = (VAL_ULONG_T)(uintptr_t)pic->va;
    fb.rBaseAddr.u4PA = pic->pa;
    fb.rBaseAddr.u4Size = (VAL_ULONG_T)pic->size;
    fb.u4BufWidth = m_width;
    fb.u4BufHeight = m_height;
    fb.u4Timestamp = timestamp;

    r = (int)eVDecDrvDecode(m_handle, &ring, &fb);
    report(len ? "decode" : "flush", r, pic->pa);
    if (len)
        m_pool->free(in);
    if (r != VDEC_DRV_MRESULT_OK && r != VDEC_DRV_MRESULT_NEED_MORE_OUTPUT_BUFFER)
        return false;
    /*
     * The driver holds one picture: the one it was given last time finishes
     * during this call.  Its buffer and timestamp are the ones remembered.
     */
    if (m_pending >= 0) {
        MtkossOutput out;

        out.buffer_id = m_pending;
        out.pa = m_buffers[(size_t)m_pending].pa;
        out.va = m_buffers[(size_t)m_pending].va;
        out.stride = fb.u4DispPitch ? fb.u4DispPitch : m_width;
        out.timestamp = m_pending_timestamp;
        out.width = fb.u4DispWidth ? fb.u4DispWidth : m_width;
        out.height = fb.u4DispHeight ? fb.u4DispHeight : m_height;
        if (on_output)
            on_output(out);
        *produced = true;
    }
    if (last) {
        /* The picture this call queued is the same one again; it is dropped
         * when the engine is released instead of being decoded twice. */
        m_pending = -1;
    } else {
        m_pending = pic->id;
        m_pending_timestamp = timestamp;
    }
    return true;
}

bool MtkossAvcCore::decode(const uint8_t *au, size_t len, uint32_t timestamp)
{
    bool produced;

    if (!m_open || !len)
        return false;
    if (!feed(au, len, timestamp, &produced, false))
        return false;
    m_last_au.assign(au, au + len);
    m_last_timestamp = timestamp;
    return true;
}

void MtkossAvcCore::flush()
{
    bool produced;

    if (!m_open || m_pending < 0 || m_last_au.empty())
        return;
    (void)feed(m_last_au.data(), m_last_au.size(), m_last_timestamp, &produced, true);
}

void MtkossAvcCore::release()
{
    size_t i;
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
    report("deinit", r, 0);
    for (i = 0; i < m_buffers.size(); i++)
        m_pool->free(m_buffers[i]);
    m_buffers.clear();
    r = (int)eVDecDrvRelease(m_handle);
    report("release", r, 0);
    m_handle = 0;
    m_pending = -1;
}
