// SPDX-License-Identifier: Apache-2.0
/*
 * The open H.264 driver: the eVDecDrv* entry points libvcodecdrv.so exports,
 * implemented on the /dev/Vcodec ABI.
 *
 * One access unit per eVDecDrvDecode call.  The pictures arrive one call late
 * because the hardware finish of picture N is what tells us picture N-1 had its
 * bitstream consumed, so a picture is queued and programmed on the next call,
 * and a NULL/empty ring buffer flushes the last one.  eVDecDrvInit parses the
 * SPS/PPS out of the ring buffer, sizes and allocates the hardware's own
 * buffers through ION, and maps the register windows.  The register program
 * itself is in h264_regs.c.
 *
 * Everything here was read out of the closed library and the kernel; SPEC.md
 * section 7 gives the evidence and NOTES.md says what is only read, not
 * compared.
 */
#include "h264_drv.h"

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

/*
 * The register windows the driver maps, in the order it maps them (SPEC.md
 * 2.4); the names are the register groups of the window at that address, and
 * the same table is what eHalInit in src/hal builds.  The decoder uses SYS,
 * MISC, VLD (its top at +0x800), MC, AVC_VLD and AVC_MV; the rest are mapped
 * because the stock driver maps all thirteen and the kernel counts the
 * mappings.  Two windows are mapped twice with different lengths: the short
 * prefixes are the ones the driver's own register accesses use.
 */
static const struct {
    uint32_t pa;
    size_t len;
} k_windows[13] = {
    { 0x16000000, 0x100 },  /* VDEC_SYS */
    { 0x16020000, 0x200 },  /* VDEC_MISC */
    { 0x16021000, 0x400 },  /* VDEC_VLD */
    { 0x16021000, 0x1000 }, /* VDEC_VLD_TOP, at +0x800 */
    { 0x16022000, 0x1000 }, /* VDEC_MC */
    { 0x16023000, 0x1000 }, /* VDEC_AVC_VLD */
    { 0x16024000, 0x300 },  /* VDEC_AVC_MV */
    { 0x16028000, 0x1000 }, /* VDEC_PP */
    { 0x16024000, 0x1000 }, /* VDEC_HEVC_VLD */
    { 0x16025000, 0x1000 }, /* VDEC_HEVC_MV */
    { 0x16026000, 0x1000 }, /* VDEC_VP8_VLD */
    { 0x16027000, 0x1000 }, /* VDEC_VP6_VLD */
    { 0x16027000, 0x1000 }, /* VDEC_VP8_VLD2 */
};

static int map_windows(h264_ctx_t *c)
{
    int i;
    c->vfd_hal = open("/dev/Vcodec", O_RDWR);
    if (c->vfd_hal < 0)
        return -1;
    for (i = 0; i < 13; i++) {
        void *p = mmap64(NULL, k_windows[i].len, PROT_READ | PROT_WRITE, MAP_SHARED,
                         c->vfd_hal, (off64_t)k_windows[i].pa);
        if (p == MAP_FAILED)
            return -1;
        c->maps[i] = p;
        c->maplens[i] = k_windows[i].len;
    }
    c->sys = (volatile uint32_t *)c->maps[0];
    c->misc = (volatile uint32_t *)c->maps[1];
    c->vld = (volatile uint32_t *)c->maps[2];
    c->vldtop = (volatile uint32_t *)((uint8_t *)c->maps[3] + 0x800);
    c->mc = (volatile uint32_t *)c->maps[4];
    c->avcvld = (volatile uint32_t *)c->maps[5];
    c->avcmv = (volatile uint32_t *)c->maps[6];
    return 0;
}

static void unmap_windows(h264_ctx_t *c)
{
    int i;
    for (i = 0; i < 13; i++) {
        if (c->maps[i])
            munmap(c->maps[i], c->maplens[i]);
        c->maps[i] = NULL;
    }
    if (c->vfd_hal >= 0) {
        close(c->vfd_hal);
        c->vfd_hal = -1;
    }
    c->sys = c->misc = c->vld = c->vldtop = c->mc = c->avcvld = c->avcmv = NULL;
}

static int find_start_code(const uint8_t *data, size_t len, size_t from,
                           size_t *sc_off, size_t *sc_len)
{
    size_t i;
    for (i = from; i + 3 <= len; i++) {
        if (data[i] == 0 && data[i + 1] == 0) {
            if (data[i + 2] == 1) {
                *sc_off = i;
                *sc_len = 3;
                return 1;
            }
            if (i + 4 <= len && data[i + 2] == 0 && data[i + 3] == 1) {
                *sc_off = i;
                *sc_len = 4;
                return 1;
            }
        }
    }
    return 0;
}

static int ue_first_mb(const uint8_t *rbsp, size_t len)
{
    size_t pos = 0;
    int zeros = 0;
    size_t i;
    uint32_t rest = 0;
    for (i = 0; i < len * 8; i++) {
        int bit = (rbsp[i >> 3] >> (7 - (i & 7))) & 1;
        if (bit) {
            pos = i + 1;
            break;
        }
        zeros++;
    }
    if (i >= len * 8)
        return 0;
    for (i = 0; i < (size_t)zeros && pos < len * 8; i++, pos++) {
        rest = (rest << 1) | ((rbsp[pos >> 3] >> (7 - (pos & 7))) & 1);
    }
    return (int)(((1u << zeros) - 1) + rest);
}

static int parse_nal_header(const uint8_t *nal, size_t len, int *nal_ref_idc, int *nal_type)
{
    if (len < 1)
        return -1;
    *nal_ref_idc = (nal[0] >> 5) & 3;
    *nal_type = nal[0] & 0x1f;
    return 0;
}

static int parse_sps_nal(h264_ctx_t *c, const uint8_t *nal, size_t len)
{
    uint8_t *rbsp = NULL;
    size_t rlen = 0;
    int rc;
    if (len < 2)
        return -1;
    if (h264_unescape_rbsp(nal + 1, len - 1, &rbsp, &rlen) != 0)
        return -1;
    rc = h264_parse_sps_rbsp(rbsp, rlen, &c->sps);
    free(rbsp);
    if (rc == 0)
        c->have_sps = 1;
    return rc;
}

static int parse_pps_nal(h264_ctx_t *c, const uint8_t *nal, size_t len)
{
    uint8_t *rbsp = NULL;
    size_t rlen = 0;
    int rc;
    if (len < 2 || !c->have_sps)
        return -1;
    if (h264_unescape_rbsp(nal + 1, len - 1, &rbsp, &rlen) != 0)
        return -1;
    rc = h264_parse_pps_rbsp(rbsp, rlen, &c->sps, &c->pps);
    free(rbsp);
    if (rc == 0)
        c->have_pps = 1;
    return rc;
}

static int pending_append(h264_pending_t *p, const uint8_t *data, size_t len)
{
    uint8_t *n = realloc(p->vcl, p->len + len);
    if (!n)
        return -1;
    memcpy(n + p->len, data, len);
    p->vcl = n;
    p->len += len;
    return 0;
}

static int process_bitstream(h264_ctx_t *c, const uint8_t *data, size_t len, uint32_t fb_pa)
{
    size_t pos = 0;
    size_t sc_off, sc_len;
    while (find_start_code(data, len, pos, &sc_off, &sc_len)) {
        size_t nal_start = sc_off + sc_len;
        size_t next_off, next_len;
        size_t nal_end;
        int ref_idc, nal_type;
        if (nal_start >= len)
            break;
        if (find_start_code(data, len, nal_start, &next_off, &next_len))
            nal_end = next_off;
        else
            nal_end = len;
        parse_nal_header(data + nal_start, nal_end - nal_start, &ref_idc, &nal_type);
        if (nal_type == 7) {
            parse_sps_nal(c, data + nal_start, nal_end - nal_start);
        } else if (nal_type == 8) {
            parse_pps_nal(c, data + nal_start, nal_end - nal_start);
        } else if (nal_type == 1 || nal_type == 5) {
            uint8_t *rbsp = NULL;
            size_t rlen = 0;
            int first_mb = 0;
            if (h264_unescape_rbsp(data + nal_start + 1, nal_end - nal_start - 1,
                                   &rbsp, &rlen) == 0) {
                first_mb = ue_first_mb(rbsp, rlen);
                free(rbsp);
            }
            if (first_mb == 0 || !c->has_pending) {
                if (c->has_pending && c->pending.len > 0)
                    h264_pic_flush(c);
                if (h264_pic_start(c, data + nal_start, nal_end - nal_start, ref_idc, nal_type,
                                   fb_pa) != 0)
                    return -1;
            }
            if (c->has_pending) {
                size_t chunk = nal_end - sc_off;
                while (chunk > sc_len && data[sc_off + chunk - 1] == 0)
                    chunk--;
                if (pending_append(&c->pending, data + sc_off, chunk) != 0)
                    return -1;
            }
        }
        pos = nal_end;
        if (nal_end <= sc_off)
            break;
    }
    return 0;
}

VDEC_DRV_MRESULT_T eVDecDrvCreate(VAL_HANDLE_T *a_phHandle,
                                  VDEC_DRV_VIDEO_FORMAT_T a_eVideoFormat)
{
    h264_ctx_t *c;
    if (!a_phHandle)
        return VDEC_DRV_MRESULT_FAIL;
    if (a_eVideoFormat != VDEC_DRV_VIDEO_FORMAT_H264)
        return VDEC_DRV_MRESULT_FAIL;
    c = calloc(1, sizeof(*c));
    if (!c)
        return VDEC_DRV_MRESULT_FAIL;
    c->vfd_val = -1;
    c->vfd_hal = -1;
    c->ion_fd = vdec_ion_open();
    if (c->ion_fd < 0) {
        free(c);
        return VDEC_DRV_MRESULT_FAIL;
    }
    if (vdec_ion_alloc(c->ion_fd, &c->dummy840, 840, 1) != 0) {
        free(c);
        return VDEC_DRV_MRESULT_FAIL;
    }
    *a_phHandle = (VAL_HANDLE_T)(uintptr_t)c;
    return VDEC_DRV_MRESULT_OK;
}

static int init_alloc_buffers(h264_ctx_t *c)
{
    uint32_t width_mbs = (uint32_t)c->sps.width_mbs;
    uint32_t aligned_mbs = ((uint32_t)c->sps.height_map_units * 16 + 31) / 32 * 2;
    int i;

    c->small_size = (width_mbs * aligned_mbs + 8u) * 64u;
    if (vdec_ion_alloc(c->ion_fd, &c->buf32k, 32768, 1024) != 0)
        return -1;
    for (i = 0; i < N_SMALL_BUF; i++) {
        if (vdec_ion_alloc(c->ion_fd, &c->small[i], c->small_size, 4096) != 0)
            return -1;
    }
    if (vdec_ion_alloc(c->ion_fd, &c->buf122k, 122880, 2048) != 0)
        return -1;
    if (vdec_ion_alloc(c->ion_fd, &c->buf61k, 61440, 2048) != 0)
        return -1;
    if (vdec_ion_alloc(c->ion_fd, &c->work0, 3145728, 64) != 0)
        return -1;
    if (vdec_ion_alloc(c->ion_fd, &c->work1, 3145728, 64) != 0)
        return -1;
    c->small_min_mva = c->small[0].mva;
    c->small_max_mva = c->small[0].mva;
    for (i = 1; i < N_SMALL_BUF; i++) {
        if (c->small[i].mva < c->small_min_mva)
            c->small_min_mva = c->small[i].mva;
        if (c->small[i].mva > c->small_max_mva)
            c->small_max_mva = c->small[i].mva;
    }
    return 0;
}

VDEC_DRV_MRESULT_T eVDecDrvInit(VAL_HANDLE_T a_hHandle,
                                VDEC_DRV_RINGBUF_T *a_prBitstream,
                                VDEC_DRV_SEQINFO_T *a_prSeqinfo)
{
    h264_ctx_t *c = (h264_ctx_t *)a_hHandle;
    VAL_POWER_T pw;
    uint32_t va;
    size_t len;
    uint32_t width_px, height_px, aligned_height;

    if (!c || !a_prBitstream || !a_prSeqinfo)
        return VDEC_DRV_MRESULT_FAIL;
    va = a_prBitstream->rBase.u4VA;
    len = a_prBitstream->rBase.u4Size;
    if (!va || !len)
        return VDEC_DRV_MRESULT_FAIL;

    c->vfd_val = open("/dev/Vcodec", O_RDWR);
    if (c->vfd_val < 0)
        return VDEC_DRV_MRESULT_FAIL;
    memset(&pw, 0, sizeof(pw));
    pw.pvHandle = c;
    pw.u4HandleSize = sizeof(*c);
    pw.eDriverType = VAL_DRIVER_TYPE_H264_DEC;
    pw.fgEnable = 1;
    ioctl(c->vfd_val, VCODEC_INC_PWR_USER, &pw);
    c->emi_count = 0;
    ioctl(c->vfd_val, VCODEC_INC_DEC_EMI_USER, &c->emi_count);
    if (vdec_ion_alloc(c->ion_fd, &c->dummy200, 200, 1) != 0)
        goto fail;
    c->power_on = 1;
    if (map_windows(c) != 0)
        goto fail;

    c->have_sps = 0;
    c->have_pps = 0;
    {
        const uint8_t *data = (const uint8_t *)(uintptr_t)va;
        size_t pos = 0, sc_off, sc_len;
        while (find_start_code(data, len, pos, &sc_off, &sc_len)) {
            size_t ns = sc_off + sc_len, ne, no, nl;
            int ri, nt;
            if (ns >= len)
                break;
            if (find_start_code(data, len, ns, &no, &nl))
                ne = no;
            else
                ne = len;
            parse_nal_header(data + ns, ne - ns, &ri, &nt);
            if (nt == 7)
                parse_sps_nal(c, data + ns, ne - ns);
            else if (nt == 8)
                parse_pps_nal(c, data + ns, ne - ns);
            pos = ne;
            if (ne <= sc_off)
                break;
        }
    }
    if (!c->have_sps)
        goto fail;
    c->dpb_size = h264_dpb_size(&c->sps);
    memset(c->slot_live, 0, sizeof(c->slot_live));
    memset(c->slot_poc, 0, sizeof(c->slot_poc));
    memset(c->slot_seq, 0, sizeof(c->slot_seq));
    c->next_seq = 0;
    c->have_prev_fb = 0;
    if (init_alloc_buffers(c) != 0)
        goto fail;

    width_px = (uint32_t)c->sps.width_mbs * 16;
    height_px = (uint32_t)c->sps.height_map_units * 16;
    aligned_height = (height_px + 31) & ~31u;
    memset(a_prSeqinfo, 0, sizeof(*a_prSeqinfo));
    a_prSeqinfo->u4Width = width_px;
    a_prSeqinfo->u4Height = aligned_height;
    a_prSeqinfo->u4PicWidth = h264_display_width(&c->sps);
    a_prSeqinfo->u4PicHeight = h264_display_height(&c->sps);
    a_prSeqinfo->i4AspectRatioWidth = 1;
    a_prSeqinfo->i4AspectRatioHeight = 1;
    c->initialized = 1;
    return VDEC_DRV_MRESULT_OK;

fail:
    h264_teardown(c);
    return VDEC_DRV_MRESULT_FAIL;
}

VDEC_DRV_MRESULT_T eVDecDrvDecode(VAL_HANDLE_T a_hHandle,
                                  VDEC_DRV_RINGBUF_T *a_prBitstream,
                                  VDEC_DRV_FRAMEBUF_T *a_prFramebuf)
{
    h264_ctx_t *c = (h264_ctx_t *)a_hHandle;
    uint32_t va;
    size_t len;
    uint32_t fb_pa = 0;

    if (!c || !c->initialized)
        return VDEC_DRV_MRESULT_FAIL;
    if (a_prFramebuf)
        fb_pa = a_prFramebuf->rBaseAddr.u4PA;
    if (!a_prBitstream || !a_prBitstream->rBase.u4VA || !a_prBitstream->rBase.u4Size) {
        if (c->has_pending) {
            if (h264_pic_flush(c) != 0)
                return VDEC_DRV_MRESULT_FAIL;
            h264_pic_clear(&c->pending);
            c->has_pending = 0;
        }
        return VDEC_DRV_MRESULT_OK;
    }
    va = a_prBitstream->rBase.u4VA;
    len = a_prBitstream->rBase.u4Size;
    if (process_bitstream(c, (const uint8_t *)(uintptr_t)va, len, fb_pa) != 0)
        return VDEC_DRV_MRESULT_FAIL;
    return VDEC_DRV_MRESULT_OK;
}

VDEC_DRV_MRESULT_T eVDecDrvDecodeEx(VAL_HANDLE_T a_hHandle,
                                    VDEC_DRV_RINGBUF_T *a_prBitstream,
                                    VDEC_DRV_FRAMEBUF_T *a_prFramebuf,
                                    VAL_VOID_T *a_pvExtra)
{
    (void)a_pvExtra;
    return eVDecDrvDecode(a_hHandle, a_prBitstream, a_prFramebuf);
}

/*
 * Give the decoder back: the hardware's buffers, the windows, the lock handle,
 * the power and EMI references and the device fd.  Also what a failed Init has
 * to undo, which is why it is not inside DeInit.
 */
void h264_teardown(h264_ctx_t *c)
{
    int i;

    h264_pic_clear(&c->pending);
    c->has_pending = 0;
    if (c->buf32k.va)
        vdec_ion_free(c->ion_fd, &c->buf32k);
    for (i = 0; i < N_SMALL_BUF; i++)
        if (c->small[i].va)
            vdec_ion_free(c->ion_fd, &c->small[i]);
    if (c->buf122k.va)
        vdec_ion_free(c->ion_fd, &c->buf122k);
    if (c->buf61k.va)
        vdec_ion_free(c->ion_fd, &c->buf61k);
    if (c->work0.va)
        vdec_ion_free(c->ion_fd, &c->work0);
    if (c->work1.va)
        vdec_ion_free(c->ion_fd, &c->work1);
    unmap_windows(c);
    if (c->dummy200.va)
        vdec_ion_free(c->ion_fd, &c->dummy200);
    if (c->vfd_val >= 0) {
        if (c->power_on) {
            ioctl(c->vfd_val, VCODEC_DEC_DEC_EMI_USER, &c->emi_count);
            ioctl(c->vfd_val, VCODEC_DEC_PWR_USER, NULL);
            c->power_on = 0;
        }
        close(c->vfd_val);
        c->vfd_val = -1;
    }
    c->initialized = 0;
}

VDEC_DRV_MRESULT_T eVDecDrvDeInit(VAL_HANDLE_T a_hHandle)
{
    h264_ctx_t *c = (h264_ctx_t *)a_hHandle;

    if (!c)
        return VDEC_DRV_MRESULT_FAIL;
    h264_teardown(c);
    return VDEC_DRV_MRESULT_OK;
}

VDEC_DRV_MRESULT_T eVDecDrvRelease(VAL_HANDLE_T a_hHandle)
{
    h264_ctx_t *c = (h264_ctx_t *)a_hHandle;
    if (!c)
        return VDEC_DRV_MRESULT_FAIL;
    if (c->dummy840.va)
        vdec_ion_free(c->ion_fd, &c->dummy840);
    if (c->ion_fd >= 0) {
        close(c->ion_fd);
        c->ion_fd = -1;
    }
    free(c);
    return VDEC_DRV_MRESULT_OK;
}

VDEC_DRV_MRESULT_T eVDecDrvQueryCapability(VDEC_DRV_QUERY_TYPE_T a_eType,
                                           VAL_VOID_T *a_pvInParam,
                                           VAL_VOID_T *a_pvOutParam)
{
    (void)a_eType;
    (void)a_pvInParam;
    (void)a_pvOutParam;
    return VDEC_DRV_MRESULT_FAIL;
}

VDEC_DRV_MRESULT_T eVDecDrvGetParam(VAL_HANDLE_T a_hHandle,
                                    VDEC_DRV_GET_TYPE_T a_eType,
                                    VAL_VOID_T *a_pvInParam,
                                    VAL_VOID_T *a_pvOutParam)
{
    (void)a_hHandle;
    (void)a_eType;
    (void)a_pvInParam;
    (void)a_pvOutParam;
    return VDEC_DRV_MRESULT_FAIL;
}

VDEC_DRV_MRESULT_T eVDecDrvSetParam(VAL_HANDLE_T a_hHandle,
                                    VDEC_DRV_SET_TYPE_T a_eType,
                                    VAL_VOID_T *a_pvInParam,
                                    VAL_VOID_T *a_pvOutParam)
{
    (void)a_hHandle;
    (void)a_eType;
    (void)a_pvInParam;
    (void)a_pvOutParam;
    return VDEC_DRV_MRESULT_FAIL;
}